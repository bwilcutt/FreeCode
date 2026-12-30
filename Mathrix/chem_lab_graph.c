/* =============================================================================
 * File:         chem_lab_graph.c
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-30
 * Description:  Cairo drawing windows for phase diagram, stick spectrum,
 *               atomic electron shells and periodic table heatmap.
 *               All numbers come from Calc; this file only draws them.
 * ============================================================================= */

#define _GNU_SOURCE

#include "chem_lab_graph.h"
#include "graph.h"
#include "app_state.h"
#include "colors.h"

#include <gtk/gtk.h>
#include <cairo.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct
{
    PlotType    type;
    GtkWidget  *window;
    GtkWidget  *da;
    GtkWidget  *status;
    int         last_w, last_h;

    /* phase */
    double     *vapT, *vapP;  int n_vap;
    double     *subT, *subP;  int n_sub;
    double     *meltT, *meltP; int n_melt;
    double      Tt, Pt, Tc, Pc;
    int         phase_kind;

    /* spectrum */
    double     *sx, *sy;  int n_spec;
    int         spec_kind;
    int         hover_peak;
    int         selected_peak;

    /* atomic */
    int         Z, n_shells;
    double     *shells;

    /* periodic */
    double     *pz, *pv;  int n_cells;
    double      pmax;
    int         prop;
} LabView;

static const char *lab_sym[55] = {
    "", "H", "He", "Li", "Be", "B", "C", "N", "O", "F", "Ne",
    "Na", "Mg", "Al", "Si", "P", "S", "Cl", "Ar",
    "K", "Ca", "Sc", "Ti", "V", "Cr", "Mn", "Fe", "Co", "Ni", "Cu",
    "Zn", "Ga", "Ge", "As", "Se", "Br", "Kr",
    "Rb", "Sr", "Y", "Zr", "Nb", "Mo", "Tc", "Ru", "Rh", "Pd", "Ag",
    "Cd", "In", "Sn", "Sb", "Te", "I", "Xe"
};

/* ═══════════════════════════════════════════════════════════
   SMALL DRAWING HELPERS
   ═══════════════════════════════════════════════════════════ */

static void lab_text(cairo_t *cr, double x, double y, double size,
                     const char *text, double align,
                     double r, double g, double b)
{
    cairo_text_extents_t ext;
    cairo_set_font_size(cr, size);
    cairo_text_extents(cr, text, &ext);
    cairo_set_source_rgb(cr, r, g, b);
    cairo_move_to(cr, x - align * ext.width, y);
    cairo_show_text(cr, text);
}

static void lab_line(cairo_t *cr, double x1, double y1,
                     double x2, double y2,
                     double r, double g, double b, double width)
{
    cairo_set_source_rgb(cr, r, g, b);
    cairo_set_line_width(cr, width);
    cairo_move_to(cr, x1, y1);
    cairo_line_to(cr, x2, y2);
    cairo_stroke(cr);
}

static void lab_grid_xy(cairo_t *cr,
                        double px, double py, double pw, double ph,
                        double xlo, double xhi, double ylo, double yhi,
                        const char *xlabel, const char *ylabel,
                        int y_log)
{
    int    i;
    char   buf[64];
    double x, y;

    for (i = 0; i <= 5; i++)
    {
        x = px + pw * i / 5.0;
        y = py + ph * i / 5.0;
        lab_line(cr, x, py, x, py + ph, MX_SURFACE1_R, MX_SURFACE1_G,
                 MX_SURFACE1_B, 1.0);
        lab_line(cr, px, y, px + pw, y, MX_SURFACE1_R, MX_SURFACE1_G,
                 MX_SURFACE1_B, 1.0);

        snprintf(buf, sizeof(buf), "%.3g", xlo + (xhi - xlo) * i / 5.0);
        lab_text(cr, x, py + ph + 18, 11, buf, 0.5,
                 MX_SUBTEXT1_R, MX_SUBTEXT1_G, MX_SUBTEXT1_B);

        if (y_log)
        {
            double lv = ylo + (yhi - ylo) * i / 5.0;
            if (fabs(lv - round(lv)) < 0.01)
                snprintf(buf, sizeof(buf), "1e%.0f", lv);
            else
                snprintf(buf, sizeof(buf), "%.2g", pow(10.0, lv));
        }
        else
            snprintf(buf, sizeof(buf), "%.3g", ylo + (yhi - ylo) * i / 5.0);

        lab_text(cr, px - 8, py + ph - ph * i / 5.0 + 4, 11, buf, 1.0,
                 MX_SUBTEXT1_R, MX_SUBTEXT1_G, MX_SUBTEXT1_B);
    }

    lab_line(cr, px, py, px, py + ph, MX_OVERLAY1_R, MX_OVERLAY1_G,
             MX_OVERLAY1_B, 1.5);
    lab_line(cr, px, py + ph, px + pw, py + ph, MX_OVERLAY1_R, MX_OVERLAY1_G,
             MX_OVERLAY1_B, 1.5);

    lab_text(cr, px + pw / 2.0, py + ph + 42, 13, xlabel, 0.5,
             MX_SUBTEXT1_R, MX_SUBTEXT1_G, MX_SUBTEXT1_B);
    lab_text(cr, px, py - 12, 13, ylabel, 0.0,
             MX_SUBTEXT1_R, MX_SUBTEXT1_G, MX_SUBTEXT1_B);
}

