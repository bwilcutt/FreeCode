/* =============================================================================
 * File:         bode_graph.c
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-26
 * Description:  Interactive frequency response plot — see bode_graph.h for what
 *               the mouse, the slider and the buttons do.
 *
 *               Shape of the file (same genre as bldc_graph.c):
 *                 BodeView           everything one window knows
 *                 fr_fetch()         results in from parse
 *                 fr_layout()        value axes for the three panels
 *                 fr_draw()          the whole picture, one Cairo pass
 *                 event handlers     the gain slider, and tidying up
 *                 graph_window_open_bode()   build the window
 *
 *               Playback, the mouse, the layout, the cursors and the toolbar
 *               come from motor_graph.c.  That code thinks it is moving
 *               through time.  Here "time" is decades above the lowest
 *               frequency, which are just as evenly spaced and much less
 *               inclined to run out.
 * ============================================================================= */

#include "bode_graph.h"
#include "graph.h"
#include "motor_graph.h"
#include "input_form.h"
#include "app_state.h"
#include "colors.h"
#include "pipe_mgr.h"

#include <gtk/gtk.h>
#include <cairo.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

/* ═══════════════════════════════════════════════════════════
   LOOK
   ═══════════════════════════════════════════════════════════ */

#define FR_NO_LIMIT      998.0    /* parse says 999 for "nothing limits it"     */
#define FR_PLANE_SPAN    2.4      /* the loop plot shows this far from centre   */
#define FR_WAVES         2.5      /* wiggles drawn in the in/out picture        */
#define FR_MAG_LO        (-100.0) /* past these the plots are just wallpaper    */
#define FR_MAG_HI        100.0
#define FR_PHASE_LO      (-540.0)
#define FR_BOOST_DB      30.0     /* the slider goes this far each way          */

/* ═══════════════════════════════════════════════════════════
   WINDOW STATE
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Struct:      BodeView
 * Description: Everything one window owns.  mg must stay first:
 *              motor_graph.c is handed a pointer to it and the two
 *              have to be the same.
 **************************************************************/
typedef struct
{
    MgView     mg;           /* mg.t = decades above the lowest frequency */

    /* ── traces from parse, all mg.n long ── */
    double    *lf, *mag, *phase, *re, *im, *cl;

    /* ── results from parse ── */
    int        stable;
    double     gm, fpc, pm, fc, dm, ms, bw, peak;

    /* ── the gain slider ── */
    char       cmd[1024];    /* the command that made this loop           */
    double     boost;        /* dB, as shown                              */
    guint      idleId;       /* a refresh is waiting to happen            */
    GtkWidget *slider;
    GtkWidget *boostLbl;
} BodeView;

/* ═══════════════════════════════════════════════════════════
   NUMBERS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    fr_freq
 * Input:       v (const BodeView*), t (double) — decades up the axis
 * Output:      double — that frequency, Hz
 **************************************************************/
static double fr_freq(const BodeView *v, double t)
{
    return pow(10.0, v->lf[0] + t);
}

/*************************************************************
 * Function:    fr_place
 * Input:       v (const BodeView*), f (double) — Hz
 * Output:      double — decades up the axis, or -1 if f is off it
 **************************************************************/
static double fr_place(const BodeView *v, double f)
{
    double t;

    if (f <= 0.0) return -1.0;
    t = log10(f) - v->lf[0];
    return (t < 0.0 || t > v->mg.t[v->mg.n - 1]) ? -1.0 : t;
}

/*************************************************************
 * Function:    fr_fmt_freq
 * Input:       out (char*), len (size_t), f (double) — Hz
 * Output:      void — "3.2 mHz", "51 Hz" or "1.6 kHz"
 **************************************************************/
static void fr_fmt_freq(char *out, size_t len, double f)
{
    if      (f < 0.0995) snprintf(out, len, "%.3g mHz", f * 1e3);
    else if (f < 999.5)  snprintf(out, len, "%.3g Hz",  f);
    else if (f < 999.5e3) snprintf(out, len, "%.3g kHz", f / 1e3);
    else                 snprintf(out, len, "%.3g MHz", f / 1e6);
}

/*************************************************************
 * Function:    fr_range
 * Input:       a (const double*), n (int), floor_, ceil_ (double) —
 *              never show past these, lo, hi (double*) — results
 * Output:      void — smallest and largest, with zero always included
 **************************************************************/
static void fr_range(const double *a, int n, double floor_, double ceil_,
                     double *lo, double *hi)
{
    int i;

    *lo = *hi = 0.0;
    for (i = 0; i < n; i++)
    {
        if (a[i] < *lo) *lo = a[i];
        if (a[i] > *hi) *hi = a[i];
    }
    if (*lo < floor_) *lo = floor_;
    if (*hi > ceil_)  *hi = ceil_;
}

