/* =============================================================================
 * File:         bldc_graph.c
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-04
 * Description:  Interactive brushless DC motor plot — see bldc_graph.h for
 *               what the mouse and buttons do.
 *
 *               Shape of the file (same genre as schrodinger_graph.c):
 *                 BldcView           everything one window knows
 *                 bg_layout()        value axes for the three time panels
 *                 bg_draw()          the whole picture, one Cairo pass
 *                 event handlers     the Currents button, and tidying up
 *                 graph_window_open_bldc()   fetch from parse, build
 *
 *               Playback, the mouse, the panel layout, cursors, arrows and
 *               the toolbar come from motor_graph.c, shared with the stepper
 *               window.  From graph.c: graph_xy_panel() for each time panel,
 *               graph_data_range(), nice_range(), show_text_at(),
 *               graph_fetch_vector() / graph_fetch_scalar().  Colours all
 *               come from colors.h.
 * ============================================================================= */

#include "bldc_graph.h"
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

#define BG_MAX_COILS       36     /* past 12 pole pairs the drawing gets mushy */
#define BG_TWO_PI          MG_TWO_PI

/* phase colours, used for the coils, the arrows and the phase traces */
static const double bg_phase[3][3] =
{
    { MX_RED_R,   MX_RED_G,   MX_RED_B   },    /* a */
    { MX_GREEN_R, MX_GREEN_G, MX_GREEN_B },    /* b */
    { MX_BLUE_R,  MX_BLUE_G,  MX_BLUE_B  },    /* c */
};

/* ═══════════════════════════════════════════════════════════
   WINDOW STATE
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Struct:      BldcView
 * Description: Everything one motor window owns.  The results
 *              are fetched once; after that the window never
 *              talks to parse again, so new runs in the main
 *              window can't pull the rug out from under it.
 *              mg must stay first: motor_graph.c is handed a
 *              pointer to it and the two have to be the same.
 **************************************************************/
typedef struct
{
    MgView     mg;           /* time base, playback, layout, widgets     */

    /* ── traces from parse, all mg.n long ── */
    double    *spd, *id, *iq, *ia, *ib, *ic, *th, *te, *tl;

    /* ── results from parse ── */
    double     rpm, tload, rise, over, settle, dip, recover;
    double     ipeak, eff, power, sserr, rpmMax, Tpeak;
    int        P, vsat;

    /* ── worked out once ── */
    double     iScale;       /* current that fills an arrow / a coil     */

    /* ── what the user is doing ── */
    gboolean   showPhase;    /* phase currents instead of dq             */
} BldcView;

/* ═══════════════════════════════════════════════════════════
   LAYOUT
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    bg_layout
 * Input:       v (BldcView*), w, h (double) — drawing area size
 * Output:      void
 * Description: The shared layout places everything; this sets
 *              what each panel's value axis spans.
 **************************************************************/
static void bg_layout(BldcView *v, double w, double h)
{
    double lo, hi;

    mg_layout(&v->mg, w, h);

    /* speed, with the command in range too */
    graph_data_range(v->spd, v->mg.n, &v->rpm, 1, 0.08, &lo, &hi);
    if (lo > 0.0) lo = 0.0;
    if (hi < 0.0) hi = 0.0;
    nice_range(lo, hi, &v->mg.pan[0].ay.lo, &v->mg.pan[0].ay.hi, &v->mg.pan[0].ay.step);

    /* currents, whichever pair or trio is showing */
    if (v->showPhase) mg_range3(v->ia, v->ib, v->ic, v->mg.n, &lo, &hi);
    else              mg_range3(v->iq, v->id, NULL,  v->mg.n, &lo, &hi);
    nice_range(lo, hi, &v->mg.pan[1].ay.lo, &v->mg.pan[1].ay.hi, &v->mg.pan[1].ay.step);

    /* torque: motor against load */
    mg_range3(v->te, v->tl, NULL, v->mg.n, &lo, &hi);
    nice_range(lo, hi, &v->mg.pan[2].ay.lo, &v->mg.pan[2].ay.hi, &v->mg.pan[2].ay.step);
}

/* ═══════════════════════════════════════════════════════════
   DRAWING — banner
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    bg_draw_banner
 * Input:       cr (cairo_t*), v (const BldcView*), w (double)
 * Output:      void
 * Description: Title, the answers worth knowing, whether the motor
 *              and drive coped, and what the mouse can do.
 **************************************************************/
