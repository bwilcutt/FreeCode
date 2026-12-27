/* =============================================================================
 * File:         motor_graph.c
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-04
 * Description:  Shared machinery for the motor windows — see motor_graph.h.
 *               Lifted out of bldc_graph.c the day the stepper window turned
 *               up wanting the same playback, the same panels and the same
 *               mouse handling.  Two copies of 400 lines is how bugs breed.
 * ============================================================================= */

#include "motor_graph.h"
#include "app_state.h"
#include "colors.h"

#include <math.h>
#include <string.h>
#include <stdio.h>

/* how many wall-clock seconds one pass through the run takes */
static const double mg_play_secs[]   = { 40.0, 12.0, 4.0 };
static const char  *mg_play_labels[] = { "Playback: slow", "Playback: normal",
                                         "Playback: fast" };
#define MG_N_RATES  3

/* ═══════════════════════════════════════════════════════════
   NUMBERS AND PIXELS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    mg_at
 * Input:       mv (const MgView*), arr (const double*) — a trace,
 *              time (double) — seconds into the run
 * Output:      double — the trace at that moment, interpolated
 * Description: Samples are evenly spaced, so finding the right two
 *              is arithmetic rather than a search.
 **************************************************************/
double mg_at(const MgView *mv, const double *arr, double time)
{
    double f = (time - mv->t[0]) / mv->tStep;
    int    i;

    if (f <= 0.0)          return arr[0];
    if (f >= mv->n - 1)    return arr[mv->n - 1];
    i = (int)f;
    f -= i;
    return arr[i] * (1.0 - f) + arr[i + 1] * f;
}

/*************************************************************
 * Function:    mg_px / mg_py
 * Input:       p (const MgPanel*) — panel, data value
 * Output:      double — pixel position inside that panel
 **************************************************************/
double mg_px(const MgPanel *p, double xv)
{
    return p->x + (xv - p->ax.lo) / (p->ax.hi - p->ax.lo) * p->w;
}

double mg_py(const MgPanel *p, double yv)
{
    return p->y + p->h - (yv - p->ay.lo) / (p->ay.hi - p->ay.lo) * p->h;
}

/*************************************************************
 * Function:    mg_time_at_x
 * Input:       mv (const MgView*), x (double) — mouse pixel
 * Output:      double — run time under that pixel, clamped to the run
 **************************************************************/
static double mg_time_at_x(const MgView *mv, double x)
{
    const MgPanel *p = &mv->pan[0];
    double time = p->ax.lo + (x - p->x) / p->w * (p->ax.hi - p->ax.lo);

    if (time < mv->t[0])         time = mv->t[0];
    if (time > mv->t[mv->n - 1]) time = mv->t[mv->n - 1];
    return time;
}

/*************************************************************
 * Function:    mg_in_panels
 * Input:       mv (const MgView*), x, y (double) — mouse
 * Output:      int — 1 if the mouse is over any time panel
 **************************************************************/
static int mg_in_panels(const MgView *mv, double x, double y)
{
    int k;

    for (k = 0; k < MG_N_PANELS; k++)
        if (x >= mv->pan[k].x && x <= mv->pan[k].x + mv->pan[k].w &&
            y >= mv->pan[k].y && y <= mv->pan[k].y + mv->pan[k].h)
            return 1;
    return 0;
}

/*************************************************************
 * Function:    mg_fmt_time
 * Input:       out (char*), len (size_t), s (double) — seconds
 * Output:      void — "16.8 ms" or "1.25 s"; motors live in ms
 **************************************************************/
void mg_fmt_time(char *out, size_t len, double s)
{
    if (fabs(s) < 1.0) snprintf(out, len, "%.3g ms", s * 1000.0);
    else               snprintf(out, len, "%.3g s",  s);
}

/*************************************************************
 * Function:    mg_range3
 * Input:       a, b, c (const double*) — up to three traces (b, c may
 *              be NULL), n (int), lo, hi (double*) — results
 * Output:      void — smallest and largest over all, padded 8%, and
 *              always including zero so the eye has a floor
 **************************************************************/