/* ═══════════════════════════════════════════════════════════
   RESULTS IN
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    fr_free_traces
 * Input:       v (BodeView*)
 * Output:      void — frees the traces, leaving the pointers NULL
 **************************************************************/
static void fr_free_traces(BodeView *v)
{
    g_clear_pointer(&v->mg.t,  g_free);
    g_clear_pointer(&v->lf,    g_free);
    g_clear_pointer(&v->mag,   g_free);
    g_clear_pointer(&v->phase, g_free);
    g_clear_pointer(&v->re,    g_free);
    g_clear_pointer(&v->im,    g_free);
    g_clear_pointer(&v->cl,    g_free);
}

/*************************************************************
 * Function:    fr_fetch
 * Input:       v (BodeView*) — its old traces, if any, are replaced
 * Output:      int — 1, or 0 if parse didn't have a full set
 * Description: Reads every trace and result once.
 **************************************************************/
static int fr_fetch(BodeView *v)
{
    int nn[5] = { 0 }, k;

    fr_free_traces(v);
    v->lf    = graph_fetch_vector("bode_lf",    &v->mg.n);
    v->mag   = graph_fetch_vector("bode_mag",   &nn[0]);
    v->phase = graph_fetch_vector("bode_phase", &nn[1]);
    v->re    = graph_fetch_vector("bode_re",    &nn[2]);
    v->im    = graph_fetch_vector("bode_im",    &nn[3]);
    v->cl    = graph_fetch_vector("bode_cl",    &nn[4]);
    if (!v->lf || !v->mag || !v->phase || !v->re || !v->im || !v->cl || v->mg.n < 2)
        return 0;
    for (k = 0; k < 5; k++)
        if (nn[k] != v->mg.n) return 0;

    /* the shared code reads negative "time" as "no mouse here", so the
       axis starts at 0 however far below 1 Hz the loop does */
    v->mg.t = g_new(double, v->mg.n);
    for (k = 0; k < v->mg.n; k++) v->mg.t[k] = v->lf[k] - v->lf[0];
    v->mg.tStep = v->mg.t[v->mg.n - 1] / (v->mg.n - 1);

    v->stable = graph_fetch_scalar("bode_stable") > 0.5;
    v->gm     = graph_fetch_scalar("bode_gm");
    v->fpc    = graph_fetch_scalar("bode_fpc");
    v->pm     = graph_fetch_scalar("bode_pm");
    v->fc     = graph_fetch_scalar("bode_fc");
    v->dm     = graph_fetch_scalar("bode_dm");
    v->ms     = graph_fetch_scalar("bode_ms");
    v->bw     = graph_fetch_scalar("bode_bw");
    v->peak   = graph_fetch_scalar("bode_peak");
    return 1;
}

/* ═══════════════════════════════════════════════════════════
   LAYOUT
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    fr_layout
 * Input:       v (BodeView*), w, h (double) — drawing area size
 * Output:      void
 * Description: The shared layout places everything; this puts a
 *              grid line on every power of ten and sets what each
 *              panel's value axis spans.
 **************************************************************/
static void fr_layout(BodeView *v, double w, double h)
{
    double lo, hi;
    int    k;

    mg_layout(&v->mg, w, h);
    for (k = 0; k < MG_N_PANELS; k++) v->mg.pan[k].ax.step = 1.0;

    /* gain */
    fr_range(v->mag, v->mg.n, FR_MAG_LO, FR_MAG_HI, &lo, &hi);
    nice_range(lo - 3.0, hi + 6.0, &v->mg.pan[0].ay.lo, &v->mg.pan[0].ay.hi, &v->mg.pan[0].ay.step);

    /* phase: people read it in 45s and 90s, not in 50s, and the
       -180 line has to be in view even when the loop stays clear */
    fr_range(v->phase, v->mg.n, FR_PHASE_LO, 360.0, &lo, &hi);
    if (lo > -200.0) lo = -200.0;
    v->mg.pan[1].ay.step = (hi - lo > 300.0) ? 90.0 : 45.0;
    v->mg.pan[1].ay.lo   = floor(lo / v->mg.pan[1].ay.step) * v->mg.pan[1].ay.step;
    v->mg.pan[1].ay.hi   = ceil((hi + 5.0) / v->mg.pan[1].ay.step) * v->mg.pan[1].ay.step;

    /* closed loop */
    fr_range(v->cl, v->mg.n, -60.0, 40.0, &lo, &hi);
    v->mg.pan[2].ay.step = (hi - lo > 25.0) ? 10.0 : 5.0;
    v->mg.pan[2].ay.lo   = floor((lo - 1.0) / v->mg.pan[2].ay.step) * v->mg.pan[2].ay.step;
    v->mg.pan[2].ay.hi   = ceil((hi + 1.0) / v->mg.pan[2].ay.step) * v->mg.pan[2].ay.step;
}

