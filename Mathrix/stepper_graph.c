/* =============================================================================
 * File:         stepper_graph.c
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-04
 * Description:  Interactive stepping motor plot — see stepper_graph.h for what
 *               is drawn and what the mouse does.
 *
 *               Shape of the file (same genre as bldc_graph.c):
 *                 StepView           everything one window knows
 *                 st_layout()        value axes for the three time panels
 *                 st_draw()          the whole picture, one Cairo pass
 *                 graph_window_open_stepper()   fetch from parse, build
 *
 *               Playback, the mouse, the panel layout, cursors, arrows and
 *               the toolbar come from motor_graph.c.  From graph.c:
 *               graph_xy_panel(), nice_range(), show_text_at(),
 *               graph_fetch_vector() / graph_fetch_scalar().  Colours all
 *               come from colors.h.
 * ============================================================================= */

#include "stepper_graph.h"
#include "graph.h"
#include "motor_graph.h"
#include "app_state.h"
#include "colors.h"

#include <gtk/gtk.h>
#include <cairo.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

/* ═══════════════════════════════════════════════════════════
   LOOK
   ═══════════════════════════════════════════════════════════ */

#define ST_POLES         8       /* stator poles on a hybrid stepper          */
#define ST_MAX_TEETH   100       /* past this the rotor teeth turn to fuzz    */
#define ST_DEG         (180.0 / M_PI)

/* coil colours: A and B, used for the poles, the arrows and the traces */
static const double st_coil[2][3] =
{
    { MX_RED_R,  MX_RED_G,  MX_RED_B  },     /* A */
    { MX_BLUE_R, MX_BLUE_G, MX_BLUE_B },     /* B */
};

/* ═══════════════════════════════════════════════════════════
   WINDOW STATE
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Struct:      StepView
 * Description: Everything one stepper window owns, fetched once.
 *              mg must stay first: motor_graph.c is handed a
 *              pointer to it and the two have to be the same.
 **************************************************************/
typedef struct
{
    MgView     mg;           /* time base, playback, layout, widgets     */

    /* ── traces from parse, all mg.n long ── */
    double    *cmd, *pos;    /* commanded steps and rotor, degrees       */
    double    *spdcmd, *spd; /* profile and rotor, rpm                   */
    double    *ia, *ib;      /* coil currents, A                         */
    double    *th;           /* rotor angle, rad (absolute)              */
    double    *q;            /* commanded electrical angle, rad          */

    /* ── slips ── */
    double    *slip;         /* times a tooth slipped                    */
    int        nSlip;

    /* ── results from parse ── */
    int        ok, Nr, ms;
    double     missed, err, tsync, angle, moveT, rpmPk, ipeak;
    double     tneed, tavail, res;

    /* ── worked out once ── */
    double     iScale;       /* current that fills an arrow / a pole     */
} StepView;

/* ═══════════════════════════════════════════════════════════
   LAYOUT
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    st_layout
 * Input:       v (StepView*), w, h (double) — drawing area size
 * Output:      void
 * Description: Shared layout, then each panel's value axis.
 **************************************************************/
static void st_layout(StepView *v, double w, double h)
{
    double lo, hi;

    mg_layout(&v->mg, w, h);

    mg_range3(v->cmd, v->pos, NULL, v->mg.n, &lo, &hi);
    nice_range(lo, hi, &v->mg.pan[0].ay.lo, &v->mg.pan[0].ay.hi, &v->mg.pan[0].ay.step);

    mg_range3(v->spdcmd, v->spd, NULL, v->mg.n, &lo, &hi);
    nice_range(lo, hi, &v->mg.pan[1].ay.lo, &v->mg.pan[1].ay.hi, &v->mg.pan[1].ay.step);

    mg_range3(v->ia, v->ib, NULL, v->mg.n, &lo, &hi);
    nice_range(lo, hi, &v->mg.pan[2].ay.lo, &v->mg.pan[2].ay.hi, &v->mg.pan[2].ay.step);
}

/* ═══════════════════════════════════════════════════════════
   SMALL HELPERS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    st_lag_deg
 * Input:       v (const StepView*), T (double) — time, s
 * Output:      double — how far the rotor trails the commanded
 *              step, electrical degrees, wrapped to -180..180
 * Description: Wrapped, because after a slip the rotor simply sits
 *              under a different tooth — it isn't 360° behind any
 *              more, it's just in the wrong place.
 **************************************************************/