/* ═══════════════════════════════════════════════════════════
   SPECTRUM DRAWING + PICKING
   ═══════════════════════════════════════════════════════════ */

static void lab_spectrum_box(LabView *v, int w, int h,
                             double *px, double *py, double *pw,
                             double *ph, double *xlo, double *xhi)
{
    int    i;
    double xmin, xmax, pad, ymax = 0.0;
    double mx = 76.0, mr = 28.0, mt = 34.0, mb = 64.0;

    *px = mx;
    *py = mt;
    *pw = w - mx - mr;
    *ph = h - mt - mb;
    if (*pw < 10.0) *pw = 10.0;
    if (*ph < 10.0) *ph = 10.0;

    xmin = xmax = 0.0;
    for (i = 0; i < v->n_spec; i++)
    {
        if (i == 0 || v->sx[i] < xmin) xmin = v->sx[i];
        if (i == 0 || v->sx[i] > xmax) xmax = v->sx[i];
        if (v->sy[i] > ymax) ymax = v->sy[i];
    }
    if (xmax <= xmin) { xmin -= 1.0; xmax += 1.0; }
    pad = (xmax - xmin) * 0.06;
    *xlo = xmin - pad;
    *xhi = xmax + pad;
    (void)ymax;
}

static int lab_spectrum_nearest(LabView *v, int w, int h, double mx)
{
    double px, py, pw, ph, xlo, xhi;
    int    i, best = -1;
    double bestd = 18.0;

    if (v->n_spec <= 0) return -1;
    lab_spectrum_box(v, w, h, &px, &py, &pw, &ph, &xlo, &xhi);
    for (i = 0; i < v->n_spec; i++)
    {
        double sx = px + (v->sx[i] - xlo) / (xhi - xlo) * pw;
        double d = fabs(sx - mx);
        if (d < bestd) { bestd = d; best = i; }
    }
    return best;
}

static void lab_draw_spectrum(cairo_t *cr, LabView *v, int w, int h)
{
    double px, py, pw, ph, xlo, xhi;
    double ymax = 0.0;
    int    i;
    char   buf[96];
    const char *xlabel = "m/z";
    double y0;

    lab_spectrum_box(v, w, h, &px, &py, &pw, &ph, &xlo, &xhi);
    for (i = 0; i < v->n_spec; i++) if (v->sy[i] > ymax) ymax = v->sy[i];
    if (ymax <= 0.0) ymax = 1.0;
    ymax *= 1.15;
    if (v->spec_kind == 1) xlabel = "Wavenumber (cm^-1)";
    else if (v->spec_kind == 2) xlabel = "Chemical shift (ppm)";

    lab_text(cr, px, py - 12, 14, "Peak intensity", 0.0,
             MX_SUBTEXT1_R, MX_SUBTEXT1_G, MX_SUBTEXT1_B);
    lab_grid_xy(cr, px, py, pw, ph, xlo, xhi, 0.0, ymax, xlabel, "", 0);

    y0 = py + ph;
    for (i = 0; i < v->n_spec; i++)
    {
        double xx = px + (v->sx[i] - xlo) / (xhi - xlo) * pw;
        double yy = y0 - (v->sy[i] / ymax) * ph;
        int    on = (i == v->selected_peak || i == v->hover_peak);

        lab_line(cr, xx, y0, xx, yy,
                 on ? MX_YELLOW_R : MX_SAPPHIRE_R,
                 on ? MX_YELLOW_G : MX_SAPPHIRE_G,
                 on ? MX_YELLOW_B : MX_SAPPHIRE_B,
                 on ? 4.0 : 2.5);

        if (on)
        {
            snprintf(buf, sizeof(buf), "%.4g  |  %.4g", v->sx[i], v->sy[i]);
            lab_text(cr, xx, yy - 8, 12, buf, 0.5,
                     MX_YELLOW_R, MX_YELLOW_G, MX_YELLOW_B);
        }
    }
}

