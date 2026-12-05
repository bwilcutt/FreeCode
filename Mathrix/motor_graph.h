/* =============================================================================
 * File:         motor_graph.h
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-04
 * Description:  Shared machinery for the motor windows in Mathrix (bldc_graph.c,
 *               stepper_graph.c).  Both windows look and behave alike:
 *
 *                 left column   a drawing of the motor, a vector diagram,
 *                               and a readout of the numbers at one moment
 *                 right column  three time plots sharing one time axis
 *                 toolbar       Play / Pause, playback speed, Restart, Close,
 *                               plus whatever toggles the window adds
 *                 mouse         click or drag on a time plot to jump to that
 *                               moment; hover to read values
 *
 *               So that lives here once.  A window embeds an MgView as the
 *               FIRST member of its own struct, fills in the time base, and
 *               draws its own motor; everything else comes from here.
 * ============================================================================= */

#ifndef MOTOR_GRAPH_H
#define MOTOR_GRAPH_H

#include <gtk/gtk.h>
#include <cairo.h>
#include "graph.h"

/* ═══════════════════════════════════════════════════════════
   LAYOUT
   ═══════════════════════════════════════════════════════════ */

#define MG_PAD_TOP        104.0   /* title, two banner lines, hint line        */
#define MG_PAD_SIDE        16.0   /* outer margin left and right               */
#define MG_PAD_LEFT        72.0   /* y tick labels + rotated axis label        */
#define MG_TITLE_ROOM      20.0   /* panel heading above each time panel       */
#define MG_GAP             50.0   /* x tick labels between stacked panels      */
#define MG_AXIS_ROOM       46.0   /* x ticks + axis label under the last panel */
#define MG_PAD_BOTTOM      12.0
#define MG_READOUT_H      104.0   /* value lines under the vector diagram      */
#define MG_N_PANELS         3     /* three time plots on the right             */
#define MG_TWO_PI          (2.0 * M_PI)

/*************************************************************
 * Struct:      MgPanel
 * Description: One time panel: where it sits and what it spans.
 *************************************************************/
typedef struct
{
    double    x, y, w, h;
    GraphAxis ax, ay;
} MgPanel;

/*************************************************************
 * Struct:      MgView
 * Description: The part of a motor window that every motor window
 *              has.  Must be the first member of the window's own
 *              struct, so a pointer to one is a pointer to the other.
 *
 *   t, n, tStep  — the run's time samples (evenly spaced), owned by
 *                  the window; mg_* only reads them
 *   playT        — the moment the drawings show, s
 *   hoverT       — time under the mouse, -1 = none
 *   pan[]        — the three time panels; the window sets their ay
 *   motorX/Y, vecX/Y, drawS, readY, colW — left column geometry
 *************************************************************/
typedef struct
{
    /* ── time base ── */
    double    *t;
    int        n;
    double     tStep;

    /* ── playback and mouse ── */
    double     playT;
    double     hoverT;
    gboolean   playing;
    gboolean   dragging;
    int        rate;
    double     dragX0;
    gint64     lastFrame;
    guint      tickId;

    /* ── layout from the most recent draw ── */
    MgPanel    pan[MG_N_PANELS];
    double     motorX, motorY, vecX, vecY, drawS, readY, colW;

    /* ── widgets ── */
    GtkWidget *window;
    GtkWidget *vbox;
    GtkWidget *toolbar;
    GtkWidget *da;
    GtkWidget *playBtn;
    GtkWidget *rateBtn;
} MgView;

/* ═══════════════════════════════════════════════════════════
   NUMBERS AND PIXELS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    mg_at
 * Input:       mv (const MgView*), arr (const double*) — a trace n long,
 *              time (double) — seconds into the run
 * Output:      double — the trace at that moment, interpolated
 *************************************************************/
double mg_at(const MgView *mv, const double *arr, double time);

/*************************************************************
 * Function:    mg_px / mg_py
 * Input:       p (const MgPanel*), data value
 * Output:      double — pixel position inside that panel
 *************************************************************/
double mg_px(const MgPanel *p, double xv);
double mg_py(const MgPanel *p, double yv);

/*************************************************************
 * Function:    mg_fmt_time
 * Input:       out (char*), len (size_t), s (double) — seconds
 * Output:      void — "16.8 ms" or "1.25 s"
 *************************************************************/
void mg_fmt_time(char *out, size_t len, double s);

