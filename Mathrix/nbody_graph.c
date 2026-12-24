/* =============================================================================
 * File:         nbody_graph.c
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-23
 * Description:  Interactive solar system plot — see nbody_graph.h for what is
 *               drawn and what the mouse does.
 *
 *               Shape of the file (same genre as stepper_graph.c):
 *                 NbView             everything one window knows
 *                 nb_layout()        map on the left, time panels on the right
 *                 nb_draw()          the whole picture, one Cairo pass
 *                 graph_window_open_nbody()   fetch from parse, build
 *
 *               Playback, scrubbing, cursors, traces and the toolbar come
 *               from motor_graph.c, which turns out not to care whether the
 *               thing going round is a rotor or Neptune.  From graph.c:
 *               graph_xy_panel(), nice_range(), show_text_at() and the fetch
 *               helpers.  Colours all come from colors.h.
 *
 *               There are two sets of samples: the whole run, and (when the
 *               asteroid passes close to Earth) a finely timed flyby.  The
 *               Flyby button swaps one for the other; everything downstream
 *               just draws whichever set is current.
 * ============================================================================= */

#include "nbody_graph.h"
#include "graph.h"
#include "motor_graph.h"
#include "app_state.h"
#include "colors.h"

#include <gtk/gtk.h>
#include <cairo.h>
#include <math.h>
#include <string.h>
#include <stdio.h>

/* ═══════════════════════════════════════════════════════════
   THE BODIES — same order as nbody.c
   ═══════════════════════════════════════════════════════════ */

#define NB_AU_KM       149597870.7
#define NB_LD_AU       (384400.0 / NB_AU_KM)   /* the Moon's distance, in AU    */
#define NB_UNIX_JD     2440587.5               /* Julian Date of 1970-01-01     */
#define NB_TDB_UTC_S   69.184                  /* JPL's clock minus the wall's  */
#define NB_INFO_LEN    16                      /* entries in $nbody_info        */

#define NB_MAX         12
enum { NB_SUN = 0, NB_MERCURY, NB_VENUS, NB_EARTH, NB_MOON, NB_MARS, NB_JUPITER,
       NB_SATURN, NB_URANUS, NB_NEPTUNE, NB_PLUTO, NB_ASTEROID };

/*************************************************************
 * Struct:      NbLook
 * Description: How one body is drawn.
 **************************************************************/
typedef struct
{
    const char *name;
    double      col[3];
    double      dot;       /* radius on the map, pixels, when far away     */
    double      radiusKm;  /* its real radius, for when the zoom gets there */
    double      lap;       /* days per trip round the Sun (Moon: Earth)     */
} NbLook;

static const NbLook nb_look[NB_MAX] =
{
    { "Sun",      { MX_YELLOW_R,   MX_YELLOW_G,   MX_YELLOW_B   }, 8.0, 695700.0,     0.0 },
    { "Mercury",  { MX_OVERLAY2_R, MX_OVERLAY2_G, MX_OVERLAY2_B }, 3.0, 2439.7,      88.0 },
    { "Venus",    { MX_PEACH_R,    MX_PEACH_G,    MX_PEACH_B    }, 4.5, 6051.8,     224.7 },
    { "Earth",    { MX_BLUE_R,     MX_BLUE_G,     MX_BLUE_B     }, 4.5, 6378.1,     365.3 },
    { "Moon",     { MX_SUBTEXT1_R, MX_SUBTEXT1_G, MX_SUBTEXT1_B }, 2.5, 1737.4,      27.4 },
    { "Mars",     { MX_RED_R,      MX_RED_G,      MX_RED_B      }, 3.8, 3396.2,     687.0 },
    { "Jupiter",  { MX_MAUVE_R,    MX_MAUVE_G,    MX_MAUVE_B    }, 7.0, 71492.0,   4332.6 },
    { "Saturn",   { MX_GREEN_R,    MX_GREEN_G,    MX_GREEN_B    }, 6.0, 60268.0,  10759.0 },
    { "Uranus",   { MX_TEAL_R,     MX_TEAL_G,     MX_TEAL_B     }, 5.0, 25559.0,  30687.0 },
    { "Neptune",  { MX_SAPPHIRE_R, MX_SAPPHIRE_G, MX_SAPPHIRE_B }, 5.0, 24764.0,  60190.0 },
    { "Pluto",    { MX_OVERLAY1_R, MX_OVERLAY1_G, MX_OVERLAY1_B }, 2.5, 1188.3,   90560.0 },
    { "Asteroid", { MX_TEXT_R,     MX_TEXT_G,     MX_TEXT_B     }, 3.0, 0.0,        500.0 },
};

/* rows of $nbody_sun, $nbody_ear and $nbody_spd */
#define NB_TRACED      5
static const int nb_traced[NB_TRACED] =
    { NB_MERCURY, NB_VENUS, NB_EARTH, NB_MARS, NB_ASTEROID };

/* ═══════════════════════════════════════════════════════════
   LOOK
   ═══════════════════════════════════════════════════════════ */

#define NB_MAP_SHARE     0.56    /* map's share of the window width            */
#define NB_FAR_AU        6.0     /* time plots stop here: one planet leaving
                                    home shouldn't flatten everybody else      */
#define NB_LONG_DAYS     3653.0  /* past ten years Mercury's trace is a solid
                                    block of paint, so it is left out          */
#define NB_TRAIL_CHUNKS  8       /* fade steps along a trail                   */
#define NB_SKIP_PX       1.5     /* trail points closer than this are skipped  */
#define NB_LAP_POINTS    40.0    /* fewest points a lap is drawn with          */
#define NB_HUDDLE_PX     26.0    /* this close to the Sun, a planet goes unnamed */
#define NB_ZOOM_STEP     1.15
#define NB_MAX_TICKS     7       /* most value labels up the side of a plot    */
#define NB_SCALE_MIN     1.0e-4  /* AU from the middle of the map to its edge  */
#define NB_SCALE_MAX     300.0

/* what the View button steps through */
enum { NB_VIEW_INNER = 0, NB_VIEW_ALL, NB_VIEW_EARTH, NB_N_VIEWS };
static const char  *nb_view_label[NB_N_VIEWS] =
    { "View: inner planets", "View: all planets", "View: Earth and Moon" };
static const double nb_view_scale[NB_N_VIEWS]  = { 1.8, 38.0, 1.4 * NB_LD_AU };
static const int    nb_view_centre[NB_N_VIEWS] = { NB_SUN, NB_SUN, NB_EARTH };

/* what the Trails button steps through */
enum { NB_TRAIL_LAP = 0, NB_TRAIL_ALL, NB_TRAIL_OFF, NB_N_TRAILS };
static const char *nb_trail_label[NB_N_TRAILS] =
    { "Trails: one lap", "Trails: whole run", "Trails: off" };