void mg_range3(const double *a, const double *b, const double *c,
               int n, double *lo, double *hi)
{
    double l = 0.0, h = 0.0, pad;
    int    i;

    for (i = 0; i < n; i++)
    {
        if (a[i] < l) l = a[i];
        if (a[i] > h) h = a[i];
        if (b && b[i] < l) l = b[i];
        if (b && b[i] > h) h = b[i];
        if (c && c[i] < l) l = c[i];
        if (c && c[i] > h) h = c[i];
    }
    if (h - l < 1e-12) { h += 1.0; l -= 1.0; }   /* a flat line still gets a panel */
    pad = 0.08 * (h - l);
    *lo = l - pad;
    *hi = h + pad;
}

/*************************************************************
 * Function:    mg_layout
 * Input:       mv (MgView*), w, h (double) — drawing area size
 * Output:      void
 * Description: Left column: motor drawing, vector diagram, readout.
 *              Right: three time panels stacked, sharing one time
 *              axis so the cursor lines up through all of them.
 **************************************************************/
void mg_layout(MgView *mv, double w, double h)
{
    double availH, top, ph;
    int    k;

    /* ── left column ── */
    mv->colW = 0.34 * w;
    if (mv->colW < 260.0) mv->colW = 260.0;
    if (mv->colW > 420.0) mv->colW = 420.0;
    availH    = h - MG_PAD_TOP - MG_PAD_BOTTOM;
    mv->drawS = (availH - MG_READOUT_H) / 2.0;
    if (mv->drawS > mv->colW) mv->drawS = mv->colW;
    mv->motorX = MG_PAD_SIDE + mv->colW / 2.0;
    mv->motorY = MG_PAD_TOP + mv->drawS / 2.0;
    mv->vecX   = mv->motorX;
    mv->vecY   = MG_PAD_TOP + mv->drawS * 1.5;
    mv->readY  = MG_PAD_TOP + mv->drawS * 2.0 + 16.0;

    /* ── right: three panels, same width, shared time axis ── */
    top = MG_PAD_TOP + MG_TITLE_ROOM;
    ph  = (h - top - MG_AXIS_ROOM - MG_PAD_BOTTOM - 2.0 * MG_GAP) / MG_N_PANELS;
    for (k = 0; k < MG_N_PANELS; k++)
    {
        mv->pan[k].x = MG_PAD_SIDE + mv->colW + MG_PAD_LEFT;
        mv->pan[k].w = w - mv->pan[k].x - MG_PAD_SIDE;
        mv->pan[k].y = top + k * (ph + MG_GAP);
        mv->pan[k].h = ph;

        /* time: exact ends of the run, nice ticks between */
        nice_range(mv->t[0], mv->t[mv->n - 1],
                   &mv->pan[k].ax.lo, &mv->pan[k].ax.hi, &mv->pan[k].ax.step);
        mv->pan[k].ax.lo = mv->t[0];
        mv->pan[k].ax.hi = mv->t[mv->n - 1];
    }
}

/* ═══════════════════════════════════════════════════════════
   DRAWING
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    mg_trace
 * Input:       cr (cairo_t*), mv (const MgView*), p (const MgPanel*),
 *              arr (const double*) — trace, r, g, b (double) — colour,
 *              lineW (double), dashed (int)
 * Output:      void
 * Description: Draws a whole trace against time inside panel p.
 *              Every sample is drawn — phase currents wiggle far
 *              faster than one point per pixel, and thinning them
 *              makes Cairo draw beat patterns that aren't there.
 **************************************************************/
void mg_trace(cairo_t *cr, const MgView *mv, const MgPanel *p,
              const double *arr, double r, double g, double b,
              double lineW, int dashed)
{
    const double dash[] = { 6.0, 4.0 };
    int i;

    cairo_save(cr);
    cairo_rectangle(cr, p->x, p->y, p->w, p->h);
    cairo_clip(cr);
    cairo_new_path(cr);
    cairo_move_to(cr, mg_px(p, mv->t[0]), mg_py(p, arr[0]));
    for (i = 1; i < mv->n; i++)
        cairo_line_to(cr, mg_px(p, mv->t[i]), mg_py(p, arr[i]));
    if (dashed) cairo_set_dash(cr, dash, 2, 0);
    cairo_set_source_rgb(cr, r, g, b);
    cairo_set_line_width(cr, lineW);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_stroke(cr);
    cairo_restore(cr);
}

/*************************************************************
 * Function:    mg_arrow
 * Input:       cr (cairo_t*), x0, y0, x1, y1 (double) — tail and tip,
 *              lineW (double)
 * Output:      void — a line with a filled head, in the current colour
 **************************************************************/