static void bg_draw_banner(cairo_t *cr, const BldcView *v, double w)
{
    char txt[320], a[32], b[32], c[32];

    /* ── title ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 14.0);
    cairo_set_source_rgb(cr, MX_GRAPH_TITLE_R, MX_GRAPH_TITLE_G, MX_GRAPH_TITLE_B);
    show_text_at(cr, w / 2.0, 22.0, "Brushless DC Motor — Field-Oriented Control", 0.5);

    /* ── line 1: the answers ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11.0);
    cairo_set_source_rgb(cr, MX_GRAPH_TEXT_R, MX_GRAPH_TEXT_G, MX_GRAPH_TEXT_B);
    mg_fmt_time(a, sizeof(a), v->rise);
    if (v->settle >= 0.0) mg_fmt_time(b, sizeof(b), v->settle);
    else                  snprintf(b, sizeof(b), "never");
    if (v->recover >= 0.0) mg_fmt_time(c, sizeof(c), v->recover);
    else                   snprintf(c, sizeof(c), "never");
    snprintf(txt, sizeof(txt),
             "Rise %s  •  overshoot %.3g%%  •  settled by %s  •  load dip %.4g rpm, "
             "back in %s  •  peak %.3g A  •  %.3g%% efficient",
             v->rise >= 0.0 ? a : "—", v->over, b, v->dip, c, v->ipeak, v->eff);
    show_text_at(cr, w / 2.0, 42.0, txt, 0.5);

    /* ── line 2: did the motor and drive cope? ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    if (fabs(v->rpm) > v->rpmMax)
    {
        cairo_set_source_rgb(cr, MX_PEACH_R, MX_PEACH_G, MX_PEACH_B);
        snprintf(txt, sizeof(txt),
                 "%.0f rpm is faster than this motor can spin on this supply "
                 "(top speed %.0f rpm) — raise the supply voltage", v->rpm, v->rpmMax);
    }
    else if (v->tl[v->mg.n - 1] > v->Tpeak * 1.0000001 || -v->tl[v->mg.n - 1] > v->Tpeak * 1.0000001)
    {
        cairo_set_source_rgb(cr, MX_PEACH_R, MX_PEACH_G, MX_PEACH_B);
        snprintf(txt, sizeof(txt),
                 "The load is more than the motor can push at the current limit "
                 "(%.3g N·m) — it stalls.  Raise the current limit", v->Tpeak);
    }
    else if (v->vsat)
    {
        cairo_set_source_rgb(cr, MX_PEACH_R, MX_PEACH_G, MX_PEACH_B);
        snprintf(txt, sizeof(txt),
                 "The drive ran out of voltage for part of the run — "
                 "more supply voltage gives the current loops room to work");
    }
    else
    {
        cairo_set_source_rgb(cr, MX_GREEN_R, MX_GREEN_G, MX_GREEN_B);
        snprintf(txt, sizeof(txt),
                 "Motor and drive handle this run: top speed %.0f rpm, peak torque %.3g N·m",
                 v->rpmMax, v->Tpeak);
    }
    show_text_at(cr, w / 2.0, 60.0, txt, 0.5);

    /* ── line 3: what to do ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_source_rgb(cr, MX_YELLOW_R, MX_YELLOW_G, MX_YELLOW_B);
    show_text_at(cr, w / 2.0, 82.0,
                 "Click or drag on a plot to jump the motor to that moment.  "
                 "Hover to read values.  The white arrow should sit on q.", 0.5);
}

/* ═══════════════════════════════════════════════════════════
   DRAWING — the motor cross-section
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    bg_draw_motor
 * Input:       cr (cairo_t*), v (const BldcView*)
 * Output:      void
 * Description: Stator with 3P coils, each lit by its phase current,
 *              around a rotor of 2P magnets turned to the shaft
 *              angle at playT.  Screen angles run anticlockwise,
 *              like the maths, which means flipping y.
 **************************************************************/
static void bg_draw_motor(cairo_t *cr, const BldcView *v)
{
    double cx = v->mg.motorX, cy = v->mg.motorY;
    double R0 = v->mg.drawS * 0.44;                 /* stator outside        */
    double Ry = R0 * 0.82;                       /* stator yoke inside    */
    double Rt = R0 * 0.60;                       /* tooth tips            */
    double Rr = R0 * 0.55;                       /* rotor outside         */
    double thm = mg_at(&v->mg, v->th, v->mg.playT);
    double cur[3];
    double ang, half, frac, mx, my;
    int    nPairs = (v->P > BG_MAX_COILS / 3) ? BG_MAX_COILS / 3 : v->P;
    int    nCoil  = 3 * nPairs;
    int    k, j;

    cur[0] = mg_at(&v->mg, v->ia, v->mg.playT);
    cur[1] = mg_at(&v->mg, v->ib, v->mg.playT);
    cur[2] = mg_at(&v->mg, v->ic, v->mg.playT);

    /* ── stator yoke: a grey ring ── */
    cairo_set_source_rgb(cr, MX_SURFACE2_R, MX_SURFACE2_G, MX_SURFACE2_B);
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, R0, 0, BG_TWO_PI);
    cairo_arc_negative(cr, cx, cy, Ry, BG_TWO_PI, 0);
    cairo_fill(cr);

    /* ── teeth with coils.  Coil k sits 120 electrical degrees past
          coil k-1, so a, b, c repeat around the stator P times ── */
    half = M_PI / nCoil * 0.55;
    for (k = 0; k < nCoil; k++)
    {
        int phase = k % 3;
        ang  = BG_TWO_PI * k / nCoil;
        frac = fabs(cur[phase]) / v->iScale;
        if (frac > 1.0) frac = 1.0;

        /* tooth body, glowing in proportion to its current */
        cairo_new_path(cr);
        cairo_move_to(cr, cx + Ry * cos(ang - half), cy - Ry * sin(ang - half));
        cairo_line_to(cr, cx + Rt * cos(ang - half), cy - Rt * sin(ang - half));
        cairo_line_to(cr, cx + Rt * cos(ang + half), cy - Rt * sin(ang + half));
        cairo_line_to(cr, cx + Ry * cos(ang + half), cy - Ry * sin(ang + half));
        cairo_close_path(cr);
        cairo_set_source_rgb(cr, MX_SURFACE2_R, MX_SURFACE2_G, MX_SURFACE2_B);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, bg_phase[phase][0], bg_phase[phase][1],
                              bg_phase[phase][2], 0.12 + 0.88 * frac);
        cairo_fill(cr);

        /* which way the current flows: dot = out of the page,
           cross = into it — the arrow seen from the tip or the tail */
        if (frac > 0.05)
        {
            double r = (Ry + Rt) / 2.0, s = half * r * 0.45;
            mx = cx + r * cos(ang);
            my = cy - r * sin(ang);
            cairo_set_source_rgb(cr, MX_GRAPH_BG_R, MX_GRAPH_BG_G, MX_GRAPH_BG_B);
            cairo_set_line_width(cr, 1.4);
            cairo_new_path(cr);
            cairo_arc(cr, mx, my, s, 0, BG_TWO_PI);
            cairo_stroke(cr);
            if (cur[phase] > 0.0)
            {
                cairo_new_path(cr);
                cairo_arc(cr, mx, my, s * 0.3, 0, BG_TWO_PI);
                cairo_fill(cr);
            }
            else
            {
                cairo_move_to(cr, mx - s * 0.6, my - s * 0.6);
                cairo_line_to(cr, mx + s * 0.6, my + s * 0.6);
                cairo_move_to(cr, mx + s * 0.6, my - s * 0.6);
                cairo_line_to(cr, mx - s * 0.6, my + s * 0.6);
                cairo_stroke(cr);
            }
        }
    }

    /* ── rotor: 2P magnets, north (light) and south (dark) taking
          turns, all turned to the shaft angle.  Grey on purpose:
          in this window colour always means current ── */
    half = M_PI / (2 * nPairs) * 0.92;
    for (j = 0; j < 2 * nPairs; j++)
    {
        ang = thm + M_PI * j / nPairs;
        cairo_new_path(cr);
        /* Cairo's angles run clockwise on screen, so negate ours */
        cairo_arc(cr, cx, cy, Rr, -(ang + half), -(ang - half));
        cairo_arc_negative(cr, cx, cy, Rr * 0.72, -(ang - half), -(ang + half));
        cairo_close_path(cr);
        if (j % 2 == 0) cairo_set_source_rgb(cr, MX_SUBTEXT0_R, MX_SUBTEXT0_G, MX_SUBTEXT0_B);
        else            cairo_set_source_rgb(cr, MX_SURFACE2_R, MX_SURFACE2_G, MX_SURFACE2_B);
        cairo_fill(cr);

        if (nPairs <= 6)
        {
            /* dark letters on the light pole, light on the dark one */
            if (j % 2 == 0) cairo_set_source_rgb(cr, MX_GRAPH_BG_R, MX_GRAPH_BG_G, MX_GRAPH_BG_B);
            else            cairo_set_source_rgb(cr, MX_TEXT_R, MX_TEXT_G, MX_TEXT_B);
            cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 10.0);
            show_text_at(cr, cx + Rr * 0.86 * cos(ang), cy - Rr * 0.86 * sin(ang) + 4.0,
                         (j % 2 == 0) ? "N" : "S", 0.5);
        }
    }

    /* rotor iron and a white mark, so slow turns are still visible */
    cairo_set_source_rgb(cr, MX_GRAPH_PANEL_R, MX_GRAPH_PANEL_G, MX_GRAPH_PANEL_B);
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, Rr * 0.72, 0, BG_TWO_PI);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, MX_TEXT_R, MX_TEXT_G, MX_TEXT_B);
    cairo_set_line_width(cr, 3.0);
    cairo_move_to(cr, cx, cy);
    cairo_line_to(cr, cx + Rr * 0.62 * cos(thm), cy - Rr * 0.62 * sin(thm));
    cairo_stroke(cr);
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, Rr * 0.12, 0, BG_TWO_PI);
    cairo_fill(cr);

    /* ── caption ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.0);
    cairo_set_source_rgb(cr, MX_SUBTEXT0_R, MX_SUBTEXT0_G, MX_SUBTEXT0_B);
    show_text_at(cr, cx, cy + R0 + 14.0,
                 v->P > nPairs ? "Motor (drawn with 12 pole pairs)" : "Motor", 0.5);
}

/* ═══════════════════════════════════════════════════════════
   DRAWING — the current vectors
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    bg_draw_vectors
 * Input:       cr (cairo_t*), v (const BldcView*)
 * Output:      void
 * Description: The picture FOC is built on.  Each phase current is
 *              an arrow on its own axis; together they make one
 *              current vector (white).  The d axis points along the
 *              magnet, q is 90 degrees ahead.  Current on q makes
 *              torque; current on d just makes heat.
 **************************************************************/