/* ═══════════════════════════════════════════════════════════
   DRAWING — banner
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    fr_draw_banner
 * Input:       cr (cairo_t*), v (const BodeView*), w (double)
 * Output:      void
 * Description: Title, the verdict, the margins, what the mouse does.
 **************************************************************/
static void fr_draw_banner(cairo_t *cr, const BodeView *v, double w)
{
    char txt[320], a[64], b[64], c[64], f[32];

    /* ── title ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 14.0);
    cairo_set_source_rgb(cr, MX_GRAPH_TITLE_R, MX_GRAPH_TITLE_G, MX_GRAPH_TITLE_B);
    show_text_at(cr, w / 2.0, 22.0, "Frequency Response", 0.5);

    /* ── line 1: the verdict ── */
    cairo_set_font_size(cr, 12.0);
    if (!v->stable)
    {
        cairo_set_source_rgb(cr, MX_RED_R, MX_RED_G, MX_RED_B);
        snprintf(txt, sizeof(txt), "UNSTABLE — any nudge grows until something hits a limit");
    }
    else if (v->ms > 2.0)
    {
        cairo_set_source_rgb(cr, MX_PEACH_R, MX_PEACH_G, MX_PEACH_B);
        snprintf(txt, sizeof(txt), "Stable, but close to the edge — expect overshoot and ringing");
    }
    else
    {
        cairo_set_source_rgb(cr, MX_GREEN_R, MX_GREEN_G, MX_GREEN_B);
        snprintf(txt, sizeof(txt), "Stable, with room to spare");
    }
    show_text_at(cr, w / 2.0, 42.0, txt, 0.5);

    /* ── line 2: how much room ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11.0);
    cairo_set_source_rgb(cr, MX_GRAPH_TEXT_R, MX_GRAPH_TEXT_G, MX_GRAPH_TEXT_B);

    if (v->gm > FR_NO_LIMIT) snprintf(a, sizeof(a), "no limit");
    else                     snprintf(a, sizeof(a), "%.3g dB", v->gm);
    if (v->fc <= 0.0)        snprintf(b, sizeof(b), "no limit");
    else
    {
        fr_fmt_freq(f, sizeof(f), v->fc);
        snprintf(b, sizeof(b), "%.3g° at %s", v->pm, f);
    }
    if (v->dm < 0.0) snprintf(c, sizeof(c), "—");
    else             mg_fmt_time(c, sizeof(c), v->dm);
    if (v->stable && v->bw > 0.0) fr_fmt_freq(f, sizeof(f), v->bw);
    else                          snprintf(f, sizeof(f), "—");
    snprintf(txt, sizeof(txt),
             "Gain margin %s  •  phase margin %s  •  extra delay it can take %s  •  bandwidth %s",
             a, b, c, f);
    show_text_at(cr, w / 2.0, 60.0, txt, 0.5);

    /* ── line 3: what to do ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_source_rgb(cr, MX_YELLOW_R, MX_YELLOW_G, MX_YELLOW_B);
    show_text_at(cr, w / 2.0, 82.0,
                 "Slide the gain up and watch the loop close in on the red dot.  "
                 "Click or drag on a plot to pick a frequency.  Hover to read values.", 0.5);
}

/* ═══════════════════════════════════════════════════════════
   DRAWING — a wave in, a wave out
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    fr_draw_waves
 * Input:       cr (cairo_t*), v (const BodeView*)
 * Output:      void
 * Description: What the two numbers mean.  A wave goes into the loop
 *              at the chosen frequency and comes back bigger or
 *              smaller, and late.  If it ever comes back full size and
 *              exactly upside down, the loop feeds itself.
 **************************************************************/
static void fr_draw_waves(cairo_t *cr, const BodeView *v)
{
    double s    = v->mg.drawS * 0.86;
    double x0   = v->mg.motorX - v->mg.colW * 0.46, wide = v->mg.colW * 0.92;
    double cy   = v->mg.motorY, half = s * 0.40;
    double size = pow(10.0, mg_at(&v->mg, v->mag, v->mg.playT) / 20.0);
    double lag  = mg_at(&v->mg, v->phase, v->mg.playT) * M_PI / 180.0;
    double in   = (size > 1.0) ? 1.0 / size : 1.0;     /* whichever is bigger fills the box */
    double out  = (size > 1.0) ? 1.0 : size;
    double x, ang;
    char   txt[96];
    int    pass, k;

    /* ── the screen ── */
    cairo_set_source_rgb(cr, MX_GRAPH_PANEL_R, MX_GRAPH_PANEL_G, MX_GRAPH_PANEL_B);
    cairo_rectangle(cr, x0, cy - half - 8.0, wide, 2.0 * half + 16.0);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, MX_GRAPH_ZERO_R, MX_GRAPH_ZERO_G, MX_GRAPH_ZERO_B);
    cairo_set_line_width(cr, 1.0);
    cairo_move_to(cr, x0, cy);
    cairo_line_to(cr, x0 + wide, cy);
    cairo_stroke(cr);

    /* ── both waves ── */
    for (pass = 0; pass < 2; pass++)
    {
        cairo_new_path(cr);
        for (k = 0; k <= 200; k++)
        {
            x   = x0 + wide * k / 200.0;
            ang = MG_TWO_PI * FR_WAVES * k / 200.0;
            cairo_line_to(cr, x, cy - half * (pass == 0 ? in * sin(ang) : out * sin(ang + lag)));
        }
        if (pass == 0) cairo_set_source_rgb(cr, MX_TEXT_R,  MX_TEXT_G,  MX_TEXT_B);
        else           cairo_set_source_rgb(cr, MX_MAUVE_R, MX_MAUVE_G, MX_MAUVE_B);
        cairo_set_line_width(cr, pass == 0 ? 1.4 : 2.4);
        cairo_stroke(cr);
    }

    /* ── captions ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.0);
    cairo_set_source_rgb(cr, MX_TEXT_R, MX_TEXT_G, MX_TEXT_B);
    show_text_at(cr, x0 + 2.0, cy - half - 14.0, "wave in", 0.0);
    cairo_set_source_rgb(cr, MX_MAUVE_R, MX_MAUVE_G, MX_MAUVE_B);
    if (size >= 0.001 && size < 1000.0)
        snprintf(txt, sizeof(txt), "comes back x%.3g, %.0f° %s", size,
                 fabs(lag) * 180.0 / M_PI, lag <= 0.0 ? "late" : "early");
    else
        snprintf(txt, sizeof(txt), "comes back %.0f dB, %.0f° %s", 20.0 * log10(size),
                 fabs(lag) * 180.0 / M_PI, lag <= 0.0 ? "late" : "early");
    show_text_at(cr, x0 + wide - 2.0, cy - half - 14.0, txt, 1.0);
}

/* ═══════════════════════════════════════════════════════════
   DRAWING — the loop in the complex plane (Nyquist)
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    fr_draw_plane
 * Input:       cr (cairo_t*), v (const BodeView*)
 * Output:      void
 * Description: Each frequency is one point: how far from the centre is
 *              the gain, which way round is the phase.  The red dot is
 *              "full size and upside down".  Distance from it is
 *              safety, which is why it is the thing to watch.
 **************************************************************/
static void fr_draw_plane(cairo_t *cr, const BodeView *v)
{
    const double dash[] = { 4.0, 4.0 };
    double r  = v->mg.drawS * 0.44;
    double cx = v->mg.vecX, cy = v->mg.vecY;
    double sc = r / FR_PLANE_SPAN;
    double x, y, len;
    int    i, near, was = 0;

    /* ── the plane ── */
    cairo_set_source_rgb(cr, MX_GRAPH_PANEL_R, MX_GRAPH_PANEL_G, MX_GRAPH_PANEL_B);
    cairo_rectangle(cr, cx - r, cy - r, 2.0 * r, 2.0 * r);
    cairo_fill(cr);

    cairo_save(cr);
    cairo_rectangle(cr, cx - r, cy - r, 2.0 * r, 2.0 * r);
    cairo_clip(cr);

    cairo_set_source_rgb(cr, MX_GRAPH_GRID_R, MX_GRAPH_GRID_G, MX_GRAPH_GRID_B);
    cairo_set_line_width(cr, 1.0);
    cairo_move_to(cr, cx - r, cy);  cairo_line_to(cr, cx + r, cy);
    cairo_move_to(cr, cx, cy - r);  cairo_line_to(cr, cx, cy + r);
    cairo_stroke(cr);

    /* gain of exactly 1 */
    cairo_save(cr);
    cairo_set_dash(cr, dash, 2, 0);
    cairo_set_source_rgb(cr, MX_GRAPH_ZERO_R, MX_GRAPH_ZERO_G, MX_GRAPH_ZERO_B);
    cairo_arc(cr, cx, cy, sc, 0, MG_TWO_PI);
    cairo_stroke(cr);

    /* the closest the loop comes to the red dot */
    if (v->stable && v->ms > 0.0)
    {
        cairo_set_source_rgba(cr, MX_RED_R, MX_RED_G, MX_RED_B, 0.6);
        cairo_new_path(cr);
        cairo_arc(cr, cx - sc, cy, sc / v->ms, 0, MG_TWO_PI);
        cairo_stroke(cr);
    }
    cairo_restore(cr);

    /* ── the loop itself.  Points miles outside are left out rather than
          clipped: Cairo's numbers run out long before an integrator's ── */
    cairo_new_path(cr);
    for (i = 0; i < v->mg.n; i++)
    {
        near = hypot(v->re[i], v->im[i]) < 50.0;
        x = cx + sc * v->re[i];
        y = cy - sc * v->im[i];
        if (near && was) cairo_line_to(cr, x, y);
        else if (near)   cairo_move_to(cr, x, y);
        was = near;
    }
    cairo_set_source_rgb(cr, MX_SKY_R, MX_SKY_G, MX_SKY_B);
    cairo_set_line_width(cr, 2.0);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_stroke(cr);

    /* ── the point to stay away from ── */
    cairo_set_source_rgb(cr, MX_RED_R, MX_RED_G, MX_RED_B);
    cairo_new_path(cr);
    cairo_arc(cr, cx - sc, cy, 5.0, 0, MG_TWO_PI);
    cairo_fill(cr);

    /* ── where the chosen frequency is.  Off the edge?  Park it on the
          border, pointing the right way ── */
    x   = mg_at(&v->mg, v->re, v->mg.playT);
    y   = mg_at(&v->mg, v->im, v->mg.playT);
    len = fmax(fabs(x), fabs(y));
    if (len > FR_PLANE_SPAN * 0.97)
    {
        x *= FR_PLANE_SPAN * 0.97 / len;
        y *= FR_PLANE_SPAN * 0.97 / len;
    }
    cairo_set_source_rgb(cr, MX_YELLOW_R, MX_YELLOW_G, MX_YELLOW_B);
    cairo_new_path(cr);
    cairo_arc(cr, cx + sc * x, cy - sc * y, 4.5, 0, MG_TWO_PI);
    cairo_fill(cr);
    cairo_restore(cr);

    /* ── caption ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.0);
    cairo_set_source_rgb(cr, MX_SUBTEXT0_R, MX_SUBTEXT0_G, MX_SUBTEXT0_B);
    show_text_at(cr, cx, cy + r + 14.0, "The loop (Nyquist) — keep it clear of the red dot", 0.5);
}

/*************************************************************
 * Function:    fr_draw_readout
 * Input:       cr (cairo_t*), v (const BodeView*)
 * Output:      void — the numbers at the chosen frequency
 **************************************************************/
static void fr_draw_readout(cairo_t *cr, const BodeView *v)
{
    char   txt[160], f[32];
    double x = MG_PAD_SIDE + 8.0, y = v->mg.readY + 14.0, T = v->mg.playT;

    cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11.0);
    cairo_set_source_rgb(cr, MX_GRAPH_TEXT_R, MX_GRAPH_TEXT_G, MX_GRAPH_TEXT_B);

    fr_fmt_freq(f, sizeof(f), fr_freq(v, T));
    snprintf(txt, sizeof(txt), "At %s", f);
    show_text_at(cr, x, y, txt, 0.0);
    snprintf(txt, sizeof(txt), "Loop gain    %8.2f dB", mg_at(&v->mg, v->mag, T));
    show_text_at(cr, x, y + 16.0, txt, 0.0);
    snprintf(txt, sizeof(txt), "Loop phase   %8.1f °", mg_at(&v->mg, v->phase, T));
    show_text_at(cr, x, y + 32.0, txt, 0.0);
    if (v->stable) snprintf(txt, sizeof(txt), "Closed loop  %8.2f dB", mg_at(&v->mg, v->cl, T));
    else           snprintf(txt, sizeof(txt), "Closed loop         — (unstable)");
    show_text_at(cr, x, y + 48.0, txt, 0.0);
}

/* ═══════════════════════════════════════════════════════════
   DRAWING — the three panels
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    fr_freq_axis
 * Input:       cr (cairo_t*), v (const BodeView*), p (const MgPanel*)
 * Output:      void
 * Description: The shared panel labels its axis 0, 1, 2 (decades).
 *              This paints over that with the frequencies they stand
 *              for, and rules the uneven lines between the powers of
 *              ten that make log paper look like log paper.
 **************************************************************/
static void fr_freq_axis(cairo_t *cr, const BodeView *v, const MgPanel *p)
{
    char   txt[32];
    double t;
    int    dec, k, last = (int)(p->ax.hi + 0.5);

    cairo_set_source_rgb(cr, MX_GRAPH_BG_R, MX_GRAPH_BG_G, MX_GRAPH_BG_B);
    cairo_rectangle(cr, p->x - 20.0, p->y + p->h + 5.5, p->w + 40.0, 13.0);
    cairo_fill(cr);

    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.0);
    cairo_set_line_width(cr, 1.0);
    for (dec = 0; dec <= last; dec++)
    {
        fr_fmt_freq(txt, sizeof(txt), fr_freq(v, dec));
        cairo_set_source_rgb(cr, MX_GRAPH_TEXT_R, MX_GRAPH_TEXT_G, MX_GRAPH_TEXT_B);
        show_text_at(cr, mg_px(p, dec), p->y + p->h + 15.0, txt,
                     dec == last ? 0.7 : 0.5);      /* the last one leans in from the edge */
        if (dec == last) break;

        cairo_set_source_rgba(cr, MX_GRAPH_GRID_R, MX_GRAPH_GRID_G, MX_GRAPH_GRID_B, 0.45);
        for (k = 2; k <= 9; k++)
        {
            t = dec + log10(k);
            cairo_move_to(cr, mg_px(p, t), p->y);
            cairo_line_to(cr, mg_px(p, t), p->y + p->h);
        }
        cairo_stroke(cr);
    }
}

