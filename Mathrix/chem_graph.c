/* =============================================================================
 * File:         chem_graph.c
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-30
 * Description:  Interactive chemistry drawing for Mathrix.  All geometry,
 *               rings, paths, substructure matching, canonical labels and
 *               atom mapping come from Calc via $chem_* variables.  This
 *               window only reads them, scales them and draws.
 * ============================================================================= */

#define _GNU_SOURCE

#include "chem_graph.h"
#include "graph.h"
#include "input_form.h"
#include "app_state.h"
#include "pipe_mgr.h"
#include "colors.h"

#include <gtk/gtk.h>
#include <cairo.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>

/* ═══════════════════════════════════════════════════════════
   TYPES
   ═══════════════════════════════════════════════════════════ */

typedef struct
{
    int     n_atoms, n_bonds;
    int    *z, *arom, *charge;
    int    *ba, *bb, *bo, *rb;
    double *x, *y;
    double *sx, *sy;
    double  atom_r;
} ChemMolView;

typedef struct
{
    GtkWidget  *window;
    GtkWidget  *da;
    GtkWidget  *status;

    char        cmd[1024];
    int         mode;                 /* chem_mode: 0..5 */
    int         n_rings;

    ChemMolView mol;                  /* molecule from smiles= */
    ChemMolView qmol;                 /* query molecule, for map */

    double     *path;   int n_path;
    double     *match;  int n_match;
    double     *rank;   int n_rank;
    double     *map;    int n_map;    /* pairs: a, b, a, b ... */

    int         pick_from;            /* path mode: first atom clicked */
    int         hover_mol;            /* -1 none, 0 main, 1 query */
    int         hover_atom;

    int         last_w, last_h;
} ChemView;

/* ═══════════════════════════════════════════════════════════
   COLORS AND ELEMENT NAMES
   ═══════════════════════════════════════════════════════════ */

static const double chem_palette[8][3] = {
    { MX_BLUE_R,    MX_BLUE_G,    MX_BLUE_B    },
    { MX_GREEN_R,   MX_GREEN_G,   MX_GREEN_B   },
    { MX_PEACH_R,   MX_PEACH_G,   MX_PEACH_B   },
    { MX_MAUVE_R,   MX_MAUVE_G,   MX_MAUVE_B   },
    { MX_YELLOW_R,  MX_YELLOW_G,  MX_YELLOW_B  },
    { MX_TEAL_R,    MX_TEAL_G,    MX_TEAL_B    },
    { MX_SKY_R,     MX_SKY_G,     MX_SKY_B     },
    { MX_RED_R,     MX_RED_G,     MX_RED_B     }
};

static const char *chem_el_symbol(int z)
{
    switch (z)
    {
        case 1:  return "H";
        case 5:  return "B";
        case 6:  return "C";
        case 7:  return "N";
        case 8:  return "O";
        case 9:  return "F";
        case 14: return "Si";
        case 15: return "P";
        case 16: return "S";
        case 17: return "Cl";
        case 35: return "Br";
        case 53: return "I";
        default: return z == 0 ? "*" : "?";
    }
}

static void chem_element_color(int z, double *r, double *g, double *b)
{
    switch (z)
    {
        case 7:  *r = MX_BLUE_R;   *g = MX_BLUE_G;   *b = MX_BLUE_B;   break;
        case 8:  *r = MX_RED_R;    *g = MX_RED_G;    *b = MX_RED_B;    break;
        case 9:
        case 17: *r = MX_GREEN_R;  *g = MX_GREEN_G;  *b = MX_GREEN_B;  break;
        case 15: *r = MX_PEACH_R;  *g = MX_PEACH_G;  *b = MX_PEACH_B;  break;
        case 16: *r = MX_YELLOW_R; *g = MX_YELLOW_G; *b = MX_YELLOW_B; break;
        case 35:
        case 53: *r = MX_MAUVE_R;  *g = MX_MAUVE_G;  *b = MX_MAUVE_B;  break;
        case 1:  *r = MX_SUBTEXT1_R; *g = MX_SUBTEXT1_G; *b = MX_SUBTEXT1_B; break;
        default: *r = MX_TEXT_R;   *g = MX_TEXT_G;   *b = MX_TEXT_B;   break;
    }
}

/* ═══════════════════════════════════════════════════════════
   DATA FETCH AND FREE
   ═══════════════════════════════════════════════════════════ */

static void chem_mol_free(ChemMolView *m)
{
    g_free(m->z);    g_free(m->arom);  g_free(m->charge);
    g_free(m->ba);   g_free(m->bb);    g_free(m->bo);     g_free(m->rb);
    g_free(m->x);    g_free(m->y);     g_free(m->sx);     g_free(m->sy);
    memset(m, 0, sizeof(*m));
}

static void chem_free_data(ChemView *v)
{
    chem_mol_free(&v->mol);
    chem_mol_free(&v->qmol);
    g_free(v->path);  v->path = NULL;  v->n_path = 0;
    g_free(v->match); v->match = NULL; v->n_match = 0;
    g_free(v->rank);  v->rank = NULL;  v->n_rank = 0;
    g_free(v->map);   v->map = NULL;   v->n_map = 0;
}