static void lab_update_status(LabView *v)
{
    char buf[160];

    if (!v->status) return;
    if (v->type == PLOT_SPECTRUM)
    {
        int p = (v->hover_peak >= 0) ? v->hover_peak : v->selected_peak;
        if (p >= 0 && p < v->n_spec)
            snprintf(buf, sizeof(buf),
                     "Peak %.6g  |  Intensity %.6g   (click a peak to keep it)",
                     v->sx[p], v->sy[p]);
        else
            snprintf(buf, sizeof(buf),
                     "Move the pointer over a peak.  Click a peak to keep its value.");
    }
    else if (v->type == PLOT_ATOM)
    {
        int i;
        snprintf(buf, sizeof(buf), "Element Z = %d.  Shells:", v->Z);
        for (i = 0; i < v->n_shells; i++)
        {
            char part[24];
            snprintf(part, sizeof(part), " %d%s", (int)(v->shells[i] + 0.5),
                     i + 1 < v->n_shells ? "," : "");
            strncat(buf, part, sizeof(buf) - strlen(buf) - 1);
        }
    }
    else if (v->type == PLOT_PERIODIC)
        snprintf(buf, sizeof(buf),
                 "%s heatmap.  Dark cells have no value.",
                 v->prop == 1 ? "Atomic number" : "Electronegativity");
    else
        snprintf(buf, sizeof(buf),
                 "Log pressure on the vertical axis.  Dots mark the triple point and critical point.");
    gtk_label_set_text(GTK_LABEL(v->status), buf);
}

/* ═══════════════════════════════════════════════════════════
   PHASE DIAGRAM
   ═══════════════════════════════════════════════════════════ */

static double lab_interp_logp(const double *T, const double *P, int n, double t)
{
    int    i;
    if (n <= 0) return 0.0;
    if (t <= T[0]) return log10(P[0]);
    if (t >= T[n - 1]) return log10(P[n - 1]);
    for (i = 1; i < n; i++)
    {
        if (t <= T[i])
        {
            double f = (t - T[i - 1]) / (T[i] - T[i - 1]);
            return log10(P[i - 1]) + f * (log10(P[i]) - log10(P[i - 1]));
        }
    }
    return log10(P[n - 1]);
}

static void lab_draw_phase(cairo_t *cr, LabView *v, int w, int h)
{
    double px = 82.0, py = 36.0, pw = w - 116.0, ph = h - 98.0;
    double Tlo, Thi, Plo, Phi;
    double Tmid, pvap;
    int    i;

    if (pw < 10.0) pw = 10.0;
    if (ph < 10.0) ph = 10.0;
    Tlo = floor(v->subT[0] / 20.0) * 20.0;
    Thi = ceil(v->Tc * 1.06 / 20.0) * 20.0;
    Plo = floor(log10(v->subP[0])) - 0.3;
    Phi = ceil(log10(v->meltP[v->n_melt - 1])) + 0.3;

    lab_text(cr, px, py - 13, 14,
             v->phase_kind == 1 ? "Water phase diagram" : "CO2 phase diagram",
             0.0, MX_SUBTEXT1_R, MX_SUBTEXT1_G, MX_SUBTEXT1_B);
    lab_grid_xy(cr, px, py, pw, ph, Tlo, Thi, Plo, Phi,
                "Temperature (K)", "Pressure (Pa, log scale)", 1);

#define PHX(t) (px + ((t) - Tlo) / (Thi - Tlo) * pw)
#define PHY(p) (py + ph - ((p) - Plo) / (Phi - Plo) * ph)

    /* region labels */
    {
        double ts = Tlo + 0.14 * (v->Tt - Tlo);
        double ps = log10(v->Pt) + 1.3;
        lab_text(cr, PHX(ts), PHY(ps), 15, "SOLID", 0.5,
                 MX_SUBTEXT1_R, MX_SUBTEXT1_G, MX_SUBTEXT1_B);
    }
    Tmid = v->Tt + 0.45 * (v->Tc - v->Tt);
    pvap = lab_interp_logp(v->vapT, v->vapP, v->n_vap, Tmid);
    lab_text(cr, PHX(Tmid), PHY(pvap + 1.2), 15, "LIQUID", 0.5,
             MX_SUBTEXT1_R, MX_SUBTEXT1_G, MX_SUBTEXT1_B);
    lab_text(cr, PHX(Tlo + 0.78 * (Thi - Tlo)), PHY(Plo + 1.2), 15,
             "GAS", 0.5, MX_SUBTEXT1_R, MX_SUBTEXT1_G, MX_SUBTEXT1_B);

    /* boundary curves */
    cairo_set_line_width(cr, 2.5);
    cairo_set_source_rgb(cr, MX_SAPPHIRE_R, MX_SAPPHIRE_G, MX_SAPPHIRE_B);
    for (i = 0; i < v->n_sub; i++)
    {
        double x = PHX(v->subT[i]), y = PHY(log10(v->subP[i]));
        if (i == 0) cairo_move_to(cr, x, y); else cairo_line_to(cr, x, y);
    }
    cairo_stroke(cr);

    cairo_set_source_rgb(cr, MX_GREEN_R, MX_GREEN_G, MX_GREEN_B);
    for (i = 0; i < v->n_vap; i++)
    {
        double x = PHX(v->vapT[i]), y = PHY(log10(v->vapP[i]));
        if (i == 0) cairo_move_to(cr, x, y); else cairo_line_to(cr, x, y);
    }
    cairo_stroke(cr);

    cairo_set_source_rgb(cr, MX_PEACH_R, MX_PEACH_G, MX_PEACH_B);
    for (i = 0; i < v->n_melt; i++)
    {
        double x = PHX(v->meltT[i]), y = PHY(log10(v->meltP[i]));
        if (i == 0) cairo_move_to(cr, x, y); else cairo_line_to(cr, x, y);
    }
    cairo_stroke(cr);

    /* triple and critical points */
    cairo_set_source_rgb(cr, MX_YELLOW_R, MX_YELLOW_G, MX_YELLOW_B);
    cairo_arc(cr, PHX(v->Tt), PHY(log10(v->Pt)), 5.0, 0, 2 * M_PI);
    cairo_fill(cr);
    lab_text(cr, PHX(v->Tt) + 8, PHY(log10(v->Pt)) - 7, 11, "Triple point",
             0.0, MX_YELLOW_R, MX_YELLOW_G, MX_YELLOW_B);

    cairo_set_source_rgb(cr, MX_RED_R, MX_RED_G, MX_RED_B);
    cairo_arc(cr, PHX(v->Tc), PHY(log10(v->Pc)), 5.0, 0, 2 * M_PI);
    cairo_fill(cr);
    lab_text(cr, PHX(v->Tc) - 8, PHY(log10(v->Pc)) - 8, 11, "Critical point",
             1.0, MX_RED_R, MX_RED_G, MX_RED_B);

#undef PHX
#undef PHY
}