/*************************************************************
 * Function:    fr_margin_bar
 * Input:       cr (cairo_t*), p (const MgPanel*), t (double) — where
 *              y0, y1 (double) — from the edge to the curve
 *              good (int) — 1 green, 0 red, side (int) — 1 puts the
 *              label on the right, -1 on the left, txt (const char*)
 * Output:      void — a bar showing a margin as a distance
 **************************************************************/
static void fr_margin_bar(cairo_t *cr, const MgPanel *p, double t,
                          double y0, double y1, int good, int side,
                          const char *txt)
{
    cairo_text_extents_t ext;
    double x = mg_px(p, t), a = mg_py(p, y0), b = mg_py(p, y1), tx;

    cairo_save(cr);
    if (good) cairo_set_source_rgb(cr, MX_GREEN_R, MX_GREEN_G, MX_GREEN_B);
    else      cairo_set_source_rgb(cr, MX_RED_R,   MX_RED_G,   MX_RED_B);
    cairo_rectangle(cr, p->x, p->y, p->w, p->h);
    cairo_clip(cr);
    cairo_set_line_width(cr, 3.0);
    cairo_move_to(cr, x, a);
    cairo_line_to(cr, x, b);
    cairo_stroke(cr);
    cairo_restore(cr);

    /* the label goes on the side asked for, if it fits there */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.0);
    cairo_text_extents(cr, txt, &ext);
    if (side > 0 && x + 8.0 + ext.width > p->x + p->w) side = -1;
    if (side < 0 && x - 8.0 - ext.width < p->x)        side = 1;
    tx = (side > 0) ? x + 8.0 : x - 8.0 - ext.width;
    /* a healthy margin is labelled halfway along the bar; one that has
       gone wrong is labelled across the edge from it, where no curve is */
    if (good) a = (a + b) / 2.0 + 4.0;
    else      a = a + (b < a ? 14.0 : -8.0);
    if (a < p->y + 26.0)        a = p->y + 26.0;
    if (a > p->y + p->h - 4.0)  a = p->y + p->h - 4.0;

    /* a dark patch behind the words, for when a curve wanders through */
    cairo_set_source_rgba(cr, MX_GRAPH_PANEL_R, MX_GRAPH_PANEL_G, MX_GRAPH_PANEL_B, 0.8);
    cairo_rectangle(cr, tx - 3.0, a - 10.0, ext.width + 6.0, 13.0);
    cairo_fill(cr);
    if (good) cairo_set_source_rgb(cr, MX_GREEN_R, MX_GREEN_G, MX_GREEN_B);
    else      cairo_set_source_rgb(cr, MX_RED_R,   MX_RED_G,   MX_RED_B);
    show_text_at(cr, tx, a, txt, 0.0);
}