static double st_lag_deg(const StepView *v, double T)
{
    double lag = mg_at(&v->mg, v->q, T) - v->Nr * mg_at(&v->mg, v->th, T);

    lag = fmod(lag, MG_TWO_PI);
    if (lag >  M_PI) lag -= MG_TWO_PI;
    if (lag < -M_PI) lag += MG_TWO_PI;
    return lag * ST_DEG;
}

/* ═══════════════════════════════════════════════════════════
   DRAWING — banner
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    st_draw_banner
 * Input:       cr (cairo_t*), v (const StepView*), w (double)
 * Output:      void
 * Description: Title, the move in numbers, whether it kept up,
 *              and what the mouse can do.
 **************************************************************/
static void st_draw_banner(cairo_t *cr, const StepView *v, double w)
{
    char txt[320], a[32];

    /* ── title ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 14.0);
    cairo_set_source_rgb(cr, MX_GRAPH_TITLE_R, MX_GRAPH_TITLE_G, MX_GRAPH_TITLE_B);
    show_text_at(cr, w / 2.0, 22.0, "Stepping Motor — Open Loop", 0.5);

    /* ── line 1: the move ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11.0);
    cairo_set_source_rgb(cr, MX_GRAPH_TEXT_R, MX_GRAPH_TEXT_G, MX_GRAPH_TEXT_B);
    mg_fmt_time(a, sizeof(a), v->moveT);
    snprintf(txt, sizeof(txt),
             "Move %.4g° in %s  •  peak %.4g rpm  •  step %.4g°  •  peak %.3g A  •  "
             "torque needed %.3g N·m, left at top speed about %.3g",
             v->cmd[v->mg.n - 1], a, v->rpmPk, v->res, v->ipeak, v->tneed, v->tavail);
    show_text_at(cr, w / 2.0, 42.0, txt, 0.5);

    /* ── line 2: did it keep up? ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    if (!v->ok)
    {
        mg_fmt_time(a, sizeof(a), v->tsync);
        cairo_set_source_rgb(cr, MX_RED_R, MX_RED_G, MX_RED_B);
        snprintf(txt, sizeof(txt),
                 "Lost step at %s — %.0f full steps missed.  Lower the speed or "
                 "acceleration, or raise the current or supply voltage", a, v->missed);
    }
    else if (v->angle > 90.0)
    {
        cairo_set_source_rgb(cr, MX_PEACH_R, MX_PEACH_G, MX_PEACH_B);
        snprintf(txt, sizeof(txt),
                 "Kept up, but only just: the rotor trailed by %.0f° of the 180° it can "
                 "stand.  A little more and it slips", v->angle);
    }
    else
    {
        cairo_set_source_rgb(cr, MX_GREEN_R, MX_GREEN_G, MX_GREEN_B);
        snprintf(txt, sizeof(txt),
                 "Kept up — no steps missed.  Worst lag %.0f° of the 180° it can stand; "
                 "final position off by %.3g°", v->angle, v->err);
    }
    show_text_at(cr, w / 2.0, 60.0, txt, 0.5);

    /* ── line 3: what to do ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_source_rgb(cr, MX_YELLOW_R, MX_YELLOW_G, MX_YELLOW_B);
    show_text_at(cr, w / 2.0, 82.0,
                 "Click or drag on a plot to jump to that moment.  Hover to read values.  "
                 "Teal is where the driver points, peach is where the rotor is.", 0.5);
}

/* ═══════════════════════════════════════════════════════════
   DRAWING — the motor cross-section
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    st_draw_motor
 * Input:       cr (cairo_t*), v (const StepView*)
 * Output:      void
 * Description: Eight stator poles, A and B taking turns, each lit
 *              by its coil's current and lettered with the face it
 *              shows the rotor (alternate poles of one coil are
 *              wound the other way, so they show opposite faces).
 *              Inside, the toothed rotor at the shaft angle.
 **************************************************************/
static void st_draw_motor(cairo_t *cr, const StepView *v)
{
    double cx = v->mg.motorX, cy = v->mg.motorY;
    double R0 = v->mg.drawS * 0.44;              /* stator outside        */
    double Ry = R0 * 0.82;                       /* stator yoke inside    */
    double Rt = R0 * 0.60;                       /* pole faces            */
    double Rr = R0 * 0.56;                       /* rotor tooth tips      */
    double thm = mg_at(&v->mg, v->th, v->mg.playT);
    double cur[2], ang, half, frac, face;
    int    nTeeth = (v->Nr > ST_MAX_TEETH) ? ST_MAX_TEETH : v->Nr;
    int    k, coil;

    cur[0] = mg_at(&v->mg, v->ia, v->mg.playT);
    cur[1] = mg_at(&v->mg, v->ib, v->mg.playT);

    /* ── stator yoke ── */
    cairo_set_source_rgb(cr, MX_SURFACE2_R, MX_SURFACE2_G, MX_SURFACE2_B);
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, R0, 0, MG_TWO_PI);
    cairo_arc_negative(cr, cx, cy, Ry, MG_TWO_PI, 0);
    cairo_fill(cr);

    /* ── poles ── */
    half = M_PI / ST_POLES * 0.6;
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.0);
    for (k = 0; k < ST_POLES; k++)
    {
        coil = k % 2;                                /* A, B, A, B ...        */
        ang  = MG_TWO_PI * k / ST_POLES;
        frac = fabs(cur[coil]) / v->iScale;
        if (frac > 1.0) frac = 1.0;

        /* pole body, glowing with its coil's current */
        cairo_new_path(cr);
        cairo_move_to(cr, cx + Ry * cos(ang - half), cy - Ry * sin(ang - half));
        cairo_line_to(cr, cx + Rt * cos(ang - half * 0.8), cy - Rt * sin(ang - half * 0.8));
        cairo_line_to(cr, cx + Rt * cos(ang + half * 0.8), cy - Rt * sin(ang + half * 0.8));
        cairo_line_to(cr, cx + Ry * cos(ang + half), cy - Ry * sin(ang + half));
        cairo_close_path(cr);
        cairo_set_source_rgb(cr, MX_SURFACE2_R, MX_SURFACE2_G, MX_SURFACE2_B);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, st_coil[coil][0], st_coil[coil][1], st_coil[coil][2],
                              0.12 + 0.88 * frac);
        cairo_fill(cr);

        /* the face it shows: every other pole of a coil is wound the
           other way round, so its N becomes S */
        if (frac > 0.05)
        {
            face = cur[coil] * ((k / 2) % 2 == 0 ? 1.0 : -1.0);
            cairo_set_source_rgb(cr, MX_GRAPH_BG_R, MX_GRAPH_BG_G, MX_GRAPH_BG_B);
            show_text_at(cr, cx + (Ry + Rt) / 2.0 * cos(ang),
                         cy - (Ry + Rt) / 2.0 * sin(ang) + 4.0, face > 0.0 ? "N" : "S", 0.5);
        }
    }

    /* ── rotor: a gear of Nr teeth at the shaft angle ── */
    cairo_new_path(cr);
    half = M_PI / nTeeth;
    for (k = 0; k < nTeeth; k++)
    {
        ang = thm + MG_TWO_PI * k / nTeeth;
        /* tooth top for half a pitch, valley for the other half */
        cairo_line_to(cr, cx + Rr * cos(ang - half * 0.5),        cy - Rr * sin(ang - half * 0.5));
        cairo_line_to(cr, cx + Rr * cos(ang + half * 0.5),        cy - Rr * sin(ang + half * 0.5));
        cairo_line_to(cr, cx + Rr * 0.92 * cos(ang + half * 0.5), cy - Rr * 0.92 * sin(ang + half * 0.5));
        cairo_line_to(cr, cx + Rr * 0.92 * cos(ang + half * 1.5), cy - Rr * 0.92 * sin(ang + half * 1.5));
    }
    cairo_close_path(cr);
    cairo_set_source_rgb(cr, MX_SUBTEXT0_R, MX_SUBTEXT0_G, MX_SUBTEXT0_B);
    cairo_fill(cr);

    /* rotor body and a white mark, so slow turns still show */
    cairo_set_source_rgb(cr, MX_GRAPH_PANEL_R, MX_GRAPH_PANEL_G, MX_GRAPH_PANEL_B);
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, Rr * 0.80, 0, MG_TWO_PI);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, MX_TEXT_R, MX_TEXT_G, MX_TEXT_B);
    cairo_set_line_width(cr, 3.0);
    cairo_move_to(cr, cx, cy);
    cairo_line_to(cr, cx + Rr * 0.70 * cos(thm), cy - Rr * 0.70 * sin(thm));
    cairo_stroke(cr);
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, Rr * 0.12, 0, MG_TWO_PI);
    cairo_fill(cr);

    /* ── caption ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.0);
    cairo_set_source_rgb(cr, MX_SUBTEXT0_R, MX_SUBTEXT0_G, MX_SUBTEXT0_B);
    show_text_at(cr, cx, cy + R0 + 14.0,
                 v->Nr > nTeeth ? "Motor (drawn with 100 rotor teeth)" : "Motor", 0.5);
}

/* ═══════════════════════════════════════════════════════════
   DRAWING — the current vectors
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    st_draw_vectors
 * Input:       cr (cairo_t*), v (const StepView*)
 * Output:      void
 * Description: Coil A along the horizontal, coil B the vertical,
 *              their sum in white.  Teal: the angle the driver is
 *              commanding.  Peach: where the rotor actually sits
 *              (its angle times the tooth count — the electrical
 *              angle).  The rotor is pulled toward teal hardest at
 *              90° apart; at 180° it lets go and slips a tooth.
 **************************************************************/