static void bg_draw_vectors(cairo_t *cr, const BldcView *v)
{
    const double dash[] = { 5.0, 4.0 };
    static const char *axName[3] = { "a", "b", "c" };
    double cx = v->mg.vecX, cy = v->mg.vecY;
    double rv = v->mg.drawS * 0.38;
    double sc = rv / v->iScale;                       /* pixels per amp */
    double the = v->P * mg_at(&v->mg, v->th, v->mg.playT);    /* electrical angle */
    double cur[3], ang, sx, sy;
    int    k;

    cur[0] = mg_at(&v->mg, v->ia, v->mg.playT);
    cur[1] = mg_at(&v->mg, v->ib, v->mg.playT);
    cur[2] = mg_at(&v->mg, v->ic, v->mg.playT);

    /* ── the three fixed axes, labelled at their ends ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.0);
    for (k = 0; k < 3; k++)
    {
        ang = BG_TWO_PI * k / 3.0;
        cairo_set_source_rgba(cr, bg_phase[k][0], bg_phase[k][1], bg_phase[k][2], 0.35);
        cairo_set_line_width(cr, 1.0);
        cairo_move_to(cr, cx - rv * cos(ang), cy + rv * sin(ang));
        cairo_line_to(cr, cx + rv * cos(ang), cy - rv * sin(ang));
        cairo_stroke(cr);
        cairo_set_source_rgb(cr, bg_phase[k][0], bg_phase[k][1], bg_phase[k][2]);
        show_text_at(cr, cx + (rv + 12.0) * cos(ang), cy - (rv + 12.0) * sin(ang) + 4.0,
                     axName[k], 0.5);
    }

    /* ── d and q, turning with the magnet ── */
    cairo_save(cr);
    cairo_set_dash(cr, dash, 2, 0);
    cairo_set_line_width(cr, 1.3);
    cairo_set_source_rgb(cr, MX_PEACH_R, MX_PEACH_G, MX_PEACH_B);
    cairo_move_to(cr, cx, cy);
    cairo_line_to(cr, cx + rv * cos(the), cy - rv * sin(the));
    cairo_stroke(cr);
    cairo_set_source_rgb(cr, MX_TEAL_R, MX_TEAL_G, MX_TEAL_B);
    cairo_move_to(cr, cx, cy);
    cairo_line_to(cr, cx + rv * cos(the + M_PI / 2), cy - rv * sin(the + M_PI / 2));
    cairo_stroke(cr);
    cairo_restore(cr);
    cairo_set_source_rgb(cr, MX_PEACH_R, MX_PEACH_G, MX_PEACH_B);
    show_text_at(cr, cx + (rv + 10.0) * cos(the), cy - (rv + 10.0) * sin(the) + 4.0, "d", 0.5);
    cairo_set_source_rgb(cr, MX_TEAL_R, MX_TEAL_G, MX_TEAL_B);
    show_text_at(cr, cx + (rv + 10.0) * cos(the + M_PI / 2),
                 cy - (rv + 10.0) * sin(the + M_PI / 2) + 4.0, "q", 0.5);

    /* ── each phase's arrow on its own axis; a negative current
          simply points the other way ── */
    for (k = 0; k < 3; k++)
    {
        ang = BG_TWO_PI * k / 3.0;
        cairo_set_source_rgb(cr, bg_phase[k][0], bg_phase[k][1], bg_phase[k][2]);
        mg_arrow(cr, cx, cy, cx + sc * cur[k] * cos(ang), cy - sc * cur[k] * sin(ang), 2.2);
    }

    /* ── their sum: 2/3 (a + b at 120° + c at 240°) — the one
          current vector the controller actually steers ── */
    sx = (2.0 / 3.0) * (cur[0] + cur[1] * cos(BG_TWO_PI / 3) + cur[2] * cos(2 * BG_TWO_PI / 3));
    sy = (2.0 / 3.0) * (         cur[1] * sin(BG_TWO_PI / 3) + cur[2] * sin(2 * BG_TWO_PI / 3));
    cairo_set_source_rgb(cr, MX_TEXT_R, MX_TEXT_G, MX_TEXT_B);
    mg_arrow(cr, cx, cy, cx + sc * sx, cy - sc * sy, 3.2);

    /* ── caption ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.0);
    cairo_set_source_rgb(cr, MX_SUBTEXT0_R, MX_SUBTEXT0_G, MX_SUBTEXT0_B);
    show_text_at(cr, cx, cy + rv + 26.0, "Current vectors (white = total)", 0.5);
}

/* ═══════════════════════════════════════════════════════════
   DRAWING — readout under the drawings
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    bg_draw_readout
 * Input:       cr (cairo_t*), v (const BldcView*)
 * Output:      void
 * Description: The numbers at the moment the drawings show.
 **************************************************************/
static void bg_draw_readout(cairo_t *cr, const BldcView *v)
{
    char   txt[160], tm[32];
    double x = MG_PAD_SIDE + 8.0, y = v->mg.readY, T = v->mg.playT;

    cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11.0);
    cairo_set_source_rgb(cr, MX_GRAPH_TEXT_R, MX_GRAPH_TEXT_G, MX_GRAPH_TEXT_B);

    mg_fmt_time(tm, sizeof(tm), T);
    snprintf(txt, sizeof(txt), "At %s", tm);
    show_text_at(cr, x, y, txt, 0.0);
    snprintf(txt, sizeof(txt), "Speed    %8.1f rpm   (asked %.0f)", mg_at(&v->mg, v->spd, T), v->rpm);
    show_text_at(cr, x, y + 16.0, txt, 0.0);
    snprintf(txt, sizeof(txt), "Torque   %8.4f N·m  (load %.3g)", mg_at(&v->mg, v->te, T), mg_at(&v->mg, v->tl, T));
    show_text_at(cr, x, y + 32.0, txt, 0.0);
    snprintf(txt, sizeof(txt), "iq %7.3f A    id %7.3f A", mg_at(&v->mg, v->iq, T), mg_at(&v->mg, v->id, T));
    show_text_at(cr, x, y + 48.0, txt, 0.0);
    snprintf(txt, sizeof(txt), "a %6.2f  b %6.2f  c %6.2f A",
             mg_at(&v->mg, v->ia, T), mg_at(&v->mg, v->ib, T), mg_at(&v->mg, v->ic, T));
    show_text_at(cr, x, y + 64.0, txt, 0.0);
}