/* ═══════════════════════════════════════════════════════════
   ATOMIC ELECTRON SHELLS
   ═══════════════════════════════════════════════════════════ */

static void lab_draw_atomic(cairo_t *cr, LabView *v, int w, int h)
{
    double cx = w / 2.0, cy = h / 2.0 + 8.0;
    double maxr = fmin(w, h) * 0.39;
    double nuc_r = fmax(24.0, maxr * 0.17);
    double inner = nuc_r + 24.0;
    int    i, j;
    static const double rr[8] = { 0.541, 0.651, 0.569, 0.953, 0.714,
                                  0.596, 0.812, 0.965 };
    static const double gg[8] = { 0.678, 0.855, 0.843, 0.788, 0.773,
                                  0.565, 0.729, 0.682 };
    static const double bb[8] = { 0.957, 0.584, 0.890, 0.522, 0.920,
                                  0.514, 0.871, 0.729 };

    for (i = 0; i < v->n_shells; i++)
    {
        double r = v->n_shells == 1 ? maxr : inner + (maxr - inner) * i / (v->n_shells - 1);
        int    count = (int)(v->shells[i] + 0.5);
        double dotr = 4.2;
        if (count > 0)
            dotr = fmin(5.0, fmax(2.0, (2.0 * M_PI * r / count) * 0.28));

        cairo_set_source_rgb(cr, MX_SURFACE1_R, MX_SURFACE1_G, MX_SURFACE1_B);
        cairo_set_line_width(cr, 1.6);
        cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
        cairo_stroke(cr);

        for (j = 0; j < count; j++)
        {
            double a = -M_PI / 2.0 + 2.0 * M_PI * j / count;
            double ex = cx + r * cos(a), ey = cy + r * sin(a);
            cairo_set_source_rgb(cr, rr[i % 8], gg[i % 8], bb[i % 8]);
            cairo_arc(cr, ex, ey, dotr, 0, 2 * M_PI);
            cairo_fill(cr);
        }

        {
            char label[32];
            snprintf(label, sizeof(label), "n=%d: %d", i + 1, count);
            lab_text(cr, cx + r * 0.707 + 6, cy - r * 0.707 - 4, 11,
                     label, 0.0, MX_SUBTEXT1_R, MX_SUBTEXT1_G, MX_SUBTEXT1_B);
        }
    }

    cairo_set_source_rgb(cr, MX_SURFACE0_R, MX_SURFACE0_G, MX_SURFACE0_B);
    cairo_arc(cr, cx, cy, nuc_r, 0, 2 * M_PI);
    cairo_fill_preserve(cr);
    cairo_set_source_rgb(cr, MX_SAPPHIRE_R, MX_SAPPHIRE_G, MX_SAPPHIRE_B);
    cairo_set_line_width(cr, 2.0);
    cairo_stroke(cr);

    lab_text(cr, cx, cy + 8, nuc_r * 0.72,
             (v->Z >= 1 && v->Z <= 54) ? lab_sym[v->Z] : "?",
             0.5, MX_TEXT_R, MX_TEXT_G, MX_TEXT_B);
    {
        char zbuf[32];
        snprintf(zbuf, sizeof(zbuf), "Z = %d", v->Z);
        lab_text(cr, cx, cy + nuc_r + 20, 13, zbuf, 0.5,
                 MX_SUBTEXT1_R, MX_SUBTEXT1_G, MX_SUBTEXT1_B);
    }
}