static void st_draw_vectors(cairo_t *cr, const StepView *v)
{
    const double dash[] = { 5.0, 4.0 };
    static const char *axName[2] = { "A", "B" };
    double cx = v->mg.vecX, cy = v->mg.vecY;
    double rv = v->mg.drawS * 0.38;
    double sc = rv / v->iScale;
    double qe = mg_at(&v->mg, v->q,  v->mg.playT);
    double re = v->Nr * mg_at(&v->mg, v->th, v->mg.playT);
    double cur[2];
    int    k;

    cur[0] = mg_at(&v->mg, v->ia, v->mg.playT);
    cur[1] = mg_at(&v->mg, v->ib, v->mg.playT);

    /* ── the two coil axes ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.0);
    for (k = 0; k < 2; k++)
    {
        double ang = k * M_PI / 2.0;
        cairo_set_source_rgba(cr, st_coil[k][0], st_coil[k][1], st_coil[k][2], 0.35);
        cairo_set_line_width(cr, 1.0);
        cairo_move_to(cr, cx - rv * cos(ang), cy + rv * sin(ang));
        cairo_line_to(cr, cx + rv * cos(ang), cy - rv * sin(ang));
        cairo_stroke(cr);
        cairo_set_source_rgb(cr, st_coil[k][0], st_coil[k][1], st_coil[k][2]);
        show_text_at(cr, cx + (rv + 12.0) * cos(ang), cy - (rv + 12.0) * sin(ang) + 4.0,
                     axName[k], 0.5);
    }

    /* ── command (teal) and rotor (peach), dashed, full length ── */
    cairo_save(cr);
    cairo_set_dash(cr, dash, 2, 0);
    cairo_set_line_width(cr, 1.3);
    cairo_set_source_rgb(cr, MX_TEAL_R, MX_TEAL_G, MX_TEAL_B);
    cairo_move_to(cr, cx, cy);
    cairo_line_to(cr, cx + rv * cos(qe), cy - rv * sin(qe));
    cairo_stroke(cr);
    cairo_set_source_rgb(cr, MX_PEACH_R, MX_PEACH_G, MX_PEACH_B);
    cairo_move_to(cr, cx, cy);
    cairo_line_to(cr, cx + rv * cos(re), cy - rv * sin(re));
    cairo_stroke(cr);
    cairo_restore(cr);

    /* ── the coil currents, then their sum ── */
    cairo_set_source_rgb(cr, st_coil[0][0], st_coil[0][1], st_coil[0][2]);
    mg_arrow(cr, cx, cy, cx + sc * cur[0], cy, 2.2);
    cairo_set_source_rgb(cr, st_coil[1][0], st_coil[1][1], st_coil[1][2]);
    mg_arrow(cr, cx, cy, cx, cy - sc * cur[1], 2.2);
    cairo_set_source_rgb(cr, MX_TEXT_R, MX_TEXT_G, MX_TEXT_B);
    mg_arrow(cr, cx, cy, cx + sc * cur[0], cy - sc * cur[1], 3.2);

    /* ── caption ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.0);
    cairo_set_source_rgb(cr, MX_SUBTEXT0_R, MX_SUBTEXT0_G, MX_SUBTEXT0_B);
    show_text_at(cr, cx, cy + rv + 26.0, "Current vectors (white = total)", 0.5);
}

/* ═══════════════════════════════════════════════════════════
   DRAWING — readout
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    st_draw_readout
 * Input:       cr (cairo_t*), v (const StepView*)
 * Output:      void
 * Description: The numbers at the moment the drawings show.
 **************************************************************/
static void st_draw_readout(cairo_t *cr, const StepView *v)
{
    char   txt[160], tm[32];
    double x = MG_PAD_SIDE + 8.0, y = v->mg.readY, T = v->mg.playT;
    double lag = st_lag_deg(v, T);

    cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11.0);
    cairo_set_source_rgb(cr, MX_GRAPH_TEXT_R, MX_GRAPH_TEXT_G, MX_GRAPH_TEXT_B);

    mg_fmt_time(tm, sizeof(tm), T);
    snprintf(txt, sizeof(txt), "At %s", tm);
    show_text_at(cr, x, y, txt, 0.0);
    snprintf(txt, sizeof(txt), "Position %9.3f°  (asked %.3f°)",
             mg_at(&v->mg, v->pos, T), mg_at(&v->mg, v->cmd, T));
    show_text_at(cr, x, y + 16.0, txt, 0.0);
    snprintf(txt, sizeof(txt), "Speed    %9.1f rpm (asked %.1f)",
             mg_at(&v->mg, v->spd, T), mg_at(&v->mg, v->spdcmd, T));
    show_text_at(cr, x, y + 32.0, txt, 0.0);

    /* lag gets its own colour once it is past the comfortable 90° */
    if (fabs(lag) > 90.0) cairo_set_source_rgb(cr, MX_PEACH_R, MX_PEACH_G, MX_PEACH_B);
    snprintf(txt, sizeof(txt), "Lag      %9.1f° electrical", lag);
    show_text_at(cr, x, y + 48.0, txt, 0.0);
    cairo_set_source_rgb(cr, MX_GRAPH_TEXT_R, MX_GRAPH_TEXT_G, MX_GRAPH_TEXT_B);

    snprintf(txt, sizeof(txt), "A %7.3f A    B %7.3f A",
             mg_at(&v->mg, v->ia, T), mg_at(&v->mg, v->ib, T));
    show_text_at(cr, x, y + 64.0, txt, 0.0);
}