static int chem_fetch_mol(ChemMolView *m, const char *prefix,
                          int natoms, int nbonds)
{
    char    name[64];
    double *arr;
    int     n, i;

    memset(m, 0, sizeof(*m));
    m->n_atoms = natoms;
    m->n_bonds = nbonds;
    if (natoms <= 0) return 0;

    snprintf(name, sizeof(name), "%s_info", prefix);
    arr = graph_fetch_vector(name, &n);
    if (!arr || n < natoms * 3) { g_free(arr); return 0; }
    m->z      = g_new0(int, natoms);
    m->arom   = g_new0(int, natoms);
    m->charge = g_new0(int, natoms);
    for (i = 0; i < natoms; i++)
    {
        m->z[i]      = (int)arr[i * 3 + 0];
        m->arom[i]   = (int)arr[i * 3 + 1];
        m->charge[i] = (int)arr[i * 3 + 2];
    }
    g_free(arr);

    snprintf(name, sizeof(name), "%s_xy", prefix);
    arr = graph_fetch_vector(name, &n);
    if (!arr || n < natoms * 2) { g_free(arr); chem_mol_free(m); return 0; }
    m->x = g_new0(double, natoms);
    m->y = g_new0(double, natoms);
    for (i = 0; i < natoms; i++)
    {
        m->x[i] = arr[i * 2 + 0];
        m->y[i] = arr[i * 2 + 1];
    }
    g_free(arr);

    if (nbonds > 0)
    {
        snprintf(name, sizeof(name), "%s_bonds", prefix);
        arr = graph_fetch_vector(name, &n);
        if (!arr || n < nbonds * 3) { g_free(arr); chem_mol_free(m); return 0; }
        m->ba = g_new0(int, nbonds);
        m->bb = g_new0(int, nbonds);
        m->bo = g_new0(int, nbonds);
        for (i = 0; i < nbonds; i++)
        {
            m->ba[i] = (int)arr[i * 3 + 0];
            m->bb[i] = (int)arr[i * 3 + 1];
            m->bo[i] = (int)arr[i * 3 + 2];
        }
        g_free(arr);

        snprintf(name, sizeof(name), "%s_ring_bond", prefix);
        arr = graph_fetch_vector(name, &n);
        if (arr && n >= nbonds)
        {
            m->rb = g_new0(int, nbonds);
            for (i = 0; i < nbonds; i++) m->rb[i] = (int)arr[i];
        }
        g_free(arr);
    }

    m->sx = g_new0(double, natoms);
    m->sy = g_new0(double, natoms);
    return 1;
}

/*************************************************************
 * Function:    chem_fetch_all
 * Input:       v (ChemView*) — command must already be in v->cmd
 * Output:      int — 1 on success, 0 if parse has no molecule
 **************************************************************/
static int chem_fetch_all(ChemView *v)
{
    double *arr;
    int     n, na, nb, qna, qnb, len;

    chem_free_data(v);

    v->mode    = (int)graph_fetch_scalar("chem_mode");
    v->n_rings = (int)graph_fetch_scalar("chem_nrings");
    na         = (int)graph_fetch_scalar("chem_natoms");
    nb         = (int)graph_fetch_scalar("chem_nbonds");
    if (na <= 0 || !chem_fetch_mol(&v->mol, "chem", na, nb)) return 0;

    if (v->mode == 2)
    {
        len = (int)graph_fetch_scalar("chem_path_len");
        if (len > 0)
        {
            arr = graph_fetch_vector("chem_path", &n);
            if (arr && n > 0)
            {
                v->n_path = n < len ? n : len;
                v->path = g_new0(double, v->n_path);
                memcpy(v->path, arr, (size_t)v->n_path * sizeof(double));
            }
            g_free(arr);
        }
    }
    else if (v->mode == 3)
    {
        len = (int)graph_fetch_scalar("chem_match_count");
        if (len > 0)
        {
            arr = graph_fetch_vector("chem_match", &n);
            if (arr && n > 0)
            {
                v->n_match = n;
                v->match = g_new0(double, n);
                memcpy(v->match, arr, (size_t)n * sizeof(double));
            }
            g_free(arr);
        }
    }
    else if (v->mode == 4)
    {
        arr = graph_fetch_vector("chem_rank", &n);
        if (arr && n > 0)
        {
            v->n_rank = n < na ? n : na;
            v->rank = g_new0(double, v->n_rank);
            memcpy(v->rank, arr, (size_t)v->n_rank * sizeof(double));
        }
        g_free(arr);
    }
    else if (v->mode == 5)
    {
        qna = (int)graph_fetch_scalar("chem_q_natoms");
        qnb = (int)graph_fetch_scalar("chem_q_nbonds");
        if (qna > 0 && !chem_fetch_mol(&v->qmol, "chem_q", qna, qnb))
            chem_mol_free(&v->qmol);

        len = (int)graph_fetch_scalar("chem_map_size");
        if (len > 0)
        {
            arr = graph_fetch_vector("chem_map", &n);
            if (arr && n >= len * 2)
            {
                v->n_map = len;
                v->map = g_new0(double, len * 2);
                memcpy(v->map, arr, (size_t)len * 2 * sizeof(double));
            }
            g_free(arr);
        }
    }
    return 1;
}