/* ═══════════════════════════════════════════════════════════
   PERIODIC TABLE HEATMAP
   ═══════════════════════════════════════════════════════════ */

static void lab_draw_periodic(cairo_t *cr, LabView *v, int w, int h)
{
    double ml = 28.0, mr = 28.0, mt = 48.0, mb = 26.0;
    double cw = (w - ml - mr) / 18.0;
    double ch = (h - mt - mb) / 5.0;
    int    r, c;
    char   buf[64];

    if (cw > ch) { cw = ch; ml = (w - cw * 18.0) / 2.0; }
    else         { ch = cw; mt = 48.0 + (h - mt - mb - ch * 5.0) / 2.0; }

    lab_text(cr, ml, 26.0, 15,
             v->prop == 1 ? "Periodic table — atomic number"
                          : "Periodic table — electronegativity",
             0.0, MX_SUBTEXT1_R, MX_SUBTEXT1_G, MX_SUBTEXT1_B);
    snprintf(buf, sizeof(buf), "Max %.3g", v->pmax);
    lab_text(cr, w - mr, 26.0, 12, buf, 1.0,
             MX_SUBTEXT1_R, MX_SUBTEXT1_G, MX_SUBTEXT1_B);

    for (r = 0; r < 5; r++)
    for (c = 0; c < 18; c++)
    {
        int    idx = r * 18 + c;
        double z = (idx < v->n_cells) ? v->pz[idx] : 0.0;
        double val = (idx < v->n_cells) ? v->pv[idx] : 0.0;
        double x = ml + c * cw, y = mt + r * ch;

        if (z <= 0.5)
        {
            cairo_set_source_rgb(cr, MX_MANTLE_R, MX_MANTLE_G, MX_MANTLE_B);
            cairo_rectangle(cr, x + 1, y + 1, cw - 2, ch - 2);
            cairo_fill(cr);
            continue;
        }
        if (val > 0.0 && v->pmax > 0.0)
        {
            double t = val / v->pmax;
            double crr = 0.212 + t * 0.72;
            double cgg = 0.227 + t * 0.34;
            double cbb = 0.310 + t * 0.02;
            cairo_set_source_rgb(cr, crr, cgg, cbb);
        }
        else
            cairo_set_source_rgb(cr, MX_SURFACE0_R, MX_SURFACE0_G, MX_SURFACE0_B);
        cairo_rectangle(cr, x + 1, y + 1, cw - 2, ch - 2);
        cairo_fill(cr);

        if (cw >= 26.0)
        {
            int zi = (int)(z + 0.5);
            lab_text(cr, x + cw / 2.0, y + ch * 0.50, cw * 0.30,
                     (zi >= 1 && zi <= 54) ? lab_sym[zi] : "?",
                     0.5, MX_TEXT_R, MX_TEXT_G, MX_TEXT_B);
            if (cw >= 46.0 && val > 0.0)
            {
                snprintf(buf, sizeof(buf), "%.2f", val);
                lab_text(cr, x + cw / 2.0, y + ch * 0.78, cw * 0.16, buf, 0.5,
                         MX_SUBTEXT1_R, MX_SUBTEXT1_G, MX_SUBTEXT1_B);
            }
        }
    }
}

/* ═══════════════════════════════════════════════════════════
   DRAW + EVENTS + PRINT
   ═══════════════════════════════════════════════════════════ */