/* ═══════════════════════════════════════════════════════════
   DRAWING — the time panels
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    st_draw_panels
 * Input:       cr (cairo_t*), v (const StepView*)
 * Output:      void
 * Description: Position, speed and coil currents against time,
 *              with every slipped tooth marked on the position plot.
 **************************************************************/
static void st_draw_panels(cairo_t *cr, const StepView *v)
{
    static const char *posLeg[] = { "rotor", "steps" };
    static const char *spdLeg[] = { "rotor", "profile" };
    static const char *curLeg[] = { "coil A", "coil B" };
    const double rotCol[2][3] = { { MX_SKY_R,  MX_SKY_G,  MX_SKY_B  },
                                  { MX_TEXT_R, MX_TEXT_G, MX_TEXT_B } };
    const MgPanel *p;
    char   tag[96];
    int    k;

    /* ── position: steps the driver sent against where the rotor went ── */
    p = &v->mg.pan[0];
    graph_xy_panel(cr, p->x, p->y, p->w, p->h, "", "", "Position  (°)",
                   v->mg.t, v->pos, v->mg.n, NULL, NULL, 0, NAN, p->ax, p->ay);
    mg_trace(cr, &v->mg, p, v->cmd, rotCol[1][0], rotCol[1][1], rotCol[1][2], 1.4, 1);
    mg_trace(cr, &v->mg, p, v->pos, rotCol[0][0], rotCol[0][1], rotCol[0][2], 2.0, 0);
    mg_panel_title(cr, p, v->nSlip > 0 ? "Position  (red = a slipped tooth)" : "Position",
                   posLeg, rotCol, 2);

    /* each slip: a red tick down the panel at the moment it happened */
    cairo_set_source_rgba(cr, MX_RED_R, MX_RED_G, MX_RED_B, 0.7);
    cairo_set_line_width(cr, 1.0);
    for (k = 0; k < v->nSlip; k++)
    {
        double x = mg_px(p, v->slip[k]);
        cairo_move_to(cr, x, p->y);
        cairo_line_to(cr, x, p->y + p->h);
    }
    cairo_stroke(cr);

    /* ── speed: the profile against what the rotor managed ── */
    p = &v->mg.pan[1];
    graph_xy_panel(cr, p->x, p->y, p->w, p->h, "", "", "Speed  (rpm)",
                   v->mg.t, v->spd, v->mg.n, NULL, NULL, 0, NAN, p->ax, p->ay);
    mg_trace(cr, &v->mg, p, v->spdcmd, rotCol[1][0], rotCol[1][1], rotCol[1][2], 1.4, 1);
    mg_trace(cr, &v->mg, p, v->spd,    rotCol[0][0], rotCol[0][1], rotCol[0][2], 1.6, 0);
    mg_panel_title(cr, p, "Speed", spdLeg, rotCol, 2);

    /* ── coil currents ── */
    p = &v->mg.pan[2];
    graph_xy_panel(cr, p->x, p->y, p->w, p->h, "", "Time  (s)", "Current  (A)",
                   v->mg.t, v->ia, v->mg.n, NULL, NULL, 0, NAN, p->ax, p->ay);
    mg_trace(cr, &v->mg, p, v->ia, st_coil[0][0], st_coil[0][1], st_coil[0][2], 1.2, 0);
    mg_trace(cr, &v->mg, p, v->ib, st_coil[1][0], st_coil[1][1], st_coil[1][2], 1.2, 0);
    mg_panel_title(cr, p, "Coil currents", curLeg, st_coil, 2);

    /* ── cursors and hover values ── */
    mg_draw_cursors(cr, &v->mg);
    if (v->mg.hoverT >= 0.0)
    {
        double T = v->mg.hoverT;

        snprintf(tag, sizeof(tag), "%.4g s:  %.3f°  (asked %.3f°)", T,
                 mg_at(&v->mg, v->pos, T), mg_at(&v->mg, v->cmd, T));
        mg_hover_tag(cr, &v->mg.pan[0], T, tag);
        snprintf(tag, sizeof(tag), "%.1f rpm  (asked %.1f)",
                 mg_at(&v->mg, v->spd, T), mg_at(&v->mg, v->spdcmd, T));
        mg_hover_tag(cr, &v->mg.pan[1], T, tag);
        snprintf(tag, sizeof(tag), "A %.3f   B %.3f A",
                 mg_at(&v->mg, v->ia, T), mg_at(&v->mg, v->ib, T));
        mg_hover_tag(cr, &v->mg.pan[2], T, tag);
    }
}