/*************************************************************
 * Function:    mg_range3
 * Input:       a, b, c (const double*) — up to three traces (b, c may
 *              be NULL), n (int), lo, hi (double*) — results
 * Output:      void — smallest and largest over all, padded 8%,
 *              always including zero
 *************************************************************/
void mg_range3(const double *a, const double *b, const double *c,
               int n, double *lo, double *hi);

/*************************************************************
 * Function:    mg_layout
 * Input:       mv (MgView*), w, h (double) — drawing area size
 * Output:      void
 * Description: Places the left column and the three panels, and
 *              sets each panel's time axis.  The window sets the
 *              panels' value axes (ay) itself afterwards.
 *************************************************************/
void mg_layout(MgView *mv, double w, double h);

/* ═══════════════════════════════════════════════════════════
   DRAWING
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    mg_trace
 * Input:       cr (cairo_t*), mv (const MgView*), p (const MgPanel*),
 *              arr (const double*) — trace, r, g, b (double) — colour,
 *              lineW (double), dashed (int)
 * Output:      void — the whole trace against time, clipped to p
 *************************************************************/
void mg_trace(cairo_t *cr, const MgView *mv, const MgPanel *p,
              const double *arr, double r, double g, double b,
              double lineW, int dashed);

/*************************************************************
 * Function:    mg_arrow
 * Input:       cr (cairo_t*), x0, y0, x1, y1 (double) — tail and tip,
 *              lineW (double)
 * Output:      void — a line with a filled head, in the current colour
 *************************************************************/
void mg_arrow(cairo_t *cr, double x0, double y0, double x1, double y1,
              double lineW);

/*************************************************************
 * Function:    mg_panel_title
 * Input:       cr (cairo_t*), p (const MgPanel*), title (const char*),
 *              legend (const char**), colours (const double[][3]),
 *              nLeg (int)
 * Output:      void — heading on the left, colour key on the right
 *************************************************************/
void mg_panel_title(cairo_t *cr, const MgPanel *p, const char *title,
                    const char **legend, const double (*colours)[3], int nLeg);

/*************************************************************
 * Function:    mg_draw_cursors
 * Input:       cr (cairo_t*), mv (const MgView*)
 * Output:      void — the play line through all panels, and the
 *              hover line when the mouse is over a panel
 *************************************************************/
void mg_draw_cursors(cairo_t *cr, const MgView *mv);

/*************************************************************
 * Function:    mg_hover_tag
 * Input:       cr (cairo_t*), p (const MgPanel*), time (double),
 *              text (const char*)
 * Output:      void — a small value label beside the hover line
 *************************************************************/
void mg_hover_tag(cairo_t *cr, const MgPanel *p, double time, const char *text);

/* ═══════════════════════════════════════════════════════════
   THE WINDOW
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    mg_toolbar_button
 * Input:       box (GtkWidget*), btn (GtkWidget*), css (const char*),
 *              tip (const char*)
 * Output:      GtkWidget* — btn, appended to box
 *************************************************************/
GtkWidget *mg_toolbar_button(GtkWidget *box, GtkWidget *btn,
                             const char *css, const char *tip);

/*************************************************************
 * Function:    mg_window_begin
 * Input:       mv (MgView*) — the shared part of the new window
 *              title (const char*) — window and toolbar title
 *              w, h (int) — default window size
 * Output:      GtkWidget* — the toolbar; add the window's own
 *              toggles to it, then call mg_window_finish()
 * Description: Also starts playback at the beginning of the run.
 *************************************************************/
GtkWidget *mg_window_begin(MgView *mv, const char *title, int w, int h);

/*************************************************************
 * Function:    mg_window_finish
 * Input:       mv (MgView*) — as given to mg_window_begin
 *              draw (GtkDrawingAreaDrawFunc) — the window's draw
 *              view (gpointer) — the window's own struct, handed to
 *                draw and to on_destroy
 *              on_destroy (GCallback) — frees the window's struct;
 *                it must call mg_stop() first
 *              status (const char*) — status bar line once open
 * Output:      void
 * Description: Adds Play / Pause, playback speed, Restart and
 *              Close, the drawing area with its mouse handling,
 *              then shows the window and starts playback.
 *************************************************************/
void mg_window_finish(MgView *mv, GtkDrawingAreaDrawFunc draw, gpointer view,
                      GCallback on_destroy, const char *status);

/*************************************************************
 * Function:    mg_stop
 * Input:       mv (MgView*)
 * Output:      void — stops the animation; call before freeing
 *************************************************************/
void mg_stop(MgView *mv);

#endif /* MOTOR_GRAPH_H */