static void lab_on_draw(GtkDrawingArea *da, cairo_t *cr,
                        int w, int h, gpointer data)
{
    LabView *v = (LabView *)data;
    (void)da;
    v->last_w = w;
    v->last_h = h;

    cairo_set_source_rgb(cr, MX_BASE_R, MX_BASE_G, MX_BASE_B);
    cairo_paint(cr);

    if (v->type == PLOT_PHASE)         lab_draw_phase(cr, v, w, h);
    else if (v->type == PLOT_SPECTRUM) lab_draw_spectrum(cr, v, w, h);
    else if (v->type == PLOT_ATOM)     lab_draw_atomic(cr, v, w, h);
    else if (v->type == PLOT_PERIODIC) lab_draw_periodic(cr, v, w, h);
}

static void lab_on_motion(GtkEventControllerMotion *c,
                          double x, double y, gpointer data)
{
    LabView *v = (LabView *)data;
    int      p;
    (void)c;
    (void)y;
    if (v->type != PLOT_SPECTRUM) return;
    p = lab_spectrum_nearest(v, v->last_w, v->last_h, x);
    if (p != v->hover_peak)
    {
        v->hover_peak = p;
        lab_update_status(v);
        gtk_widget_queue_draw(v->da);
    }
}

static void lab_on_click(GtkGestureClick *g, int n_press,
                         double x, double y, gpointer data)
{
    LabView *v = (LabView *)data;
    int      p;
    (void)g;
    (void)y;
    if (n_press != 1 || v->type != PLOT_SPECTRUM) return;
    p = lab_spectrum_nearest(v, v->last_w, v->last_h, x);
    if (p >= 0)
    {
        v->selected_peak = p;
        lab_update_status(v);
        gtk_widget_queue_draw(v->da);
    }
}

static void lab_paperize_pixel(guint32 *px)
{
    double r = ((*px >> 16) & 0xFF) / 255.0;
    double g = ((*px >>  8) & 0xFF) / 255.0;
    double b = ( *px        & 0xFF) / 255.0;
    double mx = fmax(r, fmax(g, b));
    double mn = fmin(r, fmin(g, b));
    double l  = (mx + mn) / 2.0;
    double nl = 1.0 - l;
    double k;

    if (nl >= 0.78) { *px = 0x00FFFFFF; return; }
    k = (fmin(l, 1.0 - l) > 1e-9) ? fmin(nl, 1.0 - nl) / fmin(l, 1.0 - l) : 0.0;
    r = nl + (r - l) * k;
    g = nl + (g - l) * k;
    b = nl + (b - l) * k;
    *px = ((guint32)(fmin(fmax(r, 0.0), 1.0) * 255.0 + 0.5) << 16) |
          ((guint32)(fmin(fmax(g, 0.0), 1.0) * 255.0 + 0.5) <<  8) |
           (guint32)(fmin(fmax(b, 0.0), 1.0) * 255.0 + 0.5);
}

static void lab_on_print_draw_page(GtkPrintOperation *op,
                                   GtkPrintContext *ctx,
                                   int page_nr, gpointer data)
{
    LabView *v = (LabView *)data;
    cairo_t *cr = gtk_print_context_get_cairo_context(ctx);
    double w = gtk_print_context_get_width(ctx);
    double h = gtk_print_context_get_height(ctx);
    const double scale = 4.0;
    int img_w = (int)ceil(w * scale), img_h = (int)ceil(h * scale);
    cairo_surface_t *img;
    cairo_t *icr;
    unsigned char *pixels;
    int stride, x, y;
    int saved_hover = v->hover_peak;

    (void)op;
    (void)page_nr;
    if (img_w <= 0 || img_h <= 0) return;

    img = cairo_image_surface_create(CAIRO_FORMAT_RGB24, img_w, img_h);
    icr = cairo_create(img);
    cairo_scale(icr, scale, scale);
    v->hover_peak = -1;
    lab_on_draw(NULL, icr, (int)w, (int)h, v);
    v->hover_peak = saved_hover;
    cairo_destroy(icr);

    cairo_surface_flush(img);
    pixels = cairo_image_surface_get_data(img);
    stride = cairo_image_surface_get_stride(img);
    for (y = 0; y < img_h; y++)
    {
        guint32 *row = (guint32 *)(pixels + (size_t)y * stride);
        for (x = 0; x < img_w; x++) lab_paperize_pixel(&row[x]);
    }
    cairo_surface_mark_dirty(img);

    cairo_save(cr);
    cairo_rectangle(cr, 0, 0, w, h);
    cairo_clip(cr);
    cairo_scale(cr, 1.0 / scale, 1.0 / scale);
    cairo_set_source_surface(cr, img, 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);
    cairo_surface_destroy(img);
    gtk_widget_queue_draw(v->da);
}