/* ═══════════════════════════════════════════════════════════
   WINDOW STATE
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Struct:      NbSet
 * Description: One set of samples: the whole run, or the flyby.
 *              pos[] hold one row of n values per body, AU.
 **************************************************************/
typedef struct
{
    int     n;
    double *t;             /* days from its own start                */
    double *pos[3];        /* x, y, z                                */
    double *tr[3];         /* what the three time panels show        */
} NbSet;

/*************************************************************
 * Struct:      NbView
 * Description: Everything one N-body window owns, fetched once.
 *              mg must stay first: motor_graph.c is handed a
 *              pointer to it and the two have to be the same.
 **************************************************************/
typedef struct
{
    MgView     mg;             /* playback, panels, widgets                  */

    /* ── samples from parse ── */
    NbSet      set[2];         /* [0] whole run, [1] flyby (n = 0 if none)   */
    int        fly;            /* which set is showing                       */
    double    *ghost[3];       /* the unchanged run, NULL unless a what-if   */
    int        nGhost;         /* samples per body in it                     */
    double    *shift;          /* million km from there, one row per body    */

    /* ── results from parse ── */
    int        bodies;         /* 11, or 12 with an asteroid                 */
    double     startJD, ran;   /* start date, days run                       */
    double     flyT0;          /* when the flyby samples begin, days in      */
    double     dmin, tca, vrel;
    int        crash, crashA, crashB;
    int        what;           /* body changed, -1 = none                    */
    double     mass, speed;
    int        who;            /* moved furthest by the change               */
    double     shiftMax;

    /* ── the map ── */
    double     mapX, mapY, mapW, mapH;   /* its rectangle                    */
    int        view, trails, centre;
    double     scale;                    /* AU from middle to nearest edge   */
    double     spin, tilt;               /* radians                          */
    double     spin0, tilt0;             /* at the start of a drag           */
    gboolean   turning;

    GtkWidget *viewBtn, *flyBtn;
} NbView;

/* ═══════════════════════════════════════════════════════════
   LAYOUT
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    nb_range_rows
 * Input:       v (const NbView*), k (int) — panel number
 *              skip (int) — leave the first row (Mercury) out
 *              cap (double) — ignore anything beyond this
 * Output:      void — sets that panel's value axis
 **************************************************************/
static void nb_range_rows(NbView *v, int k, int skip, double cap)
{
    const NbSet *s    = &v->set[v->fly];
    int          rows = v->fly ? 1 : (k == 2 && v->shift) ? v->bodies
                                   : (v->bodies > NB_ASTEROID ? 5 : 4);
    GraphAxis *ay = &v->mg.pan[k].ay;
    double     hi = 0.0, lead;
    int        i;

    for (i = skip * s->n; i < rows * s->n; i++)
        if (s->tr[k][i] > hi) hi = s->tr[k][i];
    if (hi > cap)   hi = cap;
    if (hi < 1e-12) hi = 1.0;                    /* nothing moved: still draw a box */
    nice_range(0.0, hi * 1.05, &ay->lo, &ay->hi, &ay->step);

    /* three short panels in a column: up the 1-2-5 ladder until the
       labels stop standing on each other's shoulders */
    while ((ay->hi - ay->lo) / ay->step > NB_MAX_TICKS)
    {
        lead      = ay->step / pow(10.0, floor(log10(ay->step) + 1e-9));
        ay->step *= (lead > 1.5 && lead < 2.5) ? 2.5 : 2.0;
    }
}

/*************************************************************
 * Function:    nb_layout
 * Input:       v (NbView*), w, h (double) — drawing area size
 * Output:      void
 * Description: The motor windows give the time plots most of the
 *              room; here the map is the main event, so this window
 *              places its own rectangles.  The mouse handling in
 *              motor_graph.c follows them wherever they go.
 **************************************************************/
static void nb_layout(NbView *v, double w, double h)
{
    const NbSet *s   = &v->set[v->fly];
    double       top = MG_PAD_TOP + MG_TITLE_ROOM;
    double       ph  = (h - top - MG_AXIS_ROOM - MG_PAD_BOTTOM - 2.0 * MG_GAP) / MG_N_PANELS;
    int          skip = (!v->fly && s->t[s->n - 1] > NB_LONG_DAYS);
    int          k;

    v->mapX = MG_PAD_SIDE;
    v->mapY = MG_PAD_TOP;
    v->mapW = floor(w * NB_MAP_SHARE) - MG_PAD_SIDE;
    v->mapH = h - MG_PAD_TOP - MG_PAD_BOTTOM;

    for (k = 0; k < MG_N_PANELS; k++)
    {
        MgPanel *p = &v->mg.pan[k];

        p->x = v->mapX + v->mapW + MG_PAD_LEFT;
        p->w = w - p->x - MG_PAD_SIDE;
        p->y = top + k * (ph + MG_GAP);
        p->h = ph;

        /* time: exact ends of the run, nice ticks between */
        nice_range(s->t[0], s->t[s->n - 1], &p->ax.lo, &p->ax.hi, &p->ax.step);
        p->ax.lo = s->t[0];
        p->ax.hi = s->t[s->n - 1];
    }

    nb_range_rows(v, 0, skip, v->fly ? 1e30 : NB_FAR_AU);
    nb_range_rows(v, 1, skip, v->fly ? 1e30 : NB_FAR_AU);
    nb_range_rows(v, 2, skip && !v->shift, 1e30);
}

/* ═══════════════════════════════════════════════════════════
   WHERE THINGS ARE
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    nb_smooth
 * Input:       a (const double*) — evenly spaced values
 *              n (int) — how many, f (double) — position, in samples
 * Output:      double — the value there, on a smooth curve through
 *              the four nearest samples (Catmull-Rom)
 * Description: Straight lines between samples would make the Moon,
 *              on a long run, travel in hexagons.
 **************************************************************/
static double nb_smooth(const double *a, int n, double f)
{
    double p0, p1, p2, p3;
    int    i;

    if (f <= 0.0)     return a[0];
    if (f >= n - 1)   return a[n - 1];
    i  = (int)f;
    f -= i;
    p1 = a[i];
    p2 = a[i + 1];
    p0 = (i > 0)     ? a[i - 1] : 2.0 * p1 - p2;      /* carry on straight at the ends */
    p3 = (i + 2 < n) ? a[i + 2] : 2.0 * p2 - p1;
    return p1 + 0.5 * f * (p2 - p0 + f * (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3
                         + f * (3.0 * (p1 - p2) + p3 - p0)));
}

/*************************************************************
 * Function:    nb_project
 * Input:       v (const NbView*), d (const double[3]) — AU from the
 *              body the map is centred on; sx, sy (double*) — results
 * Output:      void — pixel position on the map
 * Description: Spin about the solar system's axis, then tip it back.
 *              With no tilt you are looking straight down from north,
 *              and everybody goes round anticlockwise.
 **************************************************************/