/* ═══════════════════════════════════════════════════════════
   HIGHLIGHT HELPERS
   ═══════════════════════════════════════════════════════════ */

static int chem_is_path_atom(const ChemView *v, int a)
{
    int i;
    for (i = 0; i < v->n_path; i++)
        if ((int)v->path[i] == a) return 1;
    return 0;
}

static int chem_is_path_bond(const ChemView *v, int a, int b)
{
    int i;
    for (i = 0; i + 1 < v->n_path; i++)
    {
        int p = (int)v->path[i], q = (int)v->path[i + 1];
        if ((p == a && q == b) || (p == b && q == a)) return 1;
    }
    return 0;
}

static int chem_is_match_atom(const ChemView *v, int a)
{
    int i;
    for (i = 0; i < v->n_match; i++)
        if ((int)v->match[i] == a) return 1;
    return 0;
}

static int chem_map_pair(const ChemView *v, int which, int atom,
                         int *other, double *r, double *g, double *b)
{
    int i;
    for (i = 0; i < v->n_map; i++)
    {
        int a = (int)v->map[i * 2 + 0];
        int q = (int)v->map[i * 2 + 1];
        int hit = (which == 0) ? (a == atom) : (q == atom);
        if (!hit) continue;
        if (other) *other = (which == 0) ? q : a;
        if (r) { *r = chem_palette[i % 8][0]; *g = chem_palette[i % 8][1]; *b = chem_palette[i % 8][2]; }
        return 1;
    }
    return 0;
}

/* ═══════════════════════════════════════════════════════════
   LAYOUT ON SCREEN
   ═══════════════════════════════════════════════════════════ */

static void chem_layout_mol(ChemMolView *m, double px, double py,
                            double pw, double ph, double margin)
{
    double minx, maxx, miny, maxy, midx, midy, pcx, pcy, scale;
    int    i;

    if (m->n_atoms <= 0 || pw < 20.0 || ph < 20.0) return;

    minx = maxx = m->x[0];
    miny = maxy = m->y[0];
    for (i = 1; i < m->n_atoms; i++)
    {
        minx = fmin(minx, m->x[i]); maxx = fmax(maxx, m->x[i]);
        miny = fmin(miny, m->y[i]); maxy = fmax(maxy, m->y[i]);
    }

    if (maxx - minx < 1e-6 && maxy - miny < 1e-6) scale = 50.0;
    else
    {
        double spanx = fmax(maxx - minx, 1.7);
        double spany = fmax(maxy - miny, 1.7);
        double sx = (pw - 2.0 * margin) / spanx;
        double sy = (ph - 2.0 * margin) / spany;
        scale = fmin(sx, sy);
        if (scale > 95.0 / 1.7) scale = 95.0 / 1.7;
        if (scale < 3.0) scale = 3.0;
    }

    m->atom_r = fmin(22.0, fmax(9.0, scale * 1.7 * 0.24));
    midx = (minx + maxx) / 2.0;
    midy = (miny + maxy) / 2.0;
    pcx = px + pw / 2.0;
    pcy = py + ph / 2.0;

    for (i = 0; i < m->n_atoms; i++)
    {
        m->sx[i] = pcx + (m->x[i] - midx) * scale;
        m->sy[i] = pcy - (m->y[i] - midy) * scale;
    }
}

static void chem_layout_all(ChemView *v, int w, int h)
{
    double top = 54.0, bottom = 46.0, avail;

    v->last_w = w;
    v->last_h = h;
    if (w < 10 || h < 10) return;
    avail = (double)h - top - bottom;
    if (avail < 40.0) avail = 40.0;

    if (v->mode == 5 && v->qmol.n_atoms > 0)
    {
        chem_layout_mol(&v->mol,  0.0,       top, w / 2.0, avail, 42.0);
        chem_layout_mol(&v->qmol, w / 2.0,  top, w / 2.0, avail, 42.0);
    }
    else
    {
        chem_layout_mol(&v->mol, 0.0, top, (double)w, avail, 58.0);
    }
}

static void chem_ensure_layout(ChemView *v)
{
    int w = gtk_widget_get_width(v->da);
    int h = gtk_widget_get_height(v->da);
    if (w <= 1 || h <= 1) return;
    if (w != v->last_w || h != v->last_h)
        chem_layout_all(v, w, h);
}

/* ═══════════════════════════════════════════════════════════
   DRAWING
   ═══════════════════════════════════════════════════════════ */

static void chem_text_centred(cairo_t *cr, double x, double y, const char *text)
{
    cairo_text_extents_t ext;
    cairo_text_extents(cr, text, &ext);
    cairo_move_to(cr, x - ext.x_bearing - ext.width / 2.0,
                      y - ext.y_bearing - ext.height / 2.0);
    cairo_show_text(cr, text);
}