/* ═══════════════════════════════════════════════════════════
   DRAWING — the time panels
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    bg_draw_panels
 * Input:       cr (cairo_t*), v (const BldcView*)
 * Output:      void
 * Description: Speed, currents and torque against time.  The shared
 *              panel helper draws frame, grid, ticks and the first
 *              trace; the traces are then drawn again on top in
 *              this window's own colours, plus the extra series.
 **************************************************************/
static void bg_draw_panels(cairo_t *cr, const BldcView *v)
{
    static const char *spdLeg[]   = { "speed", "command" };
    static const char *dqLeg[]    = { "iq (torque)", "id (wasted)" };
    static const char *phLeg[]    = { "a", "b", "c" };
    static const char *tqLeg[]    = { "motor", "load" };
    const double spdCol[2][3] = { { MX_SKY_R,   MX_SKY_G,   MX_SKY_B   },
                                  { MX_TEXT_R,  MX_TEXT_G,  MX_TEXT_B  } };
    const double dqCol[2][3]  = { { MX_TEAL_R,  MX_TEAL_G,  MX_TEAL_B  },
                                  { MX_PEACH_R, MX_PEACH_G, MX_PEACH_B } };
    const double tqCol[2][3]  = { { MX_MAUVE_R, MX_MAUVE_G, MX_MAUVE_B },
                                  { MX_PEACH_R, MX_PEACH_G, MX_PEACH_B } };
    const MgPanel *p;
    char   tag[96];

    /* ── speed, with the command as the panel's dashed reference ── */
    p = &v->mg.pan[0];
    graph_xy_panel(cr, p->x, p->y, p->w, p->h, "", "", "Speed  (rpm)",
                   v->mg.t, v->spd, v->mg.n, NULL, NULL, 0, v->rpm, p->ax, p->ay);
    mg_trace(cr, &v->mg, p, v->spd, spdCol[0][0], spdCol[0][1], spdCol[0][2], 2.0, 0);
    mg_panel_title(cr, p, "Speed", spdLeg, spdCol, 2);

    /* ── currents: dq or the three phases ── */
    p = &v->mg.pan[1];
    if (v->showPhase)
    {
        graph_xy_panel(cr, p->x, p->y, p->w, p->h, "", "", "Current  (A)",
                       v->mg.t, v->ia, v->mg.n, NULL, NULL, 0, NAN, p->ax, p->ay);
        mg_trace(cr, &v->mg, p, v->ia, bg_phase[0][0], bg_phase[0][1], bg_phase[0][2], 1.0, 0);
        mg_trace(cr, &v->mg, p, v->ib, bg_phase[1][0], bg_phase[1][1], bg_phase[1][2], 1.0, 0);
        mg_trace(cr, &v->mg, p, v->ic, bg_phase[2][0], bg_phase[2][1], bg_phase[2][2], 1.0, 0);
        mg_panel_title(cr, p, "Phase currents", phLeg, bg_phase, 3);
    }
    else
    {
        graph_xy_panel(cr, p->x, p->y, p->w, p->h, "", "", "Current  (A)",
                       v->mg.t, v->iq, v->mg.n, NULL, NULL, 0, NAN, p->ax, p->ay);
        mg_trace(cr, &v->mg, p, v->iq, dqCol[0][0], dqCol[0][1], dqCol[0][2], 2.0, 0);
        mg_trace(cr, &v->mg, p, v->id, dqCol[1][0], dqCol[1][1], dqCol[1][2], 1.6, 0);
        mg_panel_title(cr, p, "Currents in the magnet's frame", dqLeg, dqCol, 2);
    }

    /* ── torque: what the motor makes against what the load asks ── */
    p = &v->mg.pan[2];
    graph_xy_panel(cr, p->x, p->y, p->w, p->h, "", "Time  (s)", "Torque  (N·m)",
                   v->mg.t, v->te, v->mg.n, NULL, NULL, 0, NAN, p->ax, p->ay);
    mg_trace(cr, &v->mg, p, v->te, tqCol[0][0], tqCol[0][1], tqCol[0][2], 2.0, 0);
    mg_trace(cr, &v->mg, p, v->tl, tqCol[1][0], tqCol[1][1], tqCol[1][2], 1.6, 1);
    mg_panel_title(cr, p, "Torque", tqLeg, tqCol, 2);

    /* ── cursors: the play moment through all three, and the hover
          line with its values ── */
    mg_draw_cursors(cr, &v->mg);

    if (v->mg.hoverT >= 0.0)
    {
        snprintf(tag, sizeof(tag), "%.4g s:  %.1f rpm", v->mg.hoverT, mg_at(&v->mg, v->spd, v->mg.hoverT));
        mg_hover_tag(cr, &v->mg.pan[0], v->mg.hoverT, tag);
        if (v->showPhase)
            snprintf(tag, sizeof(tag), "a %.2f  b %.2f  c %.2f A",
                     mg_at(&v->mg, v->ia, v->mg.hoverT), mg_at(&v->mg, v->ib, v->mg.hoverT),
                     mg_at(&v->mg, v->ic, v->mg.hoverT));
        else
            snprintf(tag, sizeof(tag), "iq %.3f A   id %.3f A",
                     mg_at(&v->mg, v->iq, v->mg.hoverT), mg_at(&v->mg, v->id, v->mg.hoverT));
        mg_hover_tag(cr, &v->mg.pan[1], v->mg.hoverT, tag);
        snprintf(tag, sizeof(tag), "motor %.4f   load %.3g N·m",
                 mg_at(&v->mg, v->te, v->mg.hoverT), mg_at(&v->mg, v->tl, v->mg.hoverT));
        mg_hover_tag(cr, &v->mg.pan[2], v->mg.hoverT, tag);
    }
}