static void nb_project(const NbView *v, const double d[3], double *sx, double *sy)
{
    double px = 0.5 * fmin(v->mapW, v->mapH) / v->scale;     /* pixels per AU */
    double x  = d[0] * cos(v->spin) - d[1] * sin(v->spin);
    double y  = d[0] * sin(v->spin) + d[1] * cos(v->spin);

    *sx = v->mapX + v->mapW / 2.0 + x * px;
    *sy = v->mapY + v->mapH / 2.0 - (y * cos(v->tilt) + d[2] * sin(v->tilt)) * px;
}

/*************************************************************
 * Function:    nb_now
 * Input:       v (const NbView*)
 * Output:      double — the play moment, counted in samples
 **************************************************************/
static double nb_now(const NbView *v)
{
    return (v->mg.playT - v->set[v->fly].t[0]) / v->mg.tStep;
}

/*************************************************************
 * Function:    nb_at_xy
 * Input:       v (const NbView*), b (int) — body
 *              f (double) — when, in samples; needn't be whole
 *              ghost (int) — 1 = from the unchanged run
 *              sx, sy (double*) — results
 * Output:      void — where that body is at that moment, on the map
 **************************************************************/
static void nb_at_xy(const NbView *v, int b, double f, int ghost, double *sx, double *sy)
{
    const NbSet *s = &v->set[v->fly];
    double *const *pos = ghost ? v->ghost : s->pos;
    int    n = ghost ? v->nGhost : s->n;
    double d[3];
    int    k;

    for (k = 0; k < 3; k++)
        d[k] = nb_smooth(pos[k] + b * n, n, f) - nb_smooth(pos[k] + v->centre * n, n, f);
    nb_project(v, d, sx, sy);
}

/* ═══════════════════════════════════════════════════════════
   TEXT HELPERS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    nb_fmt_date
 * Input:       v (const NbView*), T (double) — days from the start of the run
 *              clock (int) — 1 = include the time, UTC
 *              out (char*), len (size_t)
 * Output:      void — "13 April 2029" or "13 April 2029  21:45 UTC"
 **************************************************************/
static void nb_fmt_date(const NbView *v, double T, int clock, char *out, size_t len)
{
    double     secs = (v->startJD + T - NB_UNIX_JD) * 86400.0;
    GDateTime *dt;
    char      *txt;

    if (clock) secs += 30.0 - NB_TDB_UTC_S;           /* UTC, nearest minute */
    dt  = g_date_time_new_from_unix_utc((gint64)floor(secs + 1e-3));
    txt = dt ? g_date_time_format(dt, clock ? "%-d %B %Y  %H:%M UTC" : "%-d %B %Y") : NULL;
    snprintf(out, len, "%s", txt ? txt : "");
    g_free(txt);
    if (dt) g_date_time_unref(dt);
}

/*************************************************************
 * Function:    nb_fmt_km
 * Input:       km (double), out (char*), len (size_t)
 * Output:      void — "38,012 km" or "21.5 million km"
 **************************************************************/
static void nb_fmt_km(double km, char *out, size_t len)
{
    long whole = lround(km);

    if (km >= 1.0e6)       snprintf(out, len, "%.4g million km", km / 1.0e6);
    else if (whole >= 1000) snprintf(out, len, "%ld,%03ld km", whole / 1000, whole % 1000);
    else                   snprintf(out, len, "%ld km", whole);
}

/*************************************************************
 * Function:    nb_colour
 * Input:       cr (cairo_t*), b (int) — body, alpha (double)
 * Output:      void — sets that body's colour
 **************************************************************/
static void nb_colour(cairo_t *cr, int b, double alpha)
{
    cairo_set_source_rgba(cr, nb_look[b].col[0], nb_look[b].col[1], nb_look[b].col[2], alpha);
}

/* ═══════════════════════════════════════════════════════════
   DRAWING — banner
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    nb_draw_banner
 * Input:       cr (cairo_t*), v (const NbView*), w (double)
 * Output:      void
 * Description: Title, what was run, what came of it, and what the
 *              mouse can do.
 **************************************************************/
static void nb_draw_banner(cairo_t *cr, const NbView *v, double w)
{
    char txt[320], a[64], b[64], c[64];

    /* ── title ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 14.0);
    cairo_set_source_rgb(cr, MX_GRAPH_TITLE_R, MX_GRAPH_TITLE_G, MX_GRAPH_TITLE_B);
    show_text_at(cr, w / 2.0, 22.0,
                 v->fly ? "N-Body Simulator — The Flyby" : "N-Body Simulator — Solar System", 0.5);

    /* ── line 1: the run ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11.0);
    cairo_set_source_rgb(cr, MX_GRAPH_TEXT_R, MX_GRAPH_TEXT_G, MX_GRAPH_TEXT_B);
    nb_fmt_date(v, 0.0, 0, a, sizeof(a));
    nb_fmt_date(v, v->ran, 0, b, sizeof(b));
    if (v->what >= 0)
    {
        /* mention only what was changed */
        if (v->speed == 1.0)     snprintf(c, sizeof(c), "%.4g× its mass", v->mass);
        else if (v->mass == 1.0) snprintf(c, sizeof(c), "%.4g× its speed", v->speed);
        else snprintf(c, sizeof(c), "%.4g× its mass and %.4g× its speed", v->mass, v->speed);
        snprintf(txt, sizeof(txt), "%s to %s  •  What if %s had %s?", a, b,
                 v->what == NB_SUN ? "the Sun" : v->what == NB_MOON ? "the Moon" :
                 v->what == NB_ASTEROID ? "the asteroid" : nb_look[v->what].name, c);
    }
    else
        snprintf(txt, sizeof(txt), "%s to %s  •  %d bodies, each pulling on all the others",
                 a, b, v->bodies);
    show_text_at(cr, w / 2.0, 42.0, txt, 0.5);

    /* ── line 2: the answer ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    if (v->crash)
    {
        nb_fmt_date(v, v->ran, 1, a, sizeof(a));
        cairo_set_source_rgb(cr, MX_RED_R, MX_RED_G, MX_RED_B);
        snprintf(txt, sizeof(txt), "COLLISION — %s hits %s on %s.  The run stops there",
                 nb_look[v->crashA].name, nb_look[v->crashB].name, a);
    }
    else if (v->dmin >= 0.0)
    {
        nb_fmt_km(v->dmin, b, sizeof(b));
        nb_fmt_date(v, v->tca, 1, a, sizeof(a));
        cairo_set_source_rgb(cr, MX_GREEN_R, MX_GREEN_G, MX_GREEN_B);
        snprintf(txt, sizeof(txt),
                 "The asteroid misses Earth.  Closest: %s from Earth's centre on %s, at %.2f km/s",
                 b, a, v->vrel);
    }
    else if (v->what >= 0 && v->who >= 0)
    {
        nb_fmt_km(v->shiftMax * 1e6, c, sizeof(c));
        cairo_set_source_rgb(cr, MX_PEACH_R, MX_PEACH_G, MX_PEACH_B);
        snprintf(txt, sizeof(txt), "%s ends up furthest from its real place: %s away",
                 nb_look[v->who].name, c);
    }
    else
    {
        cairo_set_source_rgb(cr, MX_GREEN_R, MX_GREEN_G, MX_GREEN_B);
        snprintf(txt, sizeof(txt), "The solar system as it really runs");
    }
    show_text_at(cr, w / 2.0, 60.0, txt, 0.5);

    /* ── line 3: what to do ── */
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_source_rgb(cr, MX_YELLOW_R, MX_YELLOW_G, MX_YELLOW_B);
    show_text_at(cr, w / 2.0, 82.0,
                 v->shift && !v->fly
                 ? "Map: scroll to zoom, drag to turn; hollow rings are the real positions.  "
                   "Plots: click or drag to jump in time."
                 : "Map: scroll to zoom, drag to turn and tilt.  "
                   "Plots: click or drag to jump to that moment, hover to read values.", 0.5);
}