static void chem_line(cairo_t *cr, double x1, double y1, double x2, double y2)
{
    cairo_move_to(cr, x1, y1);
    cairo_line_to(cr, x2, y2);
    cairo_stroke(cr);
}

static void chem_draw_bond(cairo_t *cr, double x1, double y1,
                           double x2, double y2, int order,
                           double r, double g, double b, double lw)
{
    double dx = x2 - x1, dy = y2 - y1;
    double len = hypot(dx, dy);
    double nx, ny, sep;

    if (len < 1e-6) return;
    nx = -dy / len;
    ny =  dx / len;
    sep = fmax(2.2, lw * 1.2);

    cairo_set_source_rgb(cr, r, g, b);
    cairo_set_line_width(cr, lw);

    if (order == 2)
    {
        chem_line(cr, x1 + nx * sep, y1 + ny * sep, x2 + nx * sep, y2 + ny * sep);
        chem_line(cr, x1 - nx * sep, y1 - ny * sep, x2 - nx * sep, y2 - ny * sep);
    }
    else if (order == 3)
    {
        chem_line(cr, x1, y1, x2, y2);
        chem_line(cr, x1 + nx * sep, y1 + ny * sep, x2 + nx * sep, y2 + ny * sep);
        chem_line(cr, x1 - nx * sep, y1 - ny * sep, x2 - nx * sep, y2 - ny * sep);
    }
    else if (order == 4)
    {
        const double dash[] = { 5.0, 4.0 };
        chem_line(cr, x1, y1, x2, y2);
        cairo_save(cr);
        cairo_set_dash(cr, dash, 2, 0.0);
        chem_line(cr, x1 + nx * sep, y1 + ny * sep, x2 + nx * sep, y2 + ny * sep);
        cairo_restore(cr);
    }
    else chem_line(cr, x1, y1, x2, y2);
}

static void chem_draw_atom(cairo_t *cr, const ChemMolView *m, int i,
                           int show_rank, double rank,
                           int have_halo, double hr, double hg, double hb,
                           int hovered)
{
    double x = m->sx[i], y = m->sy[i], r = m->atom_r;
    double er, eg, eb;
    char   sym[16], extra[16];
    int    k = 0;

    chem_element_color(m->z[i], &er, &eg, &eb);

    if (have_halo)
    {
        cairo_arc(cr, x, y, r + 6.0, 0, 2.0 * M_PI);
        cairo_set_source_rgba(cr, hr, hg, hb, 0.25);
        cairo_fill(cr);
        cairo_arc(cr, x, y, r + 3.0, 0, 2.0 * M_PI);
        cairo_set_source_rgb(cr, hr, hg, hb);
        cairo_set_line_width(cr, 3.0);
        cairo_stroke(cr);
    }
    if (hovered)
    {
        cairo_arc(cr, x, y, r + 5.0, 0, 2.0 * M_PI);
        cairo_set_source_rgb(cr, MX_YELLOW_R, MX_YELLOW_G, MX_YELLOW_B);
        cairo_set_line_width(cr, 2.0);
        cairo_stroke(cr);
    }

    cairo_arc(cr, x, y, r, 0, 2.0 * M_PI);
    cairo_set_source_rgb(cr, MX_CRUST_R, MX_CRUST_G, MX_CRUST_B);
    cairo_fill_preserve(cr);
    cairo_set_source_rgb(cr, er, eg, eb);
    cairo_set_line_width(cr, 2.2);
    cairo_stroke(cr);

    snprintf(sym, sizeof(sym), "%s", chem_el_symbol(m->z[i]));
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL,
                           CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, r * (strlen(sym) > 1 ? 0.82 : 1.0));
    cairo_set_source_rgb(cr, er, eg, eb);
    chem_text_centred(cr, x, y, sym);

    if (m->charge[i] != 0)
    {
        if (m->charge[i] == 1)       snprintf(extra, sizeof(extra), "+");
        else if (m->charge[i] == -1) snprintf(extra, sizeof(extra), "-");
        else if (m->charge[i] > 1)   snprintf(extra, sizeof(extra), "%d+", m->charge[i]);
        else                         snprintf(extra, sizeof(extra), "%d-", -m->charge[i]);
        cairo_set_font_size(cr, fmax(8.0, r * 0.55));
        cairo_set_source_rgb(cr, MX_YELLOW_R, MX_YELLOW_G, MX_YELLOW_B);
        cairo_move_to(cr, x + r * 0.65, y - r * 0.65);
        cairo_show_text(cr, extra);
    }
    (void)k;

    if (show_rank && rank > 0.0)
    {
        char          txt[16];
        double        br = fmax(7.0, r * 0.42);
        double        bx = x + r * 0.72, by = y - r * 0.72;
        snprintf(txt, sizeof(txt), "%d", (int)rank);
        cairo_arc(cr, bx, by, br, 0, 2.0 * M_PI);
        cairo_set_source_rgb(cr, MX_MANTLE_R, MX_MANTLE_G, MX_MANTLE_B);
        cairo_fill_preserve(cr);
        cairo_set_source_rgb(cr, MX_YELLOW_R, MX_YELLOW_G, MX_YELLOW_B);
        cairo_set_line_width(cr, 1.2);
        cairo_stroke(cr);
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL,
                               CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, br * 1.15);
        chem_text_centred(cr, bx, by, txt);
    }
}