/*************************************************************
 * Function:    st_draw
 * Input:       cr (cairo_t*), w, h (int) — area size, v (StepView*)
 * Output:      void
 * Description: The whole picture; also refreshes the layout the
 *              mouse handlers use.
 **************************************************************/
static void st_draw(cairo_t *cr, int w, int h, StepView *v)
{
    cairo_set_source_rgb(cr, MX_GRAPH_BG_R, MX_GRAPH_BG_G, MX_GRAPH_BG_B);
    cairo_paint(cr);

    st_layout(v, w, h);
    st_draw_banner(cr, v, w);
    if (v->mg.pan[0].w < 160 || v->mg.pan[0].h < 50 || v->mg.drawS < 120)
        return;                              /* window dragged too small to be useful */

    st_draw_motor(cr, v);
    st_draw_vectors(cr, v);
    st_draw_readout(cr, v);
    st_draw_panels(cr, v);
}

/* ═══════════════════════════════════════════════════════════
   EVENT HANDLERS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    st_on_draw
 * Description: GtkDrawingArea draw function — hands over to st_draw.
 **************************************************************/
static void st_on_draw(GtkDrawingArea *da, cairo_t *cr, int w, int h, gpointer data)
{
    (void)da;
    st_draw(cr, w, h, (StepView *)data);
}