void mg_arrow(cairo_t *cr, double x0, double y0, double x1, double y1,
              double lineW)
{
    double ang = atan2(y1 - y0, x1 - x0);
    double len = hypot(x1 - x0, y1 - y0);
    double hl  = (len < 30.0) ? len * 0.35 : 10.0;   /* short arrows get short heads */

    if (len < 1.0) return;                           /* nothing worth pointing at */
    cairo_set_line_width(cr, lineW);
    cairo_move_to(cr, x0, y0);
    cairo_line_to(cr, x1 - hl * 0.6 * cos(ang), y1 - hl * 0.6 * sin(ang));
    cairo_stroke(cr);

    cairo_move_to(cr, x1, y1);
    cairo_line_to(cr, x1 - hl * cos(ang - 0.4), y1 - hl * sin(ang - 0.4));
    cairo_line_to(cr, x1 - hl * cos(ang + 0.4), y1 - hl * sin(ang + 0.4));
    cairo_close_path(cr);
    cairo_fill(cr);
}

/*************************************************************
 * Function:    mg_panel_title
 * Input:       cr (cairo_t*), p (const MgPanel*), title (const char*),
 *              legend (const char**), colours (const double[][3]),
 *              nLeg (int)
 * Output:      void — heading on the left, colour key on the right
 **************************************************************/
void mg_panel_title(cairo_t *cr, const MgPanel *p, const char *title,
                    const char **legend, const double (*colours)[3], int nLeg)
{
    cairo_text_extents_t ext;
    double x = p->x + p->w;
    int    k;

    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.0);
    cairo_set_source_rgb(cr, MX_GRAPH_TITLE_R, MX_GRAPH_TITLE_G, MX_GRAPH_TITLE_B);
    show_text_at(cr, p->x, p->y - 6.0, title, 0.0);

    /* legend, laid right to left so it hugs the panel's right edge */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    for (k = nLeg - 1; k >= 0; k--)
    {
        cairo_text_extents(cr, legend[k], &ext);
        x -= ext.x_advance;
        cairo_set_source_rgb(cr, colours[k][0], colours[k][1], colours[k][2]);
        show_text_at(cr, x, p->y - 6.0, legend[k], 0.0);
        x -= 14.0;
    }
}

/*************************************************************
 * Function:    mg_cursor
 * Input:       cr (cairo_t*), p (const MgPanel*), time (double),
 *              strong (int) — 1 = the play cursor, 0 = hover line
 * Output:      void — a vertical line at that moment
 **************************************************************/
static void mg_cursor(cairo_t *cr, const MgPanel *p, double time, int strong)
{
    double x = mg_px(p, time);

    cairo_set_source_rgba(cr, MX_YELLOW_R, MX_YELLOW_G, MX_YELLOW_B, strong ? 0.9 : 0.35);
    cairo_set_line_width(cr, strong ? 1.6 : 1.0);
    cairo_move_to(cr, x, p->y);
    cairo_line_to(cr, x, p->y + p->h);
    cairo_stroke(cr);
}

/*************************************************************
 * Function:    mg_draw_cursors
 * Input:       cr (cairo_t*), mv (const MgView*)
 * Output:      void — the play line through all panels, then the
 *              hover line when the mouse is over one
 **************************************************************/
void mg_draw_cursors(cairo_t *cr, const MgView *mv)
{
    int k;

    for (k = 0; k < MG_N_PANELS; k++)
        mg_cursor(cr, &mv->pan[k], mv->playT, 1);

    if (mv->hoverT >= 0.0)
        for (k = 0; k < MG_N_PANELS; k++)
            mg_cursor(cr, &mv->pan[k], mv->hoverT, 0);
}

/*************************************************************
 * Function:    mg_hover_tag
 * Input:       cr (cairo_t*), p (const MgPanel*), time (double),
 *              text (const char*)
 * Output:      void — a small value label beside the hover line,
 *              flipped to the left near the panel's right edge
 **************************************************************/