/*************************************************************
 * Function:    bg_draw
 * Input:       cr (cairo_t*), w, h (int) — area size, v (BldcView*)
 * Output:      void
 * Description: The whole picture.  Also refreshes v's layout, which
 *              the mouse handlers then use to find what was clicked.
 **************************************************************/
static void bg_draw(cairo_t *cr, int w, int h, BldcView *v)
{
    cairo_set_source_rgb(cr, MX_GRAPH_BG_R, MX_GRAPH_BG_G, MX_GRAPH_BG_B);
    cairo_paint(cr);

    bg_layout(v, w, h);
    bg_draw_banner(cr, v, w);
    if (v->mg.pan[0].w < 160 || v->mg.pan[0].h < 50 || v->mg.drawS < 120)
        return;                              /* window dragged too small to be useful */

    bg_draw_motor(cr, v);
    bg_draw_vectors(cr, v);
    bg_draw_readout(cr, v);
    bg_draw_panels(cr, v);
}

/* ═══════════════════════════════════════════════════════════
   EVENT HANDLERS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    bg_on_draw
 * Description: GtkDrawingArea draw function — hands over to bg_draw.
 **************************************************************/
static void bg_on_draw(GtkDrawingArea *da, cairo_t *cr, int w, int h, gpointer data)
{
    (void)da;
    bg_draw(cr, w, h, (BldcView *)data);
}