/* ═══════════════════════════════════════════════════════════
   DRAWING — the map
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    nb_draw_path
 * Input:       cr (cairo_t*), v (const NbView*), b (int) — body
 *              f0, f1 (double) — from when to when, in samples
 *              a0, a1 (double) — opacity at each end
 * Output:      void
 * Description: A body's path, fading along its length.  Points that
 *              land on top of each other are skipped, so forty laps
 *              of Mercury cost no more than they look.  A body with
 *              few samples per lap gets smooth points in between.
 **************************************************************/
static void nb_draw_path(cairo_t *cr, const NbView *v, int b, double f0, double f1,
                         double a0, double a1)
{
    double lap  = nb_look[b].lap / v->mg.tStep;           /* samples per lap */
    double step = (lap > 0.0 && lap < NB_LAP_POINTS) ? lap / NB_LAP_POINTS : 1.0;
    double x, y, lx, ly, f, from, to;
    int    chunk;

    if (f1 <= f0) return;
    cairo_set_line_width(cr, 1.3);
    for (chunk = 0; chunk < NB_TRAIL_CHUNKS; chunk++)
    {
        from = f0 + (f1 - f0) *  chunk      / NB_TRAIL_CHUNKS;
        to   = f0 + (f1 - f0) * (chunk + 1) / NB_TRAIL_CHUNKS;

        nb_at_xy(v, b, from, 0, &lx, &ly);
        cairo_new_path(cr);
        cairo_move_to(cr, lx, ly);
        for (f = from + step; f < to; f += step)
        {
            nb_at_xy(v, b, f, 0, &x, &y);
            if (fabs(x - lx) + fabs(y - ly) < NB_SKIP_PX) continue;
            cairo_line_to(cr, x, y);
            lx = x;
            ly = y;
        }
        nb_at_xy(v, b, to, 0, &x, &y);                    /* always reach the end */
        cairo_line_to(cr, x, y);
        nb_colour(cr, b, a0 + (a1 - a0) * (chunk + 1.0) / NB_TRAIL_CHUNKS);
        cairo_stroke(cr);
    }
}

/*************************************************************
 * Function:    nb_draw_trails
 * Input:       cr (cairo_t*), v (const NbView*)
 * Output:      void
 * Description: Behind each body, the lap it has just done; ahead,
 *              faintly, the lap it is about to do.  "Whole run"
 *              draws everything, which is where a what-if shows
 *              orbits wandering, and where Venus seen from Earth
 *              turns out to have been drawing flowers all along.
 **************************************************************/
static void nb_draw_trails(cairo_t *cr, const NbView *v)
{
    const NbSet *s   = &v->set[v->fly];
    double       now = nb_now(v), reach, f0, f1;
    int          b;

    if (v->trails == NB_TRAIL_OFF) return;
    for (b = 0; b < v->bodies; b++)
    {
        if (b == v->centre) continue;
        /* the Moon hugs Earth's own line unless Earth is in the middle */
        if (b == NB_MOON && v->centre != NB_EARTH) continue;

        /* how far either side of now to draw.  The Sun, seen from Earth,
           goes round once a year.  The Moon stops at a year's worth: a
           century of it is just a very thick ring */
        reach = nb_look[b == NB_SUN ? NB_EARTH : b].lap / v->mg.tStep;
        if (v->trails == NB_TRAIL_ALL || v->fly)
            reach = (b == NB_MOON) ? nb_look[NB_EARTH].lap / v->mg.tStep : s->n;
        f0 = fmax(now - reach, 0.0);
        f1 = fmin(now + reach, s->n - 1.0);

        nb_draw_path(cr, v, b, now, f1, 0.22, 0.10);
        nb_draw_path(cr, v, b, f0, now, 0.10, 0.85);
    }
}

/*************************************************************
 * Function:    nb_draw_ghosts
 * Input:       cr (cairo_t*), v (const NbView*)
 * Output:      void — hollow rings where bodies would really be, with
 *              a dotted line to where the change has put them
 **************************************************************/
static void nb_draw_ghosts(cairo_t *cr, const NbView *v)
{
    const double dash[] = { 2.0, 4.0 };
    double x, y, gx, gy;
    int    b;

    if (!v->shift || v->fly) return;
    cairo_set_line_width(cr, 1.2);
    for (b = 0; b < v->bodies; b++)
    {
        if (b == v->centre || (b == NB_MOON && v->centre != NB_EARTH)) continue;
        nb_at_xy(v, b, nb_now(v), 1, &gx, &gy);
        nb_at_xy(v, b, nb_now(v), 0, &x, &y);
        if (hypot(x - gx, y - gy) < 3.0) continue;       /* still where it belongs */

        nb_colour(cr, b, 0.9);
        cairo_new_path(cr);
        cairo_arc(cr, gx, gy, nb_look[b].dot + 1.5, 0, MG_TWO_PI);
        cairo_stroke(cr);

        cairo_save(cr);
        cairo_set_dash(cr, dash, 2, 0);
        nb_colour(cr, b, 0.45);
        cairo_move_to(cr, gx, gy);
        cairo_line_to(cr, x, y);
        cairo_stroke(cr);
        cairo_restore(cr);
    }
}

/*************************************************************
 * Function:    nb_draw_bodies
 * Input:       cr (cairo_t*), v (const NbView*)
 * Output:      void
 * Description: A dot and a name for each.  Dots are far bigger than
 *              life — to scale, every planet would be a pixel or
 *              less — until you zoom in far enough that the real size
 *              is the bigger one, and then that is what you see.
 **************************************************************/