void mg_hover_tag(cairo_t *cr, const MgPanel *p, double time, const char *text)
{
    cairo_text_extents_t ext;
    double x = mg_px(p, time) + 6.0, y = p->y + 14.0;

    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.0);
    cairo_text_extents(cr, text, &ext);
    if (x + ext.width + 6.0 > p->x + p->w) x = mg_px(p, time) - ext.width - 10.0;

    cairo_set_source_rgba(cr, MX_GRAPH_BG_R, MX_GRAPH_BG_G, MX_GRAPH_BG_B, 0.85);
    cairo_rectangle(cr, x - 3.0, y - 11.0, ext.width + 6.0, 15.0);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, MX_TEXT_R, MX_TEXT_G, MX_TEXT_B);
    show_text_at(cr, x, y, text, 0.0);
}

/* ═══════════════════════════════════════════════════════════
   ANIMATION
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    mg_tick
 * Input:       widget (GtkWidget*), clock (GdkFrameClock*),
 *              data (gpointer) — MgView*
 * Output:      gboolean — G_SOURCE_CONTINUE
 * Description: Once per screen frame: move the play moment on so a
 *              whole run takes mg_play_secs of wall clock, looping
 *              at the end.  Holds still while the user is dragging.
 **************************************************************/
static gboolean mg_tick(GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
    MgView *mv   = (MgView *)data;
    gint64  now  = gdk_frame_clock_get_frame_time(clock);
    double  dt   = (mv->lastFrame > 0) ? (now - mv->lastFrame) / 1e6 : 0.0;
    double  span = mv->t[mv->n - 1] - mv->t[0];

    mv->lastFrame = now;
    if (dt > 0.1) dt = 0.1;                 /* a stalled frame shouldn't make it leap */
    if (!mv->dragging)
    {
        mv->playT += dt * span / mg_play_secs[mv->rate];
        if (mv->playT > mv->t[mv->n - 1]) mv->playT = mv->t[0];   /* and round again */
    }
    gtk_widget_queue_draw(widget);
    return G_SOURCE_CONTINUE;
}

/*************************************************************
 * Function:    mg_update_animation
 * Input:       mv (MgView*)
 * Output:      void
 * Description: Runs the tick only while Play is on, so a paused
 *              window costs nothing.
 **************************************************************/
static void mg_update_animation(MgView *mv)
{
    if (mv->playing && mv->tickId == 0)
    {
        mv->lastFrame = 0;
        mv->tickId    = gtk_widget_add_tick_callback(mv->da, mg_tick, mv, NULL);

        /* have GTK clear da for us if the drawing area goes first */
        g_object_add_weak_pointer(G_OBJECT(mv->da), (gpointer *)&mv->da);
    }
    else if (!mv->playing && mv->tickId != 0)
    {
        gtk_widget_remove_tick_callback(mv->da, mv->tickId);
        g_object_remove_weak_pointer(G_OBJECT(mv->da), (gpointer *)&mv->da);
        mv->tickId = 0;
    }
}

/*************************************************************
 * Function:    mg_stop
 * Input:       mv (MgView*)
 * Output:      void — stops the animation; call before freeing
 **************************************************************/
void mg_stop(MgView *mv)
{
    /* When a window closes, GTK throws out the drawing area before it tells
       us, and the tick goes with it.  Stopping it a second time means poking
       a widget that has left the building, and that was a crash. */
    if (mv->tickId && mv->da)
    {
        gtk_widget_remove_tick_callback(mv->da, mv->tickId);
        g_object_remove_weak_pointer(G_OBJECT(mv->da), (gpointer *)&mv->da);
    }
    mv->tickId = 0;
}

/* ═══════════════════════════════════════════════════════════
   EVENT HANDLERS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    mg_on_motion
 * Description: Mouse moved: over a time panel, show the hover line
 *              and the values under it.
 **************************************************************/
static void mg_on_motion(GtkEventControllerMotion *ctl, double x, double y, gpointer data)
{
    MgView *mv = (MgView *)data;

    (void)ctl;
    if (mg_in_panels(mv, x, y))
    {
        mv->hoverT = mg_time_at_x(mv, x);
        gtk_widget_set_cursor_from_name(mv->da, "crosshair");
    }
    else
    {
        mv->hoverT = -1.0;
        gtk_widget_set_cursor_from_name(mv->da, NULL);
    }
    gtk_widget_queue_draw(mv->da);
}

/*************************************************************
 * Function:    mg_on_leave
 * Description: Mouse left the window: no hover line.
 **************************************************************/