static void lab_on_print_clicked(GtkButton *btn, gpointer data)
{
    LabView *v = (LabView *)data;
    GtkPrintOperation *op;
    GtkPageSetup *setup;
    GtkPrintOperationResult result;
    GError *err = NULL;

    (void)btn;
    op = gtk_print_operation_new();
    gtk_print_operation_set_n_pages(op, 1);
    gtk_print_operation_set_job_name(op, "Chemistry Graph");
    gtk_print_operation_set_unit(op, GTK_UNIT_POINTS);
    setup = gtk_page_setup_new();
    gtk_page_setup_set_orientation(setup, GTK_PAGE_ORIENTATION_LANDSCAPE);
    gtk_print_operation_set_default_page_setup(op, setup);
    g_object_unref(setup);
    g_signal_connect(op, "draw-page",
                     G_CALLBACK(lab_on_print_draw_page), v);
    result = gtk_print_operation_run(op,
                                     GTK_PRINT_OPERATION_ACTION_PRINT_DIALOG,
                                     GTK_WINDOW(v->window), &err);
    if (result == GTK_PRINT_OPERATION_RESULT_ERROR)
    {
        app_status_set("Printing failed: %s",
                       err ? err->message : "the printer gave no reason");
        g_clear_error(&err);
    }
    else if (result == GTK_PRINT_OPERATION_RESULT_APPLY)
        app_status_set("Sent to printer: Chemistry Graph");
    g_object_unref(op);
}

static void lab_on_destroy(GtkWidget *w, gpointer data)
{
    LabView *v = (LabView *)data;
    (void)w;
    g_free(v->vapT); g_free(v->vapP);
    g_free(v->subT); g_free(v->subP);
    g_free(v->meltT); g_free(v->meltP);
    g_free(v->sx); g_free(v->sy);
    g_free(v->shells);
    g_free(v->pz); g_free(v->pv);
    g_free(v);
}

/* ═══════════════════════════════════════════════════════════
   WINDOW BUILD
   ═══════════════════════════════════════════════════════════ */

static void lab_create_window(LabView *v, const char *title, int w, int h)
{
    AppState  *st = app_state_get();
    GtkWidget *vbox, *toolbar, *lbl, *print_btn, *close_btn;
    GtkGesture *click;
    GtkEventController *motion;

    v->window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(v->window), title);
    gtk_window_set_default_size(GTK_WINDOW(v->window), w, h);
    gtk_window_set_transient_for(GTK_WINDOW(v->window), GTK_WINDOW(st->window));
    gtk_window_set_modal(GTK_WINDOW(v->window), FALSE);

    vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(toolbar, "graph-toolbar");
    gtk_widget_set_margin_start(toolbar, 12);
    gtk_widget_set_margin_end(toolbar, 8);
    gtk_widget_set_margin_top(toolbar, 6);
    gtk_widget_set_margin_bottom(toolbar, 6);

    lbl = gtk_label_new(title);
    gtk_widget_set_hexpand(lbl, TRUE);
    gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
    gtk_widget_add_css_class(lbl, "graph-title-lbl");
    gtk_box_append(GTK_BOX(toolbar), lbl);

    print_btn = gtk_button_new_with_label("🖨 Print");
    gtk_widget_add_css_class(print_btn, "mathrix-run-btn");
    g_signal_connect(print_btn, "clicked",
                     G_CALLBACK(lab_on_print_clicked), v);
    gtk_box_append(GTK_BOX(toolbar), print_btn);

    close_btn = gtk_button_new_with_label("✕ Close");
    gtk_widget_add_css_class(close_btn, "mathrix-run-btn");
    g_signal_connect_swapped(close_btn, "clicked",
                             G_CALLBACK(gtk_window_destroy), v->window);
    gtk_box_append(GTK_BOX(toolbar), close_btn);
    gtk_box_append(GTK_BOX(vbox), toolbar);
    gtk_box_append(GTK_BOX(vbox), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));

    v->da = gtk_drawing_area_new();
    gtk_widget_set_hexpand(v->da, TRUE);
    gtk_widget_set_vexpand(v->da, TRUE);
    gtk_widget_set_size_request(v->da, w - 20, h - 110);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(v->da),
                                   lab_on_draw, v, NULL);
    gtk_box_append(GTK_BOX(vbox), v->da);

    v->status = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(v->status), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(v->status), TRUE);
    gtk_widget_set_margin_start(v->status, 12);
    gtk_widget_set_margin_end(v->status, 12);
    gtk_widget_set_margin_top(v->status, 6);
    gtk_widget_set_margin_bottom(v->status, 8);
    gtk_widget_add_css_class(v->status, "graph-title-lbl");
    gtk_box_append(GTK_BOX(vbox), v->status);

    gtk_window_set_child(GTK_WINDOW(v->window), vbox);

    if (v->type == PLOT_SPECTRUM)
    {
        motion = gtk_event_controller_motion_new();
        g_signal_connect(motion, "motion", G_CALLBACK(lab_on_motion), v);
        gtk_widget_add_controller(v->da, motion);
        click = gtk_gesture_click_new();
        g_signal_connect(click, "pressed", G_CALLBACK(lab_on_click), v);
        gtk_widget_add_controller(v->da, GTK_EVENT_CONTROLLER(click));
    }

    lab_update_status(v);
    g_signal_connect(v->window, "destroy", G_CALLBACK(lab_on_destroy), v);
    gtk_window_present(GTK_WINDOW(v->window));
}