static void nb_draw_bodies(cairo_t *cr, const NbView *v)
{
    double px = 0.5 * fmin(v->mapW, v->mapH) / v->scale;     /* pixels per AU */
    double x, y, ex, ey, sx, sy, r;
    int    b;

    nb_at_xy(v, NB_EARTH, nb_now(v), 0, &ex, &ey);
    nb_at_xy(v, NB_SUN,   nb_now(v), 0, &sx, &sy);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.0);
    for (b = 0; b < v->bodies; b++)
    {
        nb_at_xy(v, b, nb_now(v), 0, &x, &y);

        /* from out here the Moon is just a smudge on Earth */
        if (b == NB_MOON && hypot(x - ex, y - ey) < 9.0) continue;

        r = fmax(nb_look[b].dot, nb_look[b].radiusKm / NB_AU_KM * px);

        /* the Sun gets a glow; it has earned it */
        if (b == NB_SUN)
        {
            cairo_pattern_t *glow = cairo_pattern_create_radial(x, y, r * 0.5, x, y, r * 2.6);

            cairo_pattern_add_color_stop_rgba(glow, 0.0, MX_YELLOW_R, MX_YELLOW_G, MX_YELLOW_B, 0.55);
            cairo_pattern_add_color_stop_rgba(glow, 1.0, MX_YELLOW_R, MX_YELLOW_G, MX_YELLOW_B, 0.0);
            cairo_new_path(cr);
            cairo_arc(cr, x, y, r * 2.6, 0, MG_TWO_PI);
            cairo_set_source(cr, glow);
            cairo_fill(cr);
            cairo_pattern_destroy(glow);
        }

        nb_colour(cr, b, 1.0);
        cairo_new_path(cr);
        cairo_arc(cr, x, y, r, 0, MG_TWO_PI);
        cairo_fill(cr);

        /* the asteroid also gets a ring, being the one you came to see */
        if (b == NB_ASTEROID)
        {
            cairo_set_line_width(cr, 1.2);
            cairo_new_path(cr);
            cairo_arc(cr, x, y, r + 3.5, 0, MG_TWO_PI);
            cairo_stroke(cr);
        }

        /* zoomed right out, the inner planets are a huddle round the Sun;
           five names on one spot help nobody */
        if (b != NB_SUN && hypot(x - sx, y - sy) < NB_HUDDLE_PX) continue;

        /* names: the asteroid's goes below, so the two stay readable
           when it comes to call on somebody else */
        show_text_at(cr, x + r + 5.0, y + (b == NB_ASTEROID ? 14.0 : -4.0),
                     nb_look[b].name, 0.0);
    }
}

/*************************************************************
 * Function:    nb_draw_scale_bar
 * Input:       cr (cairo_t*), v (const NbView*)
 * Output:      void — a ruler in the map's bottom corner, AU when
 *              zoomed out and km when zoomed in
 **************************************************************/
static void nb_draw_scale_bar(cairo_t *cr, const NbView *v)
{
    double px   = 0.5 * fmin(v->mapW, v->mapH) / v->scale;   /* pixels per AU */
    int    inKm = (v->scale < 0.05);
    double unit = inKm ? 1.0 / NB_AU_KM : 1.0;               /* AU per unit   */
    double want = 120.0 / px / unit;                         /* about 120 px  */
    double mag  = pow(10.0, floor(log10(want)));
    double len  = (want / mag >= 5.0) ? 5.0 * mag : (want / mag >= 2.0) ? 2.0 * mag : mag;
    double x    = v->mapX + 14.0, y = v->mapY + v->mapH - 14.0;
    double wide = len * unit * px;
    char   txt[48];

    if (inKm) nb_fmt_km(len, txt, sizeof(txt));
    else      snprintf(txt, sizeof(txt), "%g AU", len);

    cairo_set_source_rgb(cr, MX_SUBTEXT0_R, MX_SUBTEXT0_G, MX_SUBTEXT0_B);
    cairo_set_line_width(cr, 1.4);
    cairo_move_to(cr, x, y - 5.0);
    cairo_line_to(cr, x, y);
    cairo_line_to(cr, x + wide, y);
    cairo_line_to(cr, x + wide, y - 5.0);
    cairo_stroke(cr);
    cairo_set_font_size(cr, 10.0);
    show_text_at(cr, x + wide / 2.0, y - 6.0, txt, 0.5);
}

/*************************************************************
 * Function:    nb_draw_readout
 * Input:       cr (cairo_t*), v (const NbView*)
 * Output:      void — the date and the numbers that matter at this
 *              moment, in the map's top corner
 **************************************************************/
static void nb_draw_readout(cairo_t *cr, const NbView *v)
{
    const NbSet *s = &v->set[v->fly];
    double T = v->mg.playT, x = v->mapX + 12.0, y = v->mapY + 24.0;
    char   txt[128], a[48];

    /* ── the date, large ── */
    nb_fmt_date(v, v->fly ? v->flyT0 + T : T, v->fly, txt, sizeof(txt));
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 15.0);
    cairo_set_source_rgb(cr, MX_TEXT_R, MX_TEXT_G, MX_TEXT_B);
    show_text_at(cr, x, y, txt, 0.0);

    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11.0);
    cairo_set_source_rgb(cr, MX_SUBTEXT1_R, MX_SUBTEXT1_G, MX_SUBTEXT1_B);

    /* ── the asteroid: how far, how fast ── */
    if (v->bodies > NB_ASTEROID)
    {
        double km = v->fly ? mg_at(&v->mg, s->tr[0], T) * 384400.0
                           : mg_at(&v->mg, s->tr[1] + 4 * s->n, T) * NB_AU_KM;

        nb_fmt_km(km, a, sizeof(a));
        snprintf(txt, sizeof(txt), "Asteroid to Earth: %s", a);
        show_text_at(cr, x, y += 18.0, txt, 0.0);
        if (v->fly)
        {
            nb_fmt_km(mg_at(&v->mg, s->tr[1], T) * 384400.0, a, sizeof(a));
            snprintf(txt, sizeof(txt), "Asteroid to Moon: %s", a);
            show_text_at(cr, x, y += 16.0, txt, 0.0);
            snprintf(txt, sizeof(txt), "Speed past Earth: %.2f km/s", mg_at(&v->mg, s->tr[2], T));
            show_text_at(cr, x, y += 16.0, txt, 0.0);
        }
    }

    /* ── a what-if: how far off course Earth is ── */
    if (v->shift && !v->fly)
    {
        nb_fmt_km(mg_at(&v->mg, v->shift + NB_EARTH * s->n, T) * 1e6, a, sizeof(a));
        snprintf(txt, sizeof(txt), "Earth is %s from its real place", a);
        show_text_at(cr, x, y += 18.0, txt, 0.0);
    }
}

/*************************************************************
 * Function:    nb_draw_map
 * Input:       cr (cairo_t*), v (const NbView*)
 * Output:      void — the map, clipped to its own rectangle
 **************************************************************/