/*************************************************************
 * Function:    st_view_free
 * Input:       v (StepView*) — NULL is fine
 * Output:      void
 **************************************************************/
static void st_view_free(StepView *v)
{
    if (!v) return;
    g_free(v->mg.t);  g_free(v->cmd); g_free(v->pos); g_free(v->spdcmd);
    g_free(v->spd);   g_free(v->ia);  g_free(v->ib);  g_free(v->th);
    g_free(v->q);     g_free(v->slip);
    g_free(v);
}

/*************************************************************
 * Function:    st_on_destroy
 * Description: Window closed: stop the animation, free everything.
 **************************************************************/
static void st_on_destroy(GtkWidget *w, gpointer data)
{
    StepView *v = (StepView *)data;

    (void)w;
    mg_stop(&v->mg);
    st_view_free(v);
}

/* ═══════════════════════════════════════════════════════════
   PUBLIC — graph_window_open_stepper
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    graph_window_open_stepper
 * Input:       void — reads the $step_* results from parse
 * Output:      void
 * Description: Fetches every trace and result once, checks they
 *              agree on length, and builds the window.
 **************************************************************/
void graph_window_open_stepper(void)
{
    StepView *v;
    int       nn[8] = { 0 }, k;

    /* ── fetch everything from parse, once ── */
    v = g_new0(StepView, 1);
    v->mg.t   = graph_fetch_vector("step_t",      &v->mg.n);
    v->cmd    = graph_fetch_vector("step_cmd",    &nn[0]);
    v->pos    = graph_fetch_vector("step_pos",    &nn[1]);
    v->spdcmd = graph_fetch_vector("step_spdcmd", &nn[2]);
    v->spd    = graph_fetch_vector("step_spd",    &nn[3]);
    v->ia     = graph_fetch_vector("step_ia",     &nn[4]);
    v->ib     = graph_fetch_vector("step_ib",     &nn[5]);
    v->th     = graph_fetch_vector("step_theta",  &nn[6]);
    v->q      = graph_fetch_vector("step_q",      &nn[7]);
    v->slip   = graph_fetch_vector("step_slip",   &v->nSlip);

    /* every trace must be there and the same length as time */
    if (!v->mg.t || !v->cmd || !v->pos || !v->spdcmd || !v->spd || !v->ia ||
        !v->ib || !v->th || !v->q || v->mg.n < 2)
    {
        app_status_set("No stepper results yet — run the Stepping Motor first");
        st_view_free(v);
        return;
    }
    for (k = 0; k < 8; k++)
        if (nn[k] != v->mg.n)
        {
            app_status_set("Stepper results are incomplete — run the Stepping Motor again");
            st_view_free(v);
            return;
        }

    /* a lone -1 is parse's way of saying "no slips" */
    if (!v->slip || (v->nSlip == 1 && v->slip[0] < 0.0)) v->nSlip = 0;

    v->ok     = graph_fetch_scalar("step_ok") > 0.5;
    v->missed = graph_fetch_scalar("step_missed");
    v->err    = graph_fetch_scalar("step_err");
    v->tsync  = graph_fetch_scalar("step_tsync");
    v->angle  = graph_fetch_scalar("step_angle");
    v->moveT  = graph_fetch_scalar("step_time");
    v->rpmPk  = graph_fetch_scalar("step_rpm_pk");
    v->ipeak  = graph_fetch_scalar("step_ipeak");
    v->tneed  = graph_fetch_scalar("step_tneed");
    v->tavail = graph_fetch_scalar("step_tavail");
    v->res    = graph_fetch_scalar("step_res");
    v->Nr     = (int)graph_fetch_scalar("step_Nr");
    v->ms     = (int)graph_fetch_scalar("step_ms");
    if (v->Nr < 1) v->Nr = 50;                   /* the 1.8° motor everyone owns */

    /* ── things the drawing needs again and again ── */
    v->mg.tStep = v->mg.t[1] - v->mg.t[0];
    if (v->mg.tStep <= 0.0) v->mg.tStep = 1.0;
    v->iScale   = (v->ipeak > 1e-9) ? v->ipeak : 1.0;

    /* ── window: the shared frame is all this one needs ── */
    mg_window_begin(&v->mg, "Stepping Motor", 1200, 820);
    mg_window_finish(&v->mg, st_on_draw, v, G_CALLBACK(st_on_destroy),
                     "Graph: Stepping Motor — click or drag on a plot to scrub through the move");
}