/*************************************************************
 * Function:    bg_on_phase_toggled
 * Description: Currents panel: dq currents or the three phases.
 **************************************************************/
static void bg_on_phase_toggled(GtkToggleButton *btn, gpointer data)
{
    BldcView *v = (BldcView *)data;

    v->showPhase = gtk_toggle_button_get_active(btn);
    gtk_button_set_label(GTK_BUTTON(btn),
                         v->showPhase ? "Currents: a b c" : "Currents: iq id");
    gtk_widget_queue_draw(v->mg.da);
}

/*************************************************************
 * Function:    bg_view_free
 * Input:       v (BldcView*) — NULL is fine
 * Output:      void
 **************************************************************/
static void bg_view_free(BldcView *v)
{
    if (!v) return;
    g_free(v->mg.t); g_free(v->spd); g_free(v->id); g_free(v->iq);
    g_free(v->ia);   g_free(v->ib);  g_free(v->ic); g_free(v->th);
    g_free(v->te);   g_free(v->tl);
    g_free(v);
}

/*************************************************************
 * Function:    bg_on_destroy
 * Description: Window closed: stop the animation, free everything.
 **************************************************************/
static void bg_on_destroy(GtkWidget *w, gpointer data)
{
    BldcView *v = (BldcView *)data;

    (void)w;
    mg_stop(&v->mg);
    bg_view_free(v);
}