static void nb_draw_map(cairo_t *cr, const NbView *v)
{
    cairo_save(cr);
    cairo_rectangle(cr, v->mapX, v->mapY, v->mapW, v->mapH);
    cairo_clip_preserve(cr);
    cairo_set_source_rgb(cr, MX_CRUST_R, MX_CRUST_G, MX_CRUST_B);   /* space is dark */
    cairo_fill(cr);

    nb_draw_trails(cr, v);
    nb_draw_ghosts(cr, v);
    nb_draw_bodies(cr, v);
    nb_draw_scale_bar(cr, v);
    nb_draw_readout(cr, v);
    cairo_restore(cr);

    cairo_set_source_rgb(cr, MX_GRAPH_AXIS_R, MX_GRAPH_AXIS_G, MX_GRAPH_AXIS_B);
    cairo_set_line_width(cr, 1.0);
    cairo_rectangle(cr, v->mapX, v->mapY, v->mapW, v->mapH);
    cairo_stroke(cr);
}

/* ═══════════════════════════════════════════════════════════
   DRAWING — the time plots
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    nb_draw_panel
 * Input:       cr (cairo_t*), v (const NbView*), k (int) — panel
 *              title, unit (const char*) — heading, value axis label
 *              body (const int*) — who each line belongs to
 *              row (const int*) — which row of tr[k] it is
 *              n (int) — how many lines
 * Output:      void — one time plot, its lines and its colour key,
 *              and the values under the mouse
 **************************************************************/
static void nb_draw_panel(cairo_t *cr, const NbView *v, int k,
                          const char *title, const char *unit,
                          const int *body, const int *row, int n)
{
    const NbSet   *s = &v->set[v->fly];
    const MgPanel *p = &v->mg.pan[k];
    const char    *leg[NB_MAX];
    double         col[NB_MAX][3];
    char           tag[160];
    size_t         used = 0;
    double         val;
    int            i;

    /* the shared panel draws box, grid and ticks.  It would also draw a
       curve, but in its own colour, so it gets one lonely point */
    graph_xy_panel(cr, p->x, p->y, p->w, p->h, "", k < MG_N_PANELS - 1 ? "" :
                   v->fly ? "Days into the flyby" : "Days from the start",
                   unit, s->t, s->tr[k] + (size_t)row[0] * s->n, 1,
                   NULL, NULL, 0, NAN, p->ax, p->ay);
    for (i = 0; i < n; i++)
    {
        const double *c = nb_look[body[i]].col;

        mg_trace(cr, &v->mg, p, s->tr[k] + (size_t)row[i] * s->n, c[0], c[1], c[2],
                 body[i] == NB_ASTEROID ? 2.2 : 1.5, 0);
        leg[i] = nb_look[body[i]].name;
        memcpy(col[i], c, sizeof(col[i]));
    }
    mg_panel_title(cr, p, title, leg, (const double (*)[3])col, n);

    /* ── hover: every line's value at that moment ── */
    if (v->mg.hoverT < 0.0) return;
    tag[0] = '\0';
    for (i = 0; i < n && used < sizeof(tag) - 1; i++)
    {
        val   = mg_at(&v->mg, s->tr[k] + (size_t)row[i] * s->n, v->mg.hoverT);
        used += snprintf(tag + used, sizeof(tag) - used,
                         val < 0.01 ? "%s%.3s <0.01" : "%s%.3s %.3g",
                         i ? "  " : "", nb_look[body[i]].name, val);
    }
    mg_hover_tag(cr, p, v->mg.hoverT, tag);
}

/*************************************************************
 * Function:    nb_draw_panels
 * Input:       cr (cairo_t*), v (const NbView*)
 * Output:      void — decides who appears on which plot
 **************************************************************/
static void nb_draw_panels(cairo_t *cr, const NbView *v)
{
    const NbSet *s    = &v->set[v->fly];
    int          skip = (s->t[s->n - 1] > NB_LONG_DAYS);
    int          rows = (v->bodies > NB_ASTEROID) ? NB_TRACED : NB_TRACED - 1;
    int          body[NB_MAX], row[NB_MAX], n, i;

    if (v->fly)
    {
        /* the flyby is about one body, so each plot has one line */
        body[0] = NB_ASTEROID;
        row[0]  = 0;
        nb_draw_panel(cr, v, 0, "Distance from Earth", "Moon distances", body, row, 1);
        nb_draw_panel(cr, v, 1, "Distance from the Moon", "Moon distances", body, row, 1);
        nb_draw_panel(cr, v, 2, "Speed past Earth", "km/s", body, row, 1);
        mg_draw_cursors(cr, &v->mg);
        return;
    }

    /* ── distance from the Sun ── */
    for (i = skip, n = 0; i < rows; i++, n++) { body[n] = nb_traced[i]; row[n] = i; }
    nb_draw_panel(cr, v, 0, "Distance from the Sun", "AU", body, row, n);
    if (!v->shift)
        nb_draw_panel(cr, v, 2, "Speed", "km/s", body, row, n);

    /* ── distance from Earth: the neighbours, not Earth itself ── */
    for (i = 1, n = 0; i < rows; i++)
        if (nb_traced[i] != NB_EARTH) { body[n] = nb_traced[i]; row[n++] = i; }
    nb_draw_panel(cr, v, 1, "Distance from Earth", "AU", body, row, n);

    /* mark the asteroid's closest call */
    if (v->dmin >= 0.0)
    {
        cairo_set_source_rgb(cr, MX_YELLOW_R, MX_YELLOW_G, MX_YELLOW_B);
        cairo_new_path(cr);
        cairo_arc(cr, mg_px(&v->mg.pan[1], v->tca),
                  mg_py(&v->mg.pan[1], v->dmin / NB_AU_KM), GRAPH_DOT_RADIUS, 0, MG_TWO_PI);
        cairo_fill(cr);
    }

    /* ── what-if: how far everyone moved.  $nbody_shift has a row per
          body; show the inner four, the culprit and the asteroid ── */
    if (v->shift)
    {
        for (i = 0, n = 0; i < rows; i++) { body[n] = nb_traced[i]; row[n++] = nb_traced[i]; }
        if (v->what > NB_MARS && v->what != NB_ASTEROID)
        {
            body[n]  = v->what;
            row[n++] = v->what;
        }
        nb_draw_panel(cr, v, 2, "Moved from real place", "million km", body, row, n);
    }
    mg_draw_cursors(cr, &v->mg);
}

/*************************************************************
 * Function:    nb_draw
 * Input:       cr (cairo_t*), w, h (int) — area size, v (NbView*)
 * Output:      void
 * Description: The whole picture; also refreshes the layout the
 *              mouse handlers use.
 **************************************************************/
static void nb_draw(cairo_t *cr, int w, int h, NbView *v)
{
    cairo_set_source_rgb(cr, MX_GRAPH_BG_R, MX_GRAPH_BG_G, MX_GRAPH_BG_B);
    cairo_paint(cr);

    nb_layout(v, w, h);
    nb_draw_banner(cr, v, w);
    if (v->mg.pan[0].w < 160 || v->mg.pan[0].h < 50)
        return;                              /* window dragged too small to be useful */

    nb_draw_map(cr, v);
    nb_draw_panels(cr, v);
}