/*************************************************************
 * Function:    fr_draw_panels
 * Input:       cr (cairo_t*), v (const BodeView*)
 * Output:      void
 * Description: Gain, phase and the closed loop against frequency,
 *              with each margin drawn as the distance it is.
 **************************************************************/
static void fr_draw_panels(cairo_t *cr, const BodeView *v)
{
    static const char *magLeg[] = { "loop gain", "edge" };
    static const char *phLeg[]  = { "loop phase", "edge" };
    static const char *clLeg[]  = { "asked for vs. got" };
    const double magCol[2][3] = { { MX_SKY_R,    MX_SKY_G,    MX_SKY_B    },
                                  { MX_GRAPH_DOT_R, MX_GRAPH_DOT_G, MX_GRAPH_DOT_B } };
    const double phCol[2][3]  = { { MX_MAUVE_R,  MX_MAUVE_G,  MX_MAUVE_B  },
                                  { MX_GRAPH_DOT_R, MX_GRAPH_DOT_G, MX_GRAPH_DOT_B } };
    const double clCol[1][3]  = { { MX_TEAL_R,   MX_TEAL_G,   MX_TEAL_B   } };
    const MgPanel *p;
    double t, ph;
    char   tag[96], f[32];

    /* ── gain; the edge is 0 dB, "comes back the same size" ── */
    p = &v->mg.pan[0];
    graph_xy_panel(cr, p->x, p->y, p->w, p->h, "", "", "Gain  (dB)",
                   v->mg.t, v->mag, v->mg.n, NULL, NULL, 0, 0.0, p->ax, p->ay);
    fr_freq_axis(cr, v, p);
    mg_trace(cr, &v->mg, p, v->mag, magCol[0][0], magCol[0][1], magCol[0][2], 2.0, 0);
    mg_panel_title(cr, p, "Gain", magLeg, magCol, 2);
    t = fr_place(v, v->fpc);
    if (t >= 0.0 && v->gm < FR_NO_LIMIT)
    {
        snprintf(tag, sizeof(tag), v->gm >= 0.0 ? "gain margin %.3g dB" : "%.3g dB over the edge",
                 fabs(v->gm));
        fr_margin_bar(cr, p, t, 0.0, -v->gm, v->stable, 1, tag);
    }

    /* ── phase; the edge is -180, "comes back upside down" ── */
    p = &v->mg.pan[1];
    graph_xy_panel(cr, p->x, p->y, p->w, p->h, "", "", "Phase  (°)",
                   v->mg.t, v->phase, v->mg.n, NULL, NULL, 0, -180.0, p->ax, p->ay);
    fr_freq_axis(cr, v, p);
    mg_trace(cr, &v->mg, p, v->phase, phCol[0][0], phCol[0][1], phCol[0][2], 2.0, 0);
    mg_panel_title(cr, p, "Phase", phLeg, phCol, 2);
    t = fr_place(v, v->fc);
    if (t >= 0.0)
    {
        ph = mg_at(&v->mg, v->phase, t);
        snprintf(tag, sizeof(tag), v->pm >= 0.0 ? "phase margin %.3g°" : "%.3g° past the edge",
                 fabs(v->pm));
        fr_margin_bar(cr, p, t, ph - v->pm, ph, v->stable, v->stable ? -1 : 1, tag);
    }

    /* ── closed loop: 0 dB means it does exactly what it's told ── */
    p = &v->mg.pan[2];
    graph_xy_panel(cr, p->x, p->y, p->w, p->h, "", "Frequency", "Closed loop  (dB)",
                   v->mg.t, v->cl, v->mg.n, NULL, NULL, 0, NAN, p->ax, p->ay);
    fr_freq_axis(cr, v, p);
    mg_trace(cr, &v->mg, p, v->cl, clCol[0][0], clCol[0][1], clCol[0][2], 2.0, !v->stable);
    mg_panel_title(cr, p, v->stable ? "Closed loop: how well it follows"
                                    : "Closed loop: means nothing while unstable", clLeg, clCol, 1);

    /* ── cursors and the values under the mouse ── */
    mg_draw_cursors(cr, &v->mg);
    if (v->mg.hoverT >= 0.0)
    {
        fr_fmt_freq(f, sizeof(f), fr_freq(v, v->mg.hoverT));
        snprintf(tag, sizeof(tag), "%s:  %.2f dB", f, mg_at(&v->mg, v->mag, v->mg.hoverT));
        mg_hover_tag(cr, &v->mg.pan[0], v->mg.hoverT, tag);
        snprintf(tag, sizeof(tag), "%.1f°", mg_at(&v->mg, v->phase, v->mg.hoverT));
        mg_hover_tag(cr, &v->mg.pan[1], v->mg.hoverT, tag);
        snprintf(tag, sizeof(tag), "%.2f dB", mg_at(&v->mg, v->cl, v->mg.hoverT));
        mg_hover_tag(cr, &v->mg.pan[2], v->mg.hoverT, tag);
    }
}