/* ═══════════════════════════════════════════════════════════
   PUBLIC OPENERS
   ═══════════════════════════════════════════════════════════ */

void graph_window_open_phase(void)
{
    LabView *v = g_new0(LabView, 1);
    int n1, n2, n3, n4, n5, n6;
    v->type = PLOT_PHASE;
    v->vapT  = graph_fetch_vector("phase_vap_T", &n1);
    v->vapP  = graph_fetch_vector("phase_vap_P", &n2);
    v->subT  = graph_fetch_vector("phase_sub_T", &n3);
    v->subP  = graph_fetch_vector("phase_sub_P", &n4);
    v->meltT = graph_fetch_vector("phase_melt_T", &n5);
    v->meltP = graph_fetch_vector("phase_melt_P", &n6);
    v->n_vap  = n1 < n2 ? n1 : n2;
    v->n_sub  = n3 < n4 ? n3 : n4;
    v->n_melt = n5 < n6 ? n5 : n6;
    v->Tt = graph_fetch_scalar("phase_Tt");
    v->Pt = graph_fetch_scalar("phase_Pt");
    v->Tc = graph_fetch_scalar("phase_Tc");
    v->Pc = graph_fetch_scalar("phase_Pc");
    v->phase_kind = (int)graph_fetch_scalar("phase_kind");

    if (!v->vapT || !v->vapP || !v->subT || !v->subP ||
        !v->meltT || !v->meltP || v->n_vap < 2 || v->n_sub < 2 ||
        v->n_melt < 2)
    {
        app_status_set("Phase Diagram: no data — run the command again");
        lab_on_destroy(NULL, v);
        return;
    }
    lab_create_window(v, "Phase Diagram", 900, 680);
}

void graph_window_open_spectrum(void)
{
    LabView *v = g_new0(LabView, 1);
    v->type = PLOT_SPECTRUM;
    v->hover_peak = -1;
    v->selected_peak = -1;
    v->sx = graph_fetch_vector("spec_x", &v->n_spec);
    v->sy = graph_fetch_vector("spec_y", &v->n_spec);
    v->spec_kind = (int)graph_fetch_scalar("spec_kind");
    if (!v->sx || !v->sy || v->n_spec <= 0)
    {
        app_status_set("Spectrum: no peak data — run the command again");
        lab_on_destroy(NULL, v);
        return;
    }
    lab_create_window(v, "Spectrum", 980, 640);
}

void graph_window_open_atomic(void)
{
    LabView *v = g_new0(LabView, 1);
    int n = 0;
    v->type = PLOT_ATOM;
    v->Z = (int)graph_fetch_scalar("atom_Z");
    v->n_shells = (int)graph_fetch_scalar("atom_nshells");
    v->shells = graph_fetch_vector("atom_shells", &n);
    if (v->n_shells > n) v->n_shells = n;
    if (!v->shells || v->n_shells <= 0)
    {
        app_status_set("Atomic shells: no data — run the command again");
        lab_on_destroy(NULL, v);
        return;
    }
    lab_create_window(v, "Atomic Electron Shells", 760, 760);
}

void graph_window_open_periodic(void)
{
    LabView *v = g_new0(LabView, 1);
    int nz = 0, nv = 0;
    v->type = PLOT_PERIODIC;
    v->pz = graph_fetch_vector("periodic_Z", &nz);
    v->pv = graph_fetch_vector("periodic_val", &nv);
    v->n_cells = nz < nv ? nz : nv;
    v->pmax = graph_fetch_scalar("periodic_max");
    v->prop = (int)graph_fetch_scalar("periodic_prop");
    if (!v->pz || !v->pv || v->n_cells < 90)
    {
        app_status_set("Periodic table: no data — run the command again");
        lab_on_destroy(NULL, v);
        return;
    }
    lab_create_window(v, "Periodic Table Heatmap", 1120, 620);
}