static void chem_draw_mol(cairo_t *cr, const ChemView *v,
                          const ChemMolView *m, int is_query)
{
    int i;
    int hovered_atom = (v->hover_mol == (is_query ? 1 : 0)) ? v->hover_atom : -1;

    if (m->n_atoms <= 0) return;

    /* ── bonds ── */
    for (i = 0; i < m->n_bonds; i++)
    {
        int    a = m->ba[i], b = m->bb[i];
        double r = MX_OVERLAY1_R, g = MX_OVERLAY1_G, bl = MX_OVERLAY1_B;
        double lw = 2.0;
        int    highlighted = 0;

        if (!is_query && v->mode == 1 && m->rb && m->rb[i] > 0)
        {
            int p = (m->rb[i] - 1) % 8;
            r = chem_palette[p][0]; g = chem_palette[p][1]; bl = chem_palette[p][2];
            lw = 3.4;
        }
        else if (!is_query && v->mode == 2 && chem_is_path_bond(v, a, b))
        {
            r = MX_YELLOW_R; g = MX_YELLOW_G; bl = MX_YELLOW_B; lw = 4.2;
            highlighted = 1;
        }
        else if (!is_query && v->mode == 3 &&
                 chem_is_match_atom(v, a) && chem_is_match_atom(v, b))
        {
            r = MX_GREEN_R; g = MX_GREEN_G; bl = MX_GREEN_B; lw = 4.0;
            highlighted = 1;
        }
        else if (v->mode == 5)
        {
            int ha = chem_map_pair(v, is_query ? 1 : 0, a, NULL, NULL, NULL, NULL);
            int hb = chem_map_pair(v, is_query ? 1 : 0, b, NULL, NULL, NULL, NULL);
            if (ha && hb)
            {
                /* both atoms mapped: colour by the first atom's pair */
                chem_map_pair(v, is_query ? 1 : 0, a, NULL, &r, &g, &bl);
                lw = 3.4;
                highlighted = 1;
            }
        }

        if (!highlighted && m->bo && m->bo[i] == 4)
        {
            r = MX_SKY_R; g = MX_SKY_G; bl = MX_SKY_B;
            if (v->mode == 0) lw = 2.0;
        }

        chem_draw_bond(cr, m->sx[a], m->sy[a], m->sx[b], m->sy[b],
                       m->bo ? m->bo[i] : 1, r, g, bl, lw);
    }

    /* ── atoms ── */
    for (i = 0; i < m->n_atoms; i++)
    {
        int    have_halo = 0, show_rank = 0;
        double hr = 0.0, hg = 0.0, hb = 0.0, rank = 0.0;

        if (!is_query && v->mode == 2 && chem_is_path_atom(v, i))
        { have_halo = 1; hr = MX_YELLOW_R; hg = MX_YELLOW_G; hb = MX_YELLOW_B; }
        else if (!is_query && v->mode == 3 && chem_is_match_atom(v, i))
        { have_halo = 1; hr = MX_GREEN_R; hg = MX_GREEN_G; hb = MX_GREEN_B; }
        else if (v->mode == 5 && chem_map_pair(v, is_query ? 1 : 0, i, NULL, &hr, &hg, &hb))
        { have_halo = 1; }

        if (!is_query && v->mode == 4 && v->rank && i < v->n_rank)
        { show_rank = 1; rank = v->rank[i]; }

        chem_draw_atom(cr, m, i, show_rank, rank,
                       have_halo, hr, hg, hb, i == hovered_atom);
    }
}

static const char *chem_hint(const ChemView *v)
{
    switch (v->mode)
    {
        case 1: return "SSSR rings — each ring has its own bond colour.";
        case 2: return "Click the first atom, then the second atom, to find the shortest path.";
        case 3: return "Substructure search — matched atoms and bonds are green.";
        case 4: return "Canonical labels — the number beside each atom is its label.";
        case 5: return "Atom mapping — mapped atoms share a halo colour.";
        default: return "Molecule graph — hover an atom to read it.";
    }
}

static void chem_update_status(ChemView *v)
{
    char buf[320];

    if (v->hover_mol >= 0)
    {
        const ChemMolView *m = (v->hover_mol == 1) ? &v->qmol : &v->mol;
        if (v->hover_atom >= 0 && v->hover_atom < m->n_atoms)
        {
            int i = v->hover_atom;
            snprintf(buf, sizeof(buf), "Atom %d: %s%s%s",
                     i + 1, chem_el_symbol(m->z[i]),
                     m->arom[i] ? " (aromatic)" : "",
                     m->charge[i] > 0 ? " (+)" : m->charge[i] < 0 ? " (-)" : "");
            if (v->mode == 4 && v->hover_mol == 0 && v->rank && i < v->n_rank)
            {
                char more[64];
                snprintf(more, sizeof(more), "   canonical label %d", (int)v->rank[i]);
                strncat(buf, more, sizeof(buf) - strlen(buf) - 1);
            }
            if (v->mode == 5)
            {
                int other;
                if (chem_map_pair(v, v->hover_mol, i, &other, NULL, NULL, NULL))
                {
                    char more[80];
                    snprintf(more, sizeof(more), "   mapped to atom %d", other + 1);
                    strncat(buf, more, sizeof(buf) - strlen(buf) - 1);
                }
            }
            gtk_label_set_text(GTK_LABEL(v->status), buf);
            return;
        }
    }
    gtk_label_set_text(GTK_LABEL(v->status), chem_hint(v));
}