static void mg_on_leave(GtkEventControllerMotion *ctl, gpointer data)
{
    MgView *mv = (MgView *)data;

    (void)ctl;
    mv->hoverT = -1.0;
    gtk_widget_queue_draw(mv->da);
}

/*************************************************************
 * Function:    mg_on_drag_begin
 * Description: Press on a time panel: jump to that moment and hold
 *              it there while the button stays down.
 **************************************************************/
static void mg_on_drag_begin(GtkGestureDrag *g, double x, double y, gpointer data)
{
    MgView *mv = (MgView *)data;

    (void)g;
    if (!mg_in_panels(mv, x, y)) return;
    mv->dragging = TRUE;
    mv->dragX0   = x;
    mv->playT    = mg_time_at_x(mv, x);
    gtk_widget_queue_draw(mv->da);
}

/*************************************************************
 * Function:    mg_on_drag_update
 * Description: Dragging: the drawings follow the mouse through time.
 **************************************************************/
static void mg_on_drag_update(GtkGestureDrag *g, double offX, double offY, gpointer data)
{
    MgView *mv = (MgView *)data;

    (void)g;
    (void)offY;
    if (!mv->dragging) return;
    mv->playT  = mg_time_at_x(mv, mv->dragX0 + offX);
    mv->hoverT = mv->playT;
    gtk_widget_queue_draw(mv->da);
}

/*************************************************************
 * Function:    mg_on_drag_end
 * Description: Let go: playback (if on) carries on from here.
 **************************************************************/
static void mg_on_drag_end(GtkGestureDrag *g, double offX, double offY, gpointer data)
{
    MgView *mv = (MgView *)data;

    (void)g;
    (void)offX;
    (void)offY;
    mv->dragging  = FALSE;
    mv->lastFrame = 0;
}

/*************************************************************
 * Function:    mg_on_play_toggled
 * Description: Play / Pause.
 **************************************************************/
static void mg_on_play_toggled(GtkToggleButton *btn, gpointer data)
{
    MgView *mv = (MgView *)data;

    mv->playing = gtk_toggle_button_get_active(btn);
    gtk_button_set_label(GTK_BUTTON(btn), mv->playing ? "⏸  Pause" : "▶  Play");
    mg_update_animation(mv);
}

/*************************************************************
 * Function:    mg_on_rate_clicked
 * Description: Cycle slow → normal → fast playback.
 **************************************************************/
static void mg_on_rate_clicked(GtkButton *btn, gpointer data)
{
    MgView *mv = (MgView *)data;

    mv->rate = (mv->rate + 1) % MG_N_RATES;
    gtk_button_set_label(btn, mg_play_labels[mv->rate]);
}

/*************************************************************
 * Function:    mg_on_restart
 * Description: Back to the start of the run.
 **************************************************************/
static void mg_on_restart(GtkButton *btn, gpointer data)
{
    MgView *mv = (MgView *)data;

    (void)btn;
    mv->playT = mv->t[0];
    gtk_widget_queue_draw(mv->da);
}

/* ═══════════════════════════════════════════════════════════
   THE WINDOW
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    mg_toolbar_button
 * Input:       box (GtkWidget*), btn (GtkWidget*), css (const char*),
 *              tip (const char*)
 * Output:      GtkWidget* — btn, appended to box
 **************************************************************/
GtkWidget *mg_toolbar_button(GtkWidget *box, GtkWidget *btn,
                             const char *css, const char *tip)
{
    gtk_widget_add_css_class(btn, css);
    gtk_widget_set_tooltip_text(btn, tip);
    gtk_box_append(GTK_BOX(box), btn);
    return btn;
}

/*************************************************************
 * Function:    mg_window_begin
 * Input:       mv (MgView*), title (const char*), w, h (int)
 * Output:      GtkWidget* — the toolbar, for the window's own toggles
 * Description: Window, toolbar and title, the same as every other
 *              Mathrix plot window.  Playback starts at the top.
 **************************************************************/