/* ═══════════════════════════════════════════════════════════
   PUBLIC — graph_window_open_bldc
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    graph_window_open_bldc
 * Input:       void — reads the $bldc_* results from parse
 * Output:      void
 * Description: Fetches every trace and result once, checks they
 *              all agree on length, and builds the window.
 **************************************************************/
void graph_window_open_bldc(void)
{
    BldcView  *v;
    GtkWidget *toolbar, *btn;
    int        nn[9] = { 0 }, k;

    /* ── fetch everything from parse, once ── */
    v = g_new0(BldcView, 1);
    v->mg.t = graph_fetch_vector("bldc_t",      &v->mg.n);
    v->spd  = graph_fetch_vector("bldc_speed",  &nn[0]);
    v->id   = graph_fetch_vector("bldc_id",     &nn[1]);
    v->iq   = graph_fetch_vector("bldc_iq",     &nn[2]);
    v->ia   = graph_fetch_vector("bldc_ia",     &nn[3]);
    v->ib   = graph_fetch_vector("bldc_ib",     &nn[4]);
    v->ic   = graph_fetch_vector("bldc_ic",     &nn[5]);
    v->th   = graph_fetch_vector("bldc_theta",  &nn[6]);
    v->te   = graph_fetch_vector("bldc_torque", &nn[7]);
    v->tl   = graph_fetch_vector("bldc_load",   &nn[8]);

    /* every trace must be there and the same length as time */
    if (!v->mg.t || !v->spd || !v->id || !v->iq || !v->ia || !v->ib || !v->ic ||
        !v->th || !v->te || !v->tl || v->mg.n < 2)
    {
        app_status_set("No motor results yet — run the Brushless DC Motor first");
        bg_view_free(v);
        return;
    }
    for (k = 0; k < 9; k++)
        if (nn[k] != v->mg.n)
        {
            app_status_set("Motor results are incomplete — run the Brushless DC Motor again");
            bg_view_free(v);
            return;
        }

    v->rpm     = graph_fetch_scalar("bldc_rpm");
    v->tload   = graph_fetch_scalar("bldc_tload");
    v->rise    = graph_fetch_scalar("bldc_rise");
    v->over    = graph_fetch_scalar("bldc_over");
    v->settle  = graph_fetch_scalar("bldc_settle");
    v->dip     = graph_fetch_scalar("bldc_dip");
    v->recover = graph_fetch_scalar("bldc_recover");
    v->ipeak   = graph_fetch_scalar("bldc_ipeak");
    v->eff     = graph_fetch_scalar("bldc_eff");
    v->power   = graph_fetch_scalar("bldc_power");
    v->sserr   = graph_fetch_scalar("bldc_sserr");
    v->rpmMax  = graph_fetch_scalar("bldc_rpm_max");
    v->Tpeak   = graph_fetch_scalar("bldc_Tpeak");
    v->P       = (int)graph_fetch_scalar("bldc_P");
    v->vsat    = graph_fetch_scalar("bldc_vsat") > 0.5;
    if (v->P < 1) v->P = 1;

    /* ── things the drawing needs again and again ── */
    v->mg.tStep = v->mg.t[1] - v->mg.t[0];
    if (v->mg.tStep <= 0.0) v->mg.tStep = 1.0;
    v->iScale   = (v->ipeak > 1e-9) ? v->ipeak : 1.0;

    /* ── window: shared frame, plus this window's one toggle ── */
    toolbar = mg_window_begin(&v->mg, "Brushless DC Motor", 1200, 820);

    btn = mg_toolbar_button(toolbar, gtk_toggle_button_new_with_label("Currents: iq id"),
                            "mathrix-run-btn",
                            "Show the currents in the magnet's frame (iq makes torque, "
                            "id makes heat) or the three phase currents a scope would see");
    g_signal_connect(btn, "toggled", G_CALLBACK(bg_on_phase_toggled), v);

    mg_window_finish(&v->mg, bg_on_draw, v, G_CALLBACK(bg_on_destroy),
                     "Graph: Brushless DC Motor — click or drag on a plot to scrub through the run");
}