static void chem_on_draw(GtkDrawingArea *da, cairo_t *cr,
                         int w, int h, gpointer data)
{
    ChemView *v = (ChemView *)data;
    char      title[200];

    (void)da;
    cairo_set_source_rgb(cr, MX_GRAPH_BG_R, MX_GRAPH_BG_G, MX_GRAPH_BG_B);
    cairo_paint(cr);

    chem_layout_all(v, w, h);

    switch (v->mode)
    {
        case 1: snprintf(title, sizeof(title), "Chemistry — SSSR rings: %d",
                         v->n_rings); break;
        case 2: snprintf(title, sizeof(title), "Chemistry — shortest path (%d atoms)",
                         v->n_path); break;
        case 3: snprintf(title, sizeof(title), "Chemistry — substructure search"); break;
        case 4: snprintf(title, sizeof(title), "Chemistry — canonical labels"); break;
        case 5: snprintf(title, sizeof(title), "Chemistry — atom mapping (%d atoms)",
                         v->n_map); break;
        default: snprintf(title, sizeof(title), "Chemistry — molecule graph (%d atoms, %d bonds)",
                          v->mol.n_atoms, v->mol.n_bonds); break;
    }

    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL,
                           CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 14.0);
    cairo_set_source_rgb(cr, MX_GRAPH_TITLE_R, MX_GRAPH_TITLE_G, MX_GRAPH_TITLE_B);
    cairo_move_to(cr, 18.0, 27.0);
    cairo_show_text(cr, title);

    if (v->mode == 5 && v->qmol.n_atoms > 0)
    {
        cairo_set_source_rgb(cr, MX_GRAPH_AXIS_R, MX_GRAPH_AXIS_G, MX_GRAPH_AXIS_B);
        cairo_set_line_width(cr, 1.0);
        chem_line(cr, w / 2.0, 48.0, w / 2.0, h - 42.0);

        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL,
                               CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 11.0);
        cairo_set_source_rgb(cr, MX_SUBTEXT1_R, MX_SUBTEXT1_G, MX_SUBTEXT1_B);
        chem_text_centred(cr, w * 0.25, 44.0, "Molecule");
        chem_text_centred(cr, w * 0.75, 44.0, "Query");
    }

    chem_draw_mol(cr, v, &v->mol, 0);
    if (v->mode == 5 && v->qmol.n_atoms > 0)
        chem_draw_mol(cr, v, &v->qmol, 1);
}

/* ═══════════════════════════════════════════════════════════
   MOUSE AND PATH RE-RUN
   ═══════════════════════════════════════════════════════════ */

static int chem_hit_atom(const ChemMolView *m, double x, double y)
{
    int    i, best = -1;
    double best_d = 1e18;

    if (m->n_atoms <= 0 || !m->sx) return -1;
    for (i = 0; i < m->n_atoms; i++)
    {
        double dx = x - m->sx[i], dy = y - m->sy[i];
        double d = sqrt(dx * dx + dy * dy);
        if (d <= m->atom_r + 8.0 && d < best_d) { best_d = d; best = i; }
    }
    return best;
}

static void chem_cmd_with_path(const char *cmd, int from, int to,
                               char *out, size_t cap)
{
    char  tmp[1024];
    char *p;
    size_t pos = 0;

    g_strlcpy(tmp, cmd, sizeof(tmp));
    out[0] = '\0';
    p = tmp;
    while (*p)
    {
        char *tok;
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p) break;
        tok = p;
        while (*p && !isspace((unsigned char)*p)) p++;
        if (*p) *p++ = '\0';

        if (strncmp(tok, "from=", 5) == 0 || strncmp(tok, "to=", 3) == 0) continue;

        if (pos > 0 && pos + 1 < cap)
            out[pos++] = ' ';
        if (pos + strlen(tok) + 1 < cap)
        {
            memcpy(out + pos, tok, strlen(tok));
            pos += strlen(tok);
            out[pos] = '\0';
        }
    }
    snprintf(out + pos, cap - pos, " from=%d to=%d\n", from, to);
}

static void chem_on_motion(GtkEventControllerMotion *c,
                           double x, double y, gpointer data)
{
    ChemView *v = (ChemView *)data;
    int       hm = -1, hi = -1;

    (void)c;
    chem_ensure_layout(v);

    if (v->mode == 5 && v->qmol.n_atoms > 0)
    {
        hi = chem_hit_atom(&v->qmol, x, y);
        if (hi >= 0) hm = 1;
    }
    if (hm < 0)
    {
        hi = chem_hit_atom(&v->mol, x, y);
        if (hi >= 0) hm = 0;
    }

    if (hm != v->hover_mol || hi != v->hover_atom)
    {
        v->hover_mol  = hm;
        v->hover_atom = hi;
        chem_update_status(v);
        gtk_widget_queue_draw(v->da);
    }
}