GtkWidget *mg_window_begin(MgView *mv, const char *title, int w, int h)
{
    AppState  *st = app_state_get();
    GtkWidget *lbl;

    mv->playT   = mv->t[0];
    mv->hoverT  = -1.0;
    mv->playing = TRUE;
    mv->rate    = 1;                              /* normal */

    mv->window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(mv->window), title);
    gtk_window_set_default_size(GTK_WINDOW(mv->window), w, h);
    gtk_window_set_transient_for(GTK_WINDOW(mv->window), GTK_WINDOW(st->window));
    gtk_window_set_modal(GTK_WINDOW(mv->window), FALSE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(mv->window), FALSE);

    mv->vbox    = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    mv->toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(mv->toolbar, "graph-toolbar");
    gtk_widget_set_margin_start(mv->toolbar, 12);
    gtk_widget_set_margin_end(mv->toolbar, 8);
    gtk_widget_set_margin_top(mv->toolbar, 6);
    gtk_widget_set_margin_bottom(mv->toolbar, 6);

    lbl = gtk_label_new(title);
    gtk_widget_set_hexpand(lbl, TRUE);
    gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
    gtk_widget_add_css_class(lbl, "graph-title-lbl");
    gtk_box_append(GTK_BOX(mv->toolbar), lbl);

    return mv->toolbar;
}

/*************************************************************
 * Function:    mg_window_finish
 * Input:       mv (MgView*), draw (GtkDrawingAreaDrawFunc),
 *              view (gpointer), on_destroy (GCallback),
 *              status (const char*)
 * Output:      void
 * Description: The shared buttons, the drawing area that listens,
 *              and off it goes.
 **************************************************************/
void mg_window_finish(MgView *mv, GtkDrawingAreaDrawFunc draw, gpointer view,
                      GCallback on_destroy, const char *status)
{
    GtkWidget          *btn;
    GtkEventController *motion;
    GtkGesture         *drag;

    /* ── shared buttons, after the window's own toggles ── */
    mv->playBtn = mg_toolbar_button(mv->toolbar, gtk_toggle_button_new_with_label("⏸  Pause"),
                                    "mathrix-run-btn", "Start or stop the slow-motion playback");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(mv->playBtn), TRUE);
    g_signal_connect(mv->playBtn, "toggled", G_CALLBACK(mg_on_play_toggled), mv);

    mv->rateBtn = mg_toolbar_button(mv->toolbar, gtk_button_new_with_label(mg_play_labels[mv->rate]),
                                    "mathrix-run-btn", "How fast the playback runs");
    g_signal_connect(mv->rateBtn, "clicked", G_CALLBACK(mg_on_rate_clicked), mv);

    btn = mg_toolbar_button(mv->toolbar, gtk_button_new_with_label("⏮  Restart"),
                            "mathrix-run-btn", "Back to the start of the run");
    g_signal_connect(btn, "clicked", G_CALLBACK(mg_on_restart), mv);

    btn = mg_toolbar_button(mv->toolbar, gtk_button_new_with_label("✕ Close"),
                            "mathrix-run-btn", "Close this window");
    g_signal_connect_swapped(btn, "clicked", G_CALLBACK(gtk_window_destroy), mv->window);

    gtk_box_append(GTK_BOX(mv->vbox), mv->toolbar);
    gtk_box_append(GTK_BOX(mv->vbox), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));

    /* ── drawing area that listens ── */
    mv->da = gtk_drawing_area_new();
    gtk_widget_set_hexpand(mv->da, TRUE);
    gtk_widget_set_vexpand(mv->da, TRUE);
    gtk_widget_set_size_request(mv->da, 900, 640);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(mv->da), draw, view, NULL);

    motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "motion", G_CALLBACK(mg_on_motion), mv);
    g_signal_connect(motion, "leave",  G_CALLBACK(mg_on_leave),  mv);
    gtk_widget_add_controller(mv->da, motion);

    drag = gtk_gesture_drag_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag), GDK_BUTTON_PRIMARY);
    g_signal_connect(drag, "drag-begin",  G_CALLBACK(mg_on_drag_begin),  mv);
    g_signal_connect(drag, "drag-update", G_CALLBACK(mg_on_drag_update), mv);
    g_signal_connect(drag, "drag-end",    G_CALLBACK(mg_on_drag_end),    mv);
    gtk_widget_add_controller(mv->da, GTK_EVENT_CONTROLLER(drag));

    gtk_box_append(GTK_BOX(mv->vbox), mv->da);

    g_signal_connect(mv->window, "destroy", on_destroy, view);
    gtk_window_set_child(GTK_WINDOW(mv->window), mv->vbox);
    gtk_window_present(GTK_WINDOW(mv->window));

    mg_update_animation(mv);
    app_status_set("%s", status);
}