/*************************************************************
 * Function:    fr_on_draw
 * Description: GtkDrawingArea draw function: the whole picture.
 **************************************************************/
static void fr_on_draw(GtkDrawingArea *da, cairo_t *cr, int w, int h, gpointer data)
{
    BodeView *v = (BodeView *)data;

    (void)da;
    cairo_set_source_rgb(cr, MX_GRAPH_BG_R, MX_GRAPH_BG_G, MX_GRAPH_BG_B);
    cairo_paint(cr);

    fr_layout(v, w, h);
    fr_draw_banner(cr, v, w);
    if (v->mg.pan[0].w < 160 || v->mg.pan[0].h < 50 || v->mg.drawS < 120)
        return;                              /* window dragged too small to be useful */

    fr_draw_waves(cr, v);
    fr_draw_plane(cr, v);
    fr_draw_readout(cr, v);
    fr_draw_panels(cr, v);
}

/* ═══════════════════════════════════════════════════════════
   EVENT HANDLERS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    fr_refresh
 * Input:       data (gpointer) — BodeView*
 * Output:      gboolean — G_SOURCE_REMOVE when done, or
 *              G_SOURCE_CONTINUE to try again shortly
 * Description: Runs the loop again in parse at the slider's gain and
 *              fetches the answer.  The frequency range is pinned to
 *              the one on screen, so the axis holds still.  Waits its
 *              turn if the main window has parse busy.
 **************************************************************/