static void chem_on_click(GtkGestureClick *g, int n_press,
                          double x, double y, gpointer data)
{
    ChemView *v = (ChemView *)data;
    AppState *st = app_state_get();
    int       hit;
    char      newcmd[1400];

    (void)g;
    if (n_press != 1 || v->mode != 2) return;
    chem_ensure_layout(v);

    hit = chem_hit_atom(&v->mol, x, y);
    if (hit < 0) return;

    if (v->pick_from < 0)
    {
        char buf[128];
        v->pick_from = hit;
        snprintf(buf, sizeof(buf), "From atom %d picked.  Now click the destination atom.", hit + 1);
        gtk_label_set_text(GTK_LABEL(v->status), buf);
        return;
    }

    chem_cmd_with_path(v->cmd, v->pick_from, hit, newcmd, sizeof(newcmd));
    v->pick_from = -1;

    if (!pipe_transact(newcmd, st->response_buf, RESPONSE_BUFSIZE) ||
        !chem_fetch_all(v))
    {
        app_status_set("Chemistry: parse did not answer the path request");
        chem_update_status(v);
        return;
    }
    g_strlcpy(v->cmd, newcmd, sizeof(v->cmd));
    g_strchomp(v->cmd);
    chem_update_status(v);
    gtk_widget_queue_draw(v->da);
}

static void chem_on_destroy(GtkWidget *w, gpointer data)
{
    ChemView *v = (ChemView *)data;
    (void)w;
    chem_free_data(v);
    g_free(v);
}

/* ═══════════════════════════════════════════════════════════
   PRINTING
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    chem_paperize_pixel
 * Input:       px (guint32*) — one RGB24 pixel, changed in place
 * Output:      void
 * Description: Flips lightness while keeping hue.  The dark screen
 *              background becomes white paper; text and bonds become
 *              dark.  Same rule the other Mathrix plots use.
 **************************************************************/
static void chem_paperize_pixel(guint32 *px)
{
    double r = ((*px >> 16) & 0xFF) / 255.0;
    double g = ((*px >>  8) & 0xFF) / 255.0;
    double b = ( *px        & 0xFF) / 255.0;
    double mx = fmax(r, fmax(g, b));
    double mn = fmin(r, fmin(g, b));
    double l  = (mx + mn) / 2.0;
    double nl = 1.0 - l;
    double k;

    if (nl >= 0.78)
    {
        *px = 0x00FFFFFF;
        return;
    }
    k = (fmin(l, 1.0 - l) > 1e-9) ? fmin(nl, 1.0 - nl) / fmin(l, 1.0 - l) : 0.0;
    r = nl + (r - l) * k;
    g = nl + (g - l) * k;
    b = nl + (b - l) * k;
    *px = ((guint32)(fmin(fmax(r, 0.0), 1.0) * 255.0 + 0.5) << 16) |
          ((guint32)(fmin(fmax(g, 0.0), 1.0) * 255.0 + 0.5) <<  8) |
           (guint32)(fmin(fmax(b, 0.0), 1.0) * 255.0 + 0.5);
}

/*************************************************************
 * Function:    chem_on_print_draw_page
 * Input:       op        — print operation (unused)
 *              ctx       — print context
 *              page_nr   — always 0
 *              data      — ChemView*
 * Output:      void — draws the molecule onto one printed page
 **************************************************************/