/* ═══════════════════════════════════════════════════════════
   EVENT HANDLERS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    nb_on_draw
 * Description: GtkDrawingArea draw function — hands over to nb_draw.
 **************************************************************/
static void nb_on_draw(GtkDrawingArea *da, cairo_t *cr, int w, int h, gpointer data)
{
    (void)da;
    nb_draw(cr, w, h, (NbView *)data);
}

/*************************************************************
 * Function:    nb_set_view
 * Input:       v (NbView*), view (int) — NB_VIEW_*
 * Output:      void — centres and zooms the map, labels the button
 **************************************************************/
static void nb_set_view(NbView *v, int view)
{
    v->view   = view;
    v->centre = nb_view_centre[view];
    v->scale  = nb_view_scale[view];

    /* the flyby has to fit the asteroid's path in, however wide it passed */
    if (v->fly && view == NB_VIEW_EARTH)
        v->scale = fmax(v->scale, 1.5 * v->dmin / NB_AU_KM);
    if (v->viewBtn) gtk_button_set_label(GTK_BUTTON(v->viewBtn), nb_view_label[view]);
}

/*************************************************************
 * Function:    nb_use_set
 * Input:       v (NbView*), fly (int) — 0 = whole run, 1 = flyby
 * Output:      void
 * Description: Points the shared playback at the other set of
 *              samples and starts it from the top.
 **************************************************************/
static void nb_use_set(NbView *v, int fly)
{
    NbSet *s = &v->set[fly];

    v->fly       = fly;
    v->mg.t      = s->t;
    v->mg.n      = s->n;
    v->mg.tStep  = (s->t[s->n - 1] - s->t[0]) / (s->n - 1);
    v->mg.playT  = s->t[0];
    v->mg.hoverT = -1.0;
}

/*************************************************************
 * Function:    nb_on_view_clicked
 * Description: Inner planets → all planets → Earth and Moon.
 **************************************************************/
static void nb_on_view_clicked(GtkButton *btn, gpointer data)
{
    NbView *v = (NbView *)data;

    (void)btn;
    nb_set_view(v, (v->view + 1) % NB_N_VIEWS);
    gtk_widget_queue_draw(v->mg.da);
}

/*************************************************************
 * Function:    nb_on_trails_clicked
 * Description: One lap → whole run → off.
 **************************************************************/
static void nb_on_trails_clicked(GtkButton *btn, gpointer data)
{
    NbView *v = (NbView *)data;

    v->trails = (v->trails + 1) % NB_N_TRAILS;
    gtk_button_set_label(btn, nb_trail_label[v->trails]);
    gtk_widget_queue_draw(v->mg.da);
}

/*************************************************************
 * Function:    nb_on_flyby_toggled
 * Description: Into the slow-motion flyby, or back to the whole run.
 **************************************************************/
static void nb_on_flyby_toggled(GtkToggleButton *btn, gpointer data)
{
    NbView *v = (NbView *)data;

    nb_use_set(v, gtk_toggle_button_get_active(btn) ? 1 : 0);
    nb_set_view(v, v->fly ? NB_VIEW_EARTH : NB_VIEW_INNER);
    gtk_button_set_label(GTK_BUTTON(btn), v->fly ? "Back to whole run" : "Show flyby");
    gtk_widget_queue_draw(v->mg.da);
}

/*************************************************************
 * Function:    nb_on_scroll
 * Description: Wheel: zoom about the middle of the map.
 **************************************************************/
static gboolean nb_on_scroll(GtkEventControllerScroll *ctl, double dx, double dy, gpointer data)
{
    NbView *v = (NbView *)data;

    (void)ctl;
    (void)dx;
    v->scale *= pow(NB_ZOOM_STEP, dy);
    if (v->scale < NB_SCALE_MIN) v->scale = NB_SCALE_MIN;
    if (v->scale > NB_SCALE_MAX) v->scale = NB_SCALE_MAX;
    gtk_widget_queue_draw(v->mg.da);
    return TRUE;
}

/*************************************************************
 * Function:    nb_on_turn_begin / _update / _end
 * Description: Drag on the map: sideways spins it, up and down tips
 *              it, from straight overhead to edge-on.  Drags that
 *              start on a time plot belong to motor_graph.c.
 **************************************************************/
static void nb_on_turn_begin(GtkGestureDrag *g, double x, double y, gpointer data)
{
    NbView *v = (NbView *)data;

    (void)g;
    v->turning = (x >= v->mapX && x <= v->mapX + v->mapW &&
                  y >= v->mapY && y <= v->mapY + v->mapH);
    v->spin0   = v->spin;
    v->tilt0   = v->tilt;
}

static void nb_on_turn_update(GtkGestureDrag *g, double offX, double offY, gpointer data)
{
    NbView *v = (NbView *)data;

    (void)g;
    if (!v->turning) return;
    v->spin = v->spin0 + offX * 0.008;
    v->tilt = v->tilt0 - offY * 0.006;
    if (v->tilt < 0.0)        v->tilt = 0.0;
    if (v->tilt > M_PI / 2.0) v->tilt = M_PI / 2.0;
    gtk_widget_queue_draw(v->mg.da);
}

static void nb_on_turn_end(GtkGestureDrag *g, double offX, double offY, gpointer data)
{
    (void)g;
    (void)offX;
    (void)offY;
    ((NbView *)data)->turning = FALSE;
}

/*************************************************************
 * Function:    nb_view_free
 * Input:       v (NbView*) — NULL is fine
 * Output:      void
 **************************************************************/
static void nb_view_free(NbView *v)
{
    int i, k;

    if (!v) return;
    for (i = 0; i < 2; i++)
    {
        g_free(v->set[i].t);
        for (k = 0; k < 3; k++)
        {
            g_free(v->set[i].pos[k]);
            /* in a what-if the third panel borrows shift; free it once */
            if (v->set[i].tr[k] != v->shift) g_free(v->set[i].tr[k]);
        }
    }
    for (k = 0; k < 3; k++) g_free(v->ghost[k]);
    g_free(v->shift);
    g_free(v);
}

/*************************************************************
 * Function:    nb_on_destroy
 * Description: Window closed: stop the animation, free everything.
 **************************************************************/
static void nb_on_destroy(GtkWidget *w, gpointer data)
{
    NbView *v = (NbView *)data;

    (void)w;
    mg_stop(&v->mg);
    nb_view_free(v);
}

/* ═══════════════════════════════════════════════════════════
   FETCHING
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    nb_fetch
 * Input:       name (const char*) — parse variable, no '$'
 *              want (int) — how many values it must have
 * Output:      double* — g_free() it; NULL if missing or the wrong size
 **************************************************************/
static double *nb_fetch(const char *name, int want)
{
    int     n   = 0;
    double *arr = graph_fetch_vector(name, &n);

    if (arr && n != want) { g_free(arr); arr = NULL; }
    return arr;
}