static gboolean fr_refresh(gpointer data)
{
    BodeView *v  = (BodeView *)data;
    AppState *st = app_state_get();
    char      cmd[1200];
    double    lo = fr_freq(v, 0.0), hi = fr_freq(v, v->mg.t[v->mg.n - 1]);

    if (input_form_busy()) return G_SOURCE_CONTINUE;

    v->idleId = 0;
    snprintf(cmd, sizeof(cmd), "%s boost=%g fmin=%g fmax=%g\n", v->cmd, v->boost, lo, hi);
    if (!pipe_transact(cmd, st->response_buf, RESPONSE_BUFSIZE) || !fr_fetch(v))
    {
        app_status_set("Frequency response: parse didn't answer, so the plot is closed");
        gtk_window_destroy(GTK_WINDOW(v->mg.window));
        return G_SOURCE_REMOVE;
    }
    gtk_widget_queue_draw(v->mg.da);
    return G_SOURCE_REMOVE;
}

/*************************************************************
 * Function:    fr_on_gain
 * Description: Slider moved: show the number now, and have parse
 *              catch up.  However fast the slider moves, only one
 *              refresh is ever waiting.
 **************************************************************/
static void fr_on_gain(GtkRange *range, gpointer data)
{
    BodeView *v = (BodeView *)data;
    char      txt[48];

    v->boost = gtk_range_get_value(range);
    if (fabs(v->boost) < 0.05) v->boost = 0.0;       /* no "-0.0 dB", thank you */
    snprintf(txt, sizeof(txt), "Gain %+.1f dB (x%.3g)", v->boost, pow(10.0, v->boost / 20.0));
    gtk_label_set_text(GTK_LABEL(v->boostLbl), txt);
    if (v->idleId == 0) v->idleId = g_timeout_add(15, fr_refresh, v);
}