static void chem_on_print_draw_page(GtkPrintOperation *op,
                                    GtkPrintContext   *ctx,
                                    int                page_nr,
                                    gpointer           data)
{
    ChemView  *v = (ChemView *)data;
    cairo_t   *cr = gtk_print_context_get_cairo_context(ctx);
    double     w = gtk_print_context_get_width(ctx);
    double     h = gtk_print_context_get_height(ctx);
    const double scale = 4.0;
    int        img_w = (int)ceil(w * scale);
    int        img_h = (int)ceil(h * scale);
    cairo_surface_t *img;
    cairo_t   *icr;
    unsigned char *pixels;
    int        stride, x, y;
    int        saved_hover_mol = v->hover_mol;
    int        saved_hover_atom = v->hover_atom;

    (void)op;
    (void)page_nr;
    if (img_w <= 0 || img_h <= 0) return;

    img = cairo_image_surface_create(CAIRO_FORMAT_RGB24, img_w, img_h);
    icr = cairo_create(img);
    cairo_scale(icr, scale, scale);

    v->hover_mol  = -1;
    v->hover_atom = -1;
    chem_on_draw(NULL, icr, (int)w, (int)h, v);
    v->hover_mol  = saved_hover_mol;
    v->hover_atom = saved_hover_atom;
    cairo_destroy(icr);

    cairo_surface_flush(img);
    pixels = cairo_image_surface_get_data(img);
    stride = cairo_image_surface_get_stride(img);
    for (y = 0; y < img_h; y++)
    {
        guint32 *row = (guint32 *)(pixels + (size_t)y * stride);
        for (x = 0; x < img_w; x++) chem_paperize_pixel(&row[x]);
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

    /* the print pass changed the screen layout; put it back on next draw */
    gtk_widget_queue_draw(v->da);
}

/*************************************************************
 * Function:    chem_on_print_clicked
 * Input:       btn       — Print button
 *              data      — ChemView*
 * Output:      void
 * Description: Opens the system print dialog for one landscape page.
 *              "Print to File" gives a PDF.
 **************************************************************/
static void chem_on_print_clicked(GtkButton *btn, gpointer data)
{
    ChemView              *v = (ChemView *)data;
    GtkPrintOperation      *op;
    GtkPageSetup           *setup;
    GtkPrintOperationResult result;
    GError                 *err = NULL;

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
                     G_CALLBACK(chem_on_print_draw_page), v);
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

/* ═══════════════════════════════════════════════════════════
   PUBLIC — graph_window_open_chem
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    graph_window_open_chem
 * Input:       void
 * Output:      void
 * Description: Fetches $chem_* results and builds the interactive
 *              Chemistry Graph window.
 **************************************************************/
void graph_window_open_chem(void)
{
    AppState  *st = app_state_get();
    ChemView  *v = g_new0(ChemView, 1);
    GtkWidget *vbox, *toolbar, *lbl, *print_btn, *close_btn;
    GtkGesture *click;
    GtkEventController *motion;

    v->pick_from  = -1;
    v->hover_mol  = -1;
    v->hover_atom = -1;

    g_strlcpy(v->cmd, input_form_last_command(), sizeof(v->cmd));
    g_strchomp(v->cmd);

    if (!chem_fetch_all(v))
    {
        app_status_set("Chemistry: no molecule data — check the SMILES and run it again");
        chem_free_data(v);
        g_free(v);
        return;
    }

    v->window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(v->window), "Chemistry Graph");
    gtk_window_set_default_size(GTK_WINDOW(v->window), 1040, 780);
    gtk_window_set_transient_for(GTK_WINDOW(v->window), GTK_WINDOW(st->window));
    gtk_window_set_modal(GTK_WINDOW(v->window), FALSE);

    vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(toolbar, "graph-toolbar");
    gtk_widget_set_margin_start(toolbar, 12);
    gtk_widget_set_margin_end(toolbar, 8);
    gtk_widget_set_margin_top(toolbar, 6);
    gtk_widget_set_margin_bottom(toolbar, 6);

    lbl = gtk_label_new("Chemistry Graph");
    gtk_widget_set_hexpand(lbl, TRUE);
    gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
    gtk_widget_add_css_class(lbl, "graph-title-lbl");
    gtk_box_append(GTK_BOX(toolbar), lbl);

    print_btn = gtk_button_new_with_label("🖨 Print");
    gtk_widget_add_css_class(print_btn, "mathrix-run-btn");
    g_signal_connect(print_btn, "clicked",
                     G_CALLBACK(chem_on_print_clicked), v);
    gtk_box_append(GTK_BOX(toolbar), print_btn);

    close_btn = gtk_button_new_with_label("✕ Close");
    gtk_widget_add_css_class(close_btn, "mathrix-run-btn");
    g_signal_connect_swapped(close_btn, "clicked",
                             G_CALLBACK(gtk_window_destroy), v->window);
    gtk_box_append(GTK_BOX(toolbar), close_btn);
    gtk_box_append(GTK_BOX(vbox), toolbar);

    gtk_box_append(GTK_BOX(vbox),
                   gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));

    v->da = gtk_drawing_area_new();
    gtk_widget_set_hexpand(v->da, TRUE);
    gtk_widget_set_vexpand(v->da, TRUE);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(v->da),
                                   chem_on_draw, v, NULL);
    gtk_box_append(GTK_BOX(vbox), v->da);

    v->status = gtk_label_new(chem_hint(v));
    gtk_label_set_xalign(GTK_LABEL(v->status), 0.0f);
    gtk_widget_set_margin_start(v->status, 12);
    gtk_widget_set_margin_end(v->status, 12);
    gtk_widget_set_margin_top(v->status, 6);
    gtk_widget_set_margin_bottom(v->status, 8);
    gtk_widget_add_css_class(v->status, "graph-title-lbl");
    gtk_box_append(GTK_BOX(vbox), v->status);

    gtk_window_set_child(GTK_WINDOW(v->window), vbox);

    click = gtk_gesture_click_new();
    g_signal_connect(click, "pressed", G_CALLBACK(chem_on_click), v);
    gtk_widget_add_controller(v->da, GTK_EVENT_CONTROLLER(click));

    motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "motion", G_CALLBACK(chem_on_motion), v);
    gtk_widget_add_controller(v->da, motion);

    g_signal_connect(v->window, "destroy", G_CALLBACK(chem_on_destroy), v);
    gtk_window_present(GTK_WINDOW(v->window));
}