/*************************************************************
 * Function:    nb_fetch_set
 * Input:       s (NbSet*) — filled in
 *              t (const char*) — time variable
 *              pos (const char*[3]), tr (const char*[3]) — the rest
 *              bodies, rows (int) — rows in pos and in tr
 * Output:      int — 1 if everything arrived in the right size
 * Description: tr[2] may be NULL, meaning the caller has it covered.
 **************************************************************/
static int nb_fetch_set(NbSet *s, const char *t, const char *const pos[3],
                        const char *const tr[3], int bodies, int rows)
{
    int k;

    s->t = graph_fetch_vector(t, &s->n);
    if (!s->t || s->n < 2) return 0;
    for (k = 0; k < 3; k++)
    {
        s->pos[k] = nb_fetch(pos[k], bodies * s->n);
        if (!s->pos[k]) return 0;
        if (!tr[k]) continue;
        s->tr[k] = nb_fetch(tr[k], rows * s->n);
        if (!s->tr[k]) return 0;
    }
    return 1;
}

/* ═══════════════════════════════════════════════════════════
   PUBLIC — graph_window_open_nbody
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    graph_window_open_nbody
 * Input:       void — reads the $nbody_* results from parse
 * Output:      void
 * Description: Fetches the run once, checks that it all agrees on
 *              length, and builds the window.
 **************************************************************/
void graph_window_open_nbody(void)
{
    static const char *const pos0[3] = { "nbody_x",  "nbody_y",  "nbody_z"  };
    static const char *const posG[3] = { "nbody_rx", "nbody_ry", "nbody_rz" };
    static const char *const pos1[3] = { "nfly_x",   "nfly_y",   "nfly_z"   };
    static const char *const tr1[3]  = { "nfly_ear", "nfly_moon", "nfly_rel" };
    const char  *tr0[3] = { "nbody_sun", "nbody_ear", "nbody_spd" };
    NbView      *v;
    double      *info;
    GtkWidget   *bar, *btn;
    GtkEventController *scroll;
    GtkGesture  *turn;
    int          ok, hasFly, n, k;

    /* ── the summary says what else to ask for ── */
    info = nb_fetch("nbody_info", NB_INFO_LEN);
    if (!info)
    {
        app_status_set("Nothing to plot — the output on the right says what to change");
        return;
    }
    v = g_new0(NbView, 1);
    v->startJD  = info[0];
    v->ran      = info[2];
    v->bodies   = (int)info[3];
    v->dmin     = info[4];
    v->tca      = info[5];
    v->vrel     = info[6];
    v->crash    = info[7] > 0.5;
    v->crashA   = (int)info[8];
    v->crashB   = (int)info[9];
    v->what     = (int)info[10];
    v->mass     = info[11];
    v->speed    = info[12];
    hasFly      = info[13] > 0.5;
    v->who      = (int)info[14];
    v->shiftMax = info[15];
    g_free(info);

    /* ── the whole run.  In a what-if the third plot is the shift, so
          the speeds needn't make the trip ── */
    if (v->what >= 0) tr0[2] = NULL;
    ok = nb_fetch_set(&v->set[0], "nbody_t", pos0, tr0, v->bodies,
                      v->bodies > NB_ASTEROID ? NB_TRACED : NB_TRACED - 1);

    /* ── the unchanged run, for the hollow rings ── */
    if (ok && v->what >= 0)
    {
        v->shift        = nb_fetch("nbody_shift", v->bodies * v->set[0].n);
        v->set[0].tr[2] = v->shift;
        ok = (v->shift != NULL);
        for (k = 0; k < 3 && ok; k++)
        {
            v->ghost[k] = graph_fetch_vector(posG[k], &n);
            if (k == 0) v->nGhost = n / v->bodies;
            ok = (v->ghost[k] && v->nGhost > 0 && n == v->nGhost * v->bodies);
        }
    }
    if (!ok)
    {
        app_status_set("N-body results are incomplete — run the N-Body Simulator again");
        nb_view_free(v);
        return;
    }

    /* ── the flyby is a bonus: if it doesn't arrive, carry on without ── */
    if (hasFly)
        hasFly = nb_fetch_set(&v->set[1], "nfly_t", pos1, tr1, v->bodies, 1);
    if (hasFly)
    {
        /* count its days from its own beginning: "day 3" makes a better
           axis than "day 1039.906" */
        v->flyT0 = v->set[1].t[0];
        for (k = 0; k < v->set[1].n; k++) v->set[1].t[k] -= v->flyT0;
    }

    /* ── start on whatever the run is about ── */
    nb_use_set(v, 0);
    nb_set_view(v, v->what == NB_MOON ? NB_VIEW_EARTH :
                   (v->what > NB_MARS && v->what != NB_ASTEROID && v->dmin < 0.0)
                   ? NB_VIEW_ALL : NB_VIEW_INNER);

    /* ── window: the shared frame plus this window's own buttons ── */
    bar = mg_window_begin(&v->mg, "N-Body Simulator", 1280, 820);
    if (hasFly)
    {
        v->flyBtn = mg_toolbar_button(bar, gtk_toggle_button_new_with_label("Show flyby"),
                                      "mathrix-plot-btn",
                                      "The asteroid's pass of Earth, close up and in slow motion");
        g_signal_connect(v->flyBtn, "toggled", G_CALLBACK(nb_on_flyby_toggled), v);
    }
    v->viewBtn = mg_toolbar_button(bar, gtk_button_new_with_label(nb_view_label[v->view]),
                                   "mathrix-run-btn", "What the map is centred on");
    g_signal_connect(v->viewBtn, "clicked", G_CALLBACK(nb_on_view_clicked), v);
    btn = mg_toolbar_button(bar, gtk_button_new_with_label(nb_trail_label[v->trails]),
                            "mathrix-run-btn", "How much of each path to draw");
    g_signal_connect(btn, "clicked", G_CALLBACK(nb_on_trails_clicked), v);

    mg_window_finish(&v->mg, nb_on_draw, v, G_CALLBACK(nb_on_destroy),
                     "Graph: N-Body Simulator — scroll the map to zoom, drag it to turn");

    /* ── the map listens too: wheel to zoom, drag to turn ── */
    scroll = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
    g_signal_connect(scroll, "scroll", G_CALLBACK(nb_on_scroll), v);
    gtk_widget_add_controller(v->mg.da, scroll);

    turn = gtk_gesture_drag_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(turn), GDK_BUTTON_PRIMARY);
    g_signal_connect(turn, "drag-begin",  G_CALLBACK(nb_on_turn_begin),  v);
    g_signal_connect(turn, "drag-update", G_CALLBACK(nb_on_turn_update), v);
    g_signal_connect(turn, "drag-end",    G_CALLBACK(nb_on_turn_end),    v);
    gtk_widget_add_controller(v->mg.da, GTK_EVENT_CONTROLLER(turn));
}