/*************************************************************
 * Function:    fr_on_gain_reset
 * Description: Button: back to the gain as entered.
 **************************************************************/
static void fr_on_gain_reset(GtkButton *btn, gpointer data)
{
    (void)btn;
    gtk_range_set_value(GTK_RANGE(((BodeView *)data)->slider), 0.0);
}

/*************************************************************
 * Function:    fr_on_destroy
 * Description: Window closed: stop everything, free everything.
 **************************************************************/
static void fr_on_destroy(GtkWidget *w, gpointer data)
{
    BodeView *v = (BodeView *)data;

    (void)w;
    if (v->idleId) g_source_remove(v->idleId);
    mg_stop(&v->mg);
    fr_free_traces(v);
    g_free(v);
}

/* ═══════════════════════════════════════════════════════════
   PUBLIC — graph_window_open_bode
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    graph_window_open_bode
 * Input:       void — reads the $bode_* results from parse
 * Output:      void
 * Description: Fetches the results and builds the window: the shared
 *              frame, plus this window's gain slider.
 **************************************************************/
void graph_window_open_bode(void)
{
    BodeView  *v = g_new0(BodeView, 1);
    GtkWidget *toolbar, *btn;

    if (!fr_fetch(v))
    {
        app_status_set("No frequency response to show — check the settings and run it again");
        fr_free_traces(v);
        g_free(v);
        return;
    }

    /* the slider re-runs this very command, whatever the form says later */
    g_strlcpy(v->cmd, input_form_last_command(), sizeof(v->cmd));
    g_strchomp(v->cmd);

    toolbar = mg_window_begin(&v->mg, "Frequency Response", 1200, 840);

    v->boostLbl = gtk_label_new("Gain +0.0 dB (x1)");
    gtk_label_set_width_chars(GTK_LABEL(v->boostLbl), 22);
    gtk_widget_add_css_class(v->boostLbl, "graph-title-lbl");
    gtk_box_append(GTK_BOX(toolbar), v->boostLbl);

    v->slider = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, -FR_BOOST_DB, FR_BOOST_DB, 0.5);
    gtk_scale_set_draw_value(GTK_SCALE(v->slider), FALSE);
    gtk_scale_add_mark(GTK_SCALE(v->slider), 0.0, GTK_POS_BOTTOM, NULL);
    gtk_range_set_value(GTK_RANGE(v->slider), 0.0);
    gtk_widget_set_size_request(v->slider, 240, -1);
    gtk_widget_set_tooltip_text(v->slider, "Turn the controller's gains up or down together");
    g_signal_connect(v->slider, "value-changed", G_CALLBACK(fr_on_gain), v);
    gtk_box_append(GTK_BOX(toolbar), v->slider);

    btn = mg_toolbar_button(toolbar, gtk_button_new_with_label("Gain: reset"),
                            "mathrix-run-btn", "Back to the gain you entered");
    g_signal_connect(btn, "clicked", G_CALLBACK(fr_on_gain_reset), v);

    mg_window_finish(&v->mg, fr_on_draw, v, G_CALLBACK(fr_on_destroy),
                     "Graph: Frequency Response — slide the gain, or drag on a plot to pick a frequency");
}
