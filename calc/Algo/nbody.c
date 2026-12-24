/* =============================================================================
 * File:         nbody.c
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-23
 * Description:  N-body solar system simulator.  See nbody.h for the command and
 *               the variables it stores.
 *
 *               Method
 *                 1. The Sun, planets, Moon and Pluto start from one built-in
 *                    table of positions and velocities (NASA/JPL ephemeris
 *                    DE421) and are integrated to whatever date is asked for.
 *                 2. An asteroid, if given, is dropped in at its own epoch
 *                    from its orbital elements, then everything moves to the
 *                    start date together.  It weighs nothing: it feels
 *                    everybody and nobody feels it.
 *                 3. Every pair attracts by Newton's law, plus the Sun's
 *                    first-order general relativity term — the one that
 *                    explains Mercury, and that is worth about 80 km on
 *                    Apophis in 2029.
 *                 4. Dormand-Prince 5(4) Runge-Kutta, which measures its own
 *                    error every step and picks the step size to suit: hours
 *                    in open space, seconds while skimming a planet.
 *
 *               Limits
 *                 - Bodies are points.  Earth's equatorial bulge and tides are
 *                   left out, so the Moon drifts: about 700 km by 2000 or
 *                   2050, 3,700 km by 1900.  Planets stay within 50 km from
 *                   2000 to 2050.
 *                 - No sunlight pressure or Yarkovsky push on asteroids, and
 *                   no pull from other asteroids.
 *                 - A close flyby multiplies every small error that came
 *                   before it.  The report says so when it happens.
 * ============================================================================= */

#include "nbody.h"
#include "asteroid.h"
#include "matrix.h"

/* ═══════════════════════════════════════════════════════════
   CONSTANTS
   ═══════════════════════════════════════════════════════════ */

#define NB_AU_KM        149597870.7      /* astronomical unit, km                 */
#define NB_LD_KM        384400.0         /* mean lunar distance, km               */
#define NB_DAY_S        86400.0          /* seconds per day                       */
#define NB_YEAR_D       365.25           /* days per year                         */
#define NB_C_KMS        299792.458       /* speed of light, km/s                  */
#define NB_D2R          (M_PI / 180.0)
#define NB_TDB_UTC_D    (69.184 / NB_DAY_S)   /* JPL's clock runs this far ahead
                                                 of UTC; good to seconds for
                                                 dates around now             */

#define NB_TABLE_JD     2461200.5        /* date of the built-in table: 2026-06-09 */
#define NB_JD_MIN       2415020.5        /* 1900-01-01                             */
#define NB_JD_MAX       2488069.5        /* 2100-01-01                             */
#define NB_MAX_YEARS    100.0

#define NB_PLANETS      11               /* bodies in the table                    */
#define NB_MAX          12               /* those plus the asteroid                */
#define NB_DIM          (6 * NB_MAX)     /* x y z vx vy vz for each                */

#define NB_TOL_KM       1.0e-4           /* position error allowed per step, km    */
#define NB_TOL_KMS      1.0e-11          /* velocity error allowed per step, km/s  */
#define NB_MAX_STEPS    20000000L        /* give up past this many                 */

#define NB_SAMPLE_D     0.5              /* preferred spacing of the samples, days */
#define NB_SAMPLE_MIN   1000             /* never fewer than this                  */
#define NB_SAMPLE_MAX   4000             /* nor more, until ...                    */
#define NB_SAMPLE_WIDE  4.6              /* ... spacing passes this, days: any
                                            wider and the Moon laps the sampling   */
#define NB_CLOSE_KM     (0.05 * NB_AU_KM)  /* approaches closer than this are listed */
#define NB_WARN_KM      1.5e6            /* closer than this and the future blurs  */
#define NB_MAX_EVENTS   200
#define NB_LIST_EVENTS  20               /* most approaches printed                */

#define NB_FLY_HALF_D   3.0              /* the flyby look covers +/- this, days   */
#define NB_FLY_N        1201             /* samples in it                          */

#define NB_INFO_LEN     16               /* entries in $nbody_info                 */

/* body numbers, in table order */
enum { NB_SUN = 0, NB_MERCURY, NB_VENUS, NB_EARTH, NB_MOON, NB_MARS, NB_JUPITER,
       NB_SATURN, NB_URANUS, NB_NEPTUNE, NB_PLUTO, NB_ASTEROID };

/* what nb_advance() came back with */
enum { NB_OK = 0, NB_CRASH, NB_TOO_LONG };

/* ═══════════════════════════════════════════════════════════
   THE SOLAR SYSTEM
   ═══════════════════════════════════════════════════════════ */

static const char *nb_name[NB_MAX] =
{
    "Sun", "Mercury", "Venus", "Earth", "Moon", "Mars", "Jupiter",
    "Saturn", "Uranus", "Neptune", "Pluto", "Asteroid"
};

/* what the user types after body= */
static const char *nb_key[NB_MAX] =
{
    "sun", "mercury", "venus", "earth", "moon", "mars", "jupiter",
    "saturn", "uranus", "neptune", "pluto", "asteroid"
};

/* G times mass, km^3/s^2 (DE421).  Jupiter outward include their moons. */
static const double nb_gm[NB_MAX] =
{
    132712440040.944, 22032.090, 324858.592, 398600.436233, 4902.800076,
    42828.375214, 126712764.8, 37940585.2, 5794548.6, 6836535.0, 977.0, 0.0
};

/* radii, km, for spotting collisions.  Earth's 6378 is its waistline. */
static const double nb_radius[NB_MAX] =
{
    695700.0, 2439.7, 6051.8, 6378.1, 1737.4, 3396.2, 71492.0,
    60268.0, 25559.0, 24764.0, 1188.3, 0.0
};

/* Positions (km) and velocities (km/s) at NB_TABLE_JD, solar system
   barycentre, ecliptic and equinox J2000.  From NASA/JPL DE421. */
static const double nb_table[NB_PLANETS][6] =
{
    /* Sun     */ { -293582.532943, -805041.861627, 16381.171278,
                    0.011412334705, 0.002984199551, -0.000234249401 },
    /* Mercury */ { -59320131.017386, -10291328.996791, 4654880.644506,
                    -2.386336579719, -46.001535573048, -3.539976128778 },
    /* Venus   */ { -106671007.239615, 14407701.275569, 6363281.022290,
                    -5.135385728557, -34.821207928944, -0.181713103651 },
    /* Earth   */ { -32302201.163979, -149239332.992112, 25312.852572,
                    28.647470171501, -6.399332954461, -0.000997840975 },
    /* Moon    */ { -31921648.588014, -149273404.102556, 38149.347432,
                    28.667709744020, -5.378110067888, 0.079903270537 },
    /* Mars    */ { 195581651.846907, 81019740.401730, -3071850.489615,
                    -8.399370455744, 24.430670273276, 0.717926342446 },
    /* Jupiter */ { -417613972.444718, 667785346.684094, 6575983.968083,
                    -11.233990850861, -6.310891597903, 0.277596795744 },
    /* Saturn  */ { 1404791826.409859, 169735835.314797, -58884425.248342,
                    -1.690108700915, 9.568786097105, -0.099121995432 },
    /* Uranus  */ { 1395549119.207807, 2554203943.414834, -8594214.624819,
                    -6.026356512077, 2.947793991907, 0.089014668836 },
    /* Neptune */ { 4465946104.386682, 151888637.975136, -106049728.602645,
                    -0.220506509172, 5.464363892073, -0.107448056217 },
    /* Pluto   */ { 2940484364.490668, -4412388387.989277, -378412658.300265,
                    4.676465703695, 1.801215502340, -1.545450468932 },
};

/* the inner bodies whose distances and speeds are traced for plotting */
static const int nb_traced[] = { NB_MERCURY, NB_VENUS, NB_EARTH, NB_MARS, NB_ASTEROID };

/* ═══════════════════════════════════════════════════════════
   TYPES
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Struct:      NbEvent
 * Description: One close approach of the asteroid to something.
 **************************************************************/
typedef struct
{
    int    body;      /* what it passed                         */
    double t;         /* when, seconds from the table date      */
    double d;         /* how close, km between centres          */
    double v;         /* relative speed at that moment, km/s    */
} NbEvent;

/*************************************************************
 * Struct:      NbSim
 * Description: The state of one simulated solar system.
 **************************************************************/
typedef struct
{
    int     n;                       /* bodies in play: 11, or 12 with asteroid */
    double  gm[NB_MAX];              /* may differ from nb_gm in a what-if      */
    double  y[NB_DIM];               /* x y z vx vy vz per body, km and km/s    */
    double  t;                       /* seconds from the table date             */
    double  h;                       /* step size the last step recommended     */
    double  k1[NB_DIM];              /* derivative at y, reused step to step    */
    int     k1_ok;                   /* 0 = y was changed, k1 is stale          */
    long    steps;

    int     watch;                   /* 1 = look for approaches and collisions  */
    NbEvent ev[NB_MAX_EVENTS];
    int     n_ev;
    NbEvent earth;                   /* the closest pass of Earth so far        */
    int     crash_a, crash_b;        /* who hit whom (-1 = nobody)              */
} NbSim;

/*************************************************************
 * Struct:      NbRecord
 * Description: Snapshots of a run at evenly spaced times.
 **************************************************************/
typedef struct
{
    int     n;                       /* snapshots taken                  */
    double *t;                       /* seconds from the table date      */
    double *y;                       /* NB_DIM numbers per snapshot      */
} NbRecord;

/* ═══════════════════════════════════════════════════════════
   GRAVITY
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    nb_deriv
 * Input:       s (const NbSim*) — masses and body count
 *              y (const double*) — a state
 *              d (double*)       — receives its time derivative
 * Output:      void
 * Description: The whole of the physics.  Velocity is the rate of
 *              change of position; everybody's gravity is the rate
 *              of change of velocity.
 **************************************************************/
static void nb_deriv(const NbSim *s, const double *y, double *d)
{
    const double c2 = NB_C_KMS * NB_C_KMS;
    double r[3], v[3], r2, inv3, gi, gj, v2, rv, rad, f, g;
    int    i, j, k;

    for (i = 0; i < s->n; i++)
        for (k = 0; k < 3; k++)
        {
            d[6 * i + k]     = y[6 * i + 3 + k];
            d[6 * i + 3 + k] = 0.0;
        }

    /* ── Newton, each pair once: equal and opposite, as he promised ── */
    for (i = 0; i < s->n; i++)
        for (j = i + 1; j < s->n; j++)
        {
            r2 = 0.0;
            for (k = 0; k < 3; k++)
            {
                r[k] = y[6 * j + k] - y[6 * i + k];
                r2  += r[k] * r[k];
            }
            inv3 = 1.0 / (r2 * sqrt(r2));
            gj   = s->gm[j] * inv3;
            gi   = s->gm[i] * inv3;
            for (k = 0; k < 3; k++)
            {
                d[6 * i + 3 + k] += gj * r[k];
                d[6 * j + 3 + k] -= gi * r[k];
            }
        }

    /* ── Einstein: the Sun's Schwarzschild term.  Newton is off by 43
          arcseconds a century at Mercury, which annoyed astronomers for
          sixty years and one very patient planet called Vulcan ── */
    for (i = 1; i < s->n; i++)
    {
        r2 = v2 = rv = 0.0;
        for (k = 0; k < 3; k++)
        {
            r[k] = y[6 * i + k]     - y[k];
            v[k] = y[6 * i + 3 + k] - y[3 + k];
            r2  += r[k] * r[k];
            v2  += v[k] * v[k];
            rv  += r[k] * v[k];
        }
        rad = sqrt(r2);
        f   = s->gm[NB_SUN] / (c2 * r2 * rad);
        g   = 4.0 * s->gm[NB_SUN] / rad - v2;
        for (k = 0; k < 3; k++)
            d[6 * i + 3 + k] += f * (g * r[k] + 4.0 * rv * v[k]);
    }
}

/*************************************************************
 * Function:    nb_energy
 * Input:       s (const NbSim*)
 * Output:      double — total energy of the system (times G)
 * Description: Should never change, so how much it does change is an
 *              honest grade for the integrator.  Includes the energy
 *              that goes with the relativity term; without it the
 *              books don't balance and Newton gets the blame.
 **************************************************************/
static double nb_energy(const NbSim *s)
{
    const double c2 = NB_C_KMS * NB_C_KMS;
    const double M  = s->gm[NB_SUN];
    double e = 0.0, v2, r2, r;
    int    i, j, k;

    for (i = 0; i < s->n; i++)
    {
        /* motion */
        v2 = 0.0;
        for (k = 0; k < 3; k++) v2 += s->y[6 * i + 3 + k] * s->y[6 * i + 3 + k];
        e += 0.5 * s->gm[i] * v2;

        /* attraction, each pair once */
        for (j = i + 1; j < s->n; j++)
        {
            r2 = 0.0;
            for (k = 0; k < 3; k++)
                r2 += pow(s->y[6 * j + k] - s->y[6 * i + k], 2);
            e -= s->gm[i] * s->gm[j] / sqrt(r2);
        }

        /* relativity's share, measured from the Sun */
        if (i == NB_SUN) continue;
        v2 = r2 = 0.0;
        for (k = 0; k < 3; k++)
        {
            v2 += pow(s->y[6 * i + 3 + k] - s->y[3 + k], 2);
            r2 += pow(s->y[6 * i + k] - s->y[k], 2);
        }
        r  = sqrt(r2);
        e += s->gm[i] / c2 * (0.375 * v2 * v2 + 1.5 * M * v2 / r + 0.5 * M * M / r2);
    }
    return e;
}

/* ═══════════════════════════════════════════════════════════
   GEOMETRY BETWEEN TWO BODIES
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    nb_dist
 * Input:       y (const double*) — a state, a, b (int) — body numbers
 * Output:      double — distance between their centres, km
 **************************************************************/
static double nb_dist(const double *y, int a, int b)
{
    double dx = y[6 * a]     - y[6 * b];
    double dy = y[6 * a + 1] - y[6 * b + 1];
    double dz = y[6 * a + 2] - y[6 * b + 2];

    return sqrt(dx * dx + dy * dy + dz * dz);
}

/*************************************************************
 * Function:    nb_speed
 * Input:       y (const double*) — a state, a, b (int) — body numbers
 * Output:      double — their relative speed, km/s
 * Description: Velocities sit three slots after positions, so this
 *              is nb_dist() looking three doors down.
 **************************************************************/
static double nb_speed(const double *y, int a, int b)
{
    return nb_dist(y + 3, a, b);
}

/*************************************************************
 * Function:    nb_closing
 * Input:       y (const double*) — a state, a, b (int) — body numbers
 * Output:      double — negative while they approach, positive while
 *              they part, zero at closest approach
 **************************************************************/
static double nb_closing(const double *y, int a, int b)
{
    double s = 0.0;
    int    k;

    for (k = 0; k < 3; k++)
        s += (y[6 * a + k] - y[6 * b + k]) * (y[6 * a + 3 + k] - y[6 * b + 3 + k]);
    return s;
}

/* ═══════════════════════════════════════════════════════════
   THE INTEGRATOR — Dormand-Prince 5(4)
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    nb_try_step
 * Input:       s   (const NbSim*)  — where we are; s->k1 must be current
 *              h   (double)        — step, seconds (negative = backwards)
 *              out (double*)       — receives the state after the step
 *              k7  (double*)       — receives the derivative there, which
 *                                    is the next step's k1 for free
 * Output:      double — error of the step; 1 or less is acceptable
 * Description: Seven looks at the forces give a fifth-order answer
 *              and a fourth-order one; the gap between them is the
 *              error estimate.  Nothing in s is changed.
 **************************************************************/
static double nb_try_step(const NbSim *s, double h, double *out, double *k7)
{
    static const double a[7][6] =
    {
        { 0 },
        { 1.0 / 5 },
        { 3.0 / 40,       9.0 / 40 },
        { 44.0 / 45,      -56.0 / 15,      32.0 / 9 },
        { 19372.0 / 6561, -25360.0 / 2187, 64448.0 / 6561, -212.0 / 729 },
        { 9017.0 / 3168,  -355.0 / 33,     46732.0 / 5247, 49.0 / 176,  -5103.0 / 18656 },
        { 35.0 / 384,     0.0,             500.0 / 1113,   125.0 / 192, -2187.0 / 6784, 11.0 / 84 },
    };
    /* fifth-order weights minus fourth-order weights */
    static const double w[7] =
    {
        71.0 / 57600, 0.0, -71.0 / 16695, 71.0 / 1920, -17253.0 / 339200, 22.0 / 525, -1.0 / 40
    };
    double k[7][NB_DIM];
    double sum, pe, ve, worst = 0.0;
    int    dim = 6 * s->n;
    int    st, i, j, q;

    memcpy(k[0], s->k1, sizeof(double) * dim);

    /* ── the stages.  The seventh lands exactly on the answer ── */
    for (st = 1; st < 7; st++)
    {
        for (i = 0; i < dim; i++)
        {
            sum = 0.0;
            for (j = 0; j < st; j++) sum += a[st][j] * k[j][i];
            out[i] = s->y[i] + h * sum;
        }
        nb_deriv(s, out, k[st]);
    }
    memcpy(k7, k[6], sizeof(double) * dim);

    /* ── the worst-off body sets the pace for everyone ── */
    for (i = 0; i < s->n; i++)
    {
        double p2 = 0.0, v2 = 0.0;

        for (q = 0; q < 3; q++)
        {
            pe = ve = 0.0;
            for (st = 0; st < 7; st++)
            {
                pe += w[st] * k[st][6 * i + q];
                ve += w[st] * k[st][6 * i + 3 + q];
            }
            p2 += pe * pe;
            v2 += ve * ve;
        }
        worst = fmax(worst, sqrt(p2) * fabs(h) / NB_TOL_KM);
        worst = fmax(worst, sqrt(v2) * fabs(h) / NB_TOL_KMS);
    }
    return worst;
}

/*************************************************************
 * Function:    nb_find_minimum
 * Input:       s (const NbSim*) — state at the start of a step
 *              h (double)       — that step, during which bodies a and b
 *                                 went from closing to parting
 *              a, b (int)       — the bodies
 *              y (double*)      — receives the state at the minimum
 * Output:      double — seconds into the step of the closest moment
 * Description: Bisection on the closing rate, redoing the step at
 *              each guess, so the minimum is as exact as the
 *              integrator itself.
 **************************************************************/
static double nb_find_minimum(const NbSim *s, double h, int a, int b, double *y)
{
    double k7[NB_DIM];
    double lo = 0.0, hi = h, mid = h;
    int    it;

    for (it = 0; it < 40; it++)
    {
        mid = 0.5 * (lo + hi);
        nb_try_step(s, mid, y, k7);
        if (nb_closing(y, a, b) < 0.0) lo = mid;
        else                           hi = mid;
    }
    return mid;
}

/*************************************************************
 * Function:    nb_find_contact
 * Input:       s (const NbSim*) — state at the start of a step
 *              h (double)       — time by which a and b overlap
 *              a, b (int)       — the bodies
 *              y (double*)      — receives the state at first contact
 * Output:      double — seconds into the step when surfaces touch
 **************************************************************/
static double nb_find_contact(const NbSim *s, double h, int a, int b, double *y)
{
    double k7[NB_DIM];
    double lo = 0.0, hi = h, mid = h;
    double touch = nb_radius[a] + nb_radius[b];
    int    it;

    for (it = 0; it < 40; it++)
    {
        mid = 0.5 * (lo + hi);
        nb_try_step(s, mid, y, k7);
        if (nb_dist(y, a, b) > touch) lo = mid;
        else                          hi = mid;
    }
    return mid;
}

/*************************************************************
 * Function:    nb_watch_step
 * Input:       s    (NbSim*)        — state at the start of the step
 *              h    (double)        — the step just accepted
 *              next (const double*) — state at its end
 * Output:      int — 1 if two bodies collided, in which case s has
 *              been moved to the moment of contact; else 0
 * Description: Notes every close approach of the asteroid, and checks
 *              that nobody has ended up inside anybody.
 **************************************************************/
static int nb_watch_step(NbSim *s, double h, const double *next)
{
    double y[NB_DIM];
    double dt, d;
    int    a = NB_ASTEROID, b, i, j;

    /* ── the asteroid: did it round a corner on anything? ── */
    if (s->n > NB_ASTEROID)
        for (b = 0; b < NB_PLANETS; b++)
        {
            if (!(nb_closing(s->y, a, b) < 0.0 && nb_closing(next, a, b) >= 0.0)) continue;

            /* Earth is always timed; the rest only if it was close */
            if (b != NB_EARTH && nb_dist(next, a, b) > 2.0 * NB_CLOSE_KM) continue;
            dt = nb_find_minimum(s, h, a, b, y);
            d  = nb_dist(y, a, b);

            /* closer than the surface is not an approach, it's a crater */
            if (d < nb_radius[b])
            {
                dt = nb_find_contact(s, dt, a, b, y);
                s->earth.d = (b == NB_EARTH) ? nb_dist(y, a, b) : s->earth.d;
                if (b == NB_EARTH)
                {
                    s->earth.t = s->t + dt;
                    s->earth.v = nb_speed(y, a, b);
                }
                memcpy(s->y, y, sizeof(s->y));
                s->t      += dt;
                s->crash_a = a;
                s->crash_b = b;
                return 1;
            }

            if (b == NB_EARTH && d < s->earth.d)
            {
                s->earth.t = s->t + dt;
                s->earth.d = d;
                s->earth.v = nb_speed(y, a, b);
            }
            if (b != NB_SUN && d < NB_CLOSE_KM && s->n_ev < NB_MAX_EVENTS)
            {
                s->ev[s->n_ev].body = b;
                s->ev[s->n_ev].t    = s->t + dt;
                s->ev[s->n_ev].d    = d;
                s->ev[s->n_ev].v    = nb_speed(y, a, b);
                s->n_ev++;
            }
        }

    /* ── anybody inside anybody?  The step shrinks to seconds near a
          planet, so nothing gets clean through one between checks ── */
    for (i = 0; i < s->n; i++)
        for (j = i + 1; j < s->n; j++)
            if (nb_dist(next, i, j) < nb_radius[i] + nb_radius[j])
            {
                dt = nb_find_contact(s, h, i, j, y);
                if (j == NB_ASTEROID && i == NB_EARTH)
                {
                    s->earth.t = s->t + dt;
                    s->earth.d = nb_dist(y, i, j);
                    s->earth.v = nb_speed(y, i, j);
                }
                memcpy(s->y, y, sizeof(s->y));
                s->t      += dt;
                s->crash_a = j;
                s->crash_b = i;
                return 1;
            }
    return 0;
}

/*************************************************************
 * Function:    nb_advance
 * Input:       s  (NbSim*) — moved in place
 *              t1 (double) — time to stop at, seconds from the table
 *                            date; earlier than s->t runs backwards
 * Output:      int — NB_OK, NB_CRASH (s stopped at the collision) or
 *              NB_TOO_LONG (something is orbiting too tightly to follow)
 * Description: Takes as many steps as it takes, each as long as the
 *              error allows, landing exactly on t1.
 **************************************************************/
static int nb_advance(NbSim *s, double t1)
{
    double next[NB_DIM], k7[NB_DIM];
    double dir = (t1 >= s->t) ? 1.0 : -1.0;
    double h, err, left, grow;

    while ((left = (t1 - s->t) * dir) > 1e-6)
    {
        if (++s->steps > NB_MAX_STEPS) return NB_TOO_LONG;

        /* the force where we stand; usually left over from last time */
        if (!s->k1_ok)
        {
            nb_deriv(s, s->y, s->k1);
            s->k1_ok = 1;
        }

        h   = fmin(s->h, left);
        err = nb_try_step(s, h * dir, next, k7);

        /* fifth-root rule: aim just under the limit, never lurch */
        grow = 0.9 * pow(err + 1e-30, -0.2);
        if (grow > 4.0) grow = 4.0;
        if (grow < 0.2) grow = 0.2;

        if (err > 1.0)                       /* not good enough: shorter, again */
        {
            s->h = h * grow;
            continue;
        }

        if (s->watch && nb_watch_step(s, h * dir, next))
        {
            s->k1_ok = 0;
            return NB_CRASH;
        }

        memcpy(s->y,  next, sizeof(double) * 6 * s->n);
        memcpy(s->k1, k7,   sizeof(double) * 6 * s->n);
        s->t += h * dir;

        /* a step cut short to land on t1 says nothing about how long the
           next one should be, so only let it suggest longer */
        if (h < s->h) s->h = fmax(s->h, h * grow);
        else          s->h = h * grow;
    }
    s->t = t1;
    return NB_OK;
}

/* ═══════════════════════════════════════════════════════════
   SETTING UP
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    nb_init
 * Input:       s (NbSim*) — set to the built-in table, no asteroid
 * Output:      void
 **************************************************************/
static void nb_init(NbSim *s)
{
    int i;

    memset(s, 0, sizeof(*s));
    s->n = NB_PLANETS;
    s->h = 3600.0;                           /* a first guess; it learns fast */
    s->crash_a = s->crash_b = -1;
    s->earth.d = 1e30;
    memcpy(s->gm, nb_gm, sizeof(nb_gm));
    for (i = 0; i < NB_PLANETS; i++)
        memcpy(s->y + 6 * i, nb_table[i], sizeof(nb_table[i]));
}

/*************************************************************
 * Function:    nb_add_asteroid
 * Input:       s  (NbSim*) — already at the asteroid's epoch
 *              el (const double[6]) — a (AU), e, then i, om, w, M (deg)
 * Output:      void
 * Description: Turns orbital elements into a position and velocity
 *              round the Sun, and adds the asteroid as body 11.
 *              Kepler's equation comes from asteroid.c.
 **************************************************************/
static void nb_add_asteroid(NbSim *s, const double el[6])
{
    double a  = el[0] * NB_AU_KM, e = el[1];
    double in = el[2] * NB_D2R, om = el[3] * NB_D2R, w = el[4] * NB_D2R;
    double E  = solve_kepler(el[5] * NB_D2R, e);
    double root = sqrt(1.0 - e * e);
    double n  = sqrt(nb_gm[NB_SUN] / (a * a * a));     /* mean motion, rad/s   */
    double ed = n / (1.0 - e * cos(E));                /* how fast E changes   */
    double P[3], Q[3];                                 /* orbit-plane axes     */
    double x, y, vx, vy;
    double *o = s->y + 6 * NB_ASTEROID;
    int    k;

    /* in the orbit's own plane, perihelion along x */
    x  =  a * (cos(E) - e);
    y  =  a * root * sin(E);
    vx = -a * sin(E) * ed;
    vy =  a * root * cos(E) * ed;

    /* the plane's x and y axes, seen from the ecliptic */
    P[0] =  cos(om) * cos(w) - sin(om) * sin(w) * cos(in);
    P[1] =  sin(om) * cos(w) + cos(om) * sin(w) * cos(in);
    P[2] =  sin(w) * sin(in);
    Q[0] = -cos(om) * sin(w) - sin(om) * cos(w) * cos(in);
    Q[1] = -sin(om) * sin(w) + cos(om) * cos(w) * cos(in);
    Q[2] =  cos(w) * sin(in);

    /* elements are Sun-centred; the simulation isn't, so add the Sun */
    for (k = 0; k < 3; k++)
    {
        o[k]     = s->y[k]     + P[k] * x  + Q[k] * y;
        o[3 + k] = s->y[3 + k] + P[k] * vx + Q[k] * vy;
    }
    s->n     = NB_MAX;
    s->k1_ok = 0;
}

/*************************************************************
 * Function:    nb_what_if
 * Input:       s     (NbSim*) — at the start date
 *              body  (int)    — who to change
 *              mass  (double) — times its real mass
 *              speed (double) — times its real speed
 * Output:      void
 * Description: Speed is measured round the Sun, or round Earth for the
 *              Moon.  Speeding Earth up takes the Moon along with it;
 *              leaving it behind would be a different experiment, and a
 *              rude one.
 **************************************************************/
static void nb_what_if(NbSim *s, int body, double mass, double speed)
{
    int    about = (body == NB_MOON) ? NB_EARTH : NB_SUN;
    double dv;
    int    k;

    s->gm[body] *= mass;
    for (k = 0; k < 3; k++)
    {
        dv = (speed - 1.0) * (s->y[6 * body + 3 + k] - s->y[6 * about + 3 + k]);
        s->y[6 * body + 3 + k] += dv;
        if (body == NB_EARTH) s->y[6 * NB_MOON + 3 + k] += dv;
    }
    s->k1_ok = 0;
}

/*************************************************************
 * Function:    nb_read_date
 * Input:       args (const char*) — the command's settings
 *              jd   (double*)     — receives the Julian Date
 * Output:      int — 1 = read, 0 = no start= given, -1 = unreadable
 * Description: Takes 2029-04-13 like a person, or a Julian Date (or
 *              Modified Julian Date) like an astronomer.
 **************************************************************/
static int nb_read_date(const char *args, double *jd)
{
    static const int month_len[] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    char txt[64];
    int  y, m, d, found = 0, used = 0;

    if (!parse_named_string_param(args, "start", txt, sizeof(txt))) return 0;

    /* calendar date: Meeus, Astronomical Algorithms, ch. 7 */
    if (sscanf(txt, "%d-%d-%d%n", &y, &m, &d, &used) == 3)
    {
        if (txt[used] != '\0' || m < 1 || m > 12 || d < 1 || d > month_len[m - 1])
            return -1;
        if (m <= 2) { y--; m += 12; }
        *jd = floor(365.25 * (y + 4716)) + floor(30.6001 * (m + 1)) + d
            + 2 - floor(y / 100.0) + floor(y / 400.0) - 1524.5;
        return 1;
    }

    /* a bare year is an easy slip, and would pass for a date in 1864;
       and "banana" is not a number, however firmly it is typed */
    if (strlen(txt) <= 4 || !isdigit((unsigned char)txt[0])) return -1;

    parse_named_param(args, "start", jd, &found);
    *jd = normalise_jd(*jd);
    return found ? 1 : -1;
}

/* ═══════════════════════════════════════════════════════════
   RECORDING AND STORING
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    nb_record_new
 * Input:       cap (int) — most snapshots it will hold
 * Output:      NbRecord — empty; t and y are NULL if memory ran out
 **************************************************************/
static NbRecord nb_record_new(int cap)
{
    NbRecord r;

    r.n = 0;
    r.t = malloc(sizeof(double) * cap);
    r.y = malloc(sizeof(double) * cap * NB_DIM);
    return r;
}

/*************************************************************
 * Function:    nb_record_free
 * Input:       r (NbRecord*)
 * Output:      void
 **************************************************************/
static void nb_record_free(NbRecord *r)
{
    free(r->t);
    free(r->y);
    r->t = r->y = NULL;
    r->n = 0;
}

/*************************************************************
 * Function:    nb_run
 * Input:       s   (NbSim*)    — moved to the end of the run
 *              r   (NbRecord*) — receives the snapshots
 *              dt  (double)    — seconds between them
 *              cap (int)       — how many to take
 * Output:      int — NB_OK, or why it stopped early
 * Description: Snapshot, advance, repeat.  A run that stops early
 *              keeps the snapshots it already has.
 **************************************************************/
static int nb_run(NbSim *s, NbRecord *r, double dt, int cap)
{
    double t0 = s->t;
    int    rc = NB_OK;

    for (;;)
    {
        r->t[r->n] = s->t;
        memcpy(r->y + (size_t)r->n * NB_DIM, s->y, sizeof(s->y));
        r->n++;
        if (r->n >= cap) break;
        rc = nb_advance(s, t0 + r->n * dt);
        if (rc != NB_OK) break;
    }
    return rc;
}

/*************************************************************
 * Function:    nb_store_positions
 * Input:       prefix (const char*)     — "nbody_", "nbody_r" or "nfly_"
 *              r      (const NbRecord*) — the snapshots
 *              bodies (int)             — how many bodies to store
 * Output:      void — sets $<prefix>x, y and z, one row per body, AU
 **************************************************************/
static void nb_store_positions(const char *prefix, const NbRecord *r, int bodies)
{
    char    name[32];
    Matrix *m;
    int     axis, b, i;

    for (axis = 0; axis < 3; axis++)
    {
        m = mat_new(bodies, r->n);
        for (b = 0; b < bodies; b++)
            for (i = 0; i < r->n; i++)
                MAT(m, b, i) = r->y[(size_t)i * NB_DIM + 6 * b + axis] / NB_AU_KM;
        snprintf(name, sizeof(name), "%s%c", prefix, 'x' + axis);
        set_mat_var(name, m);
    }
}

/*************************************************************
 * Function:    nb_store_times
 * Input:       name (const char*) — variable, no '$'
 *              r    (const NbRecord*), t0 (double) — start, seconds
 * Output:      void — days from the start, one per snapshot
 **************************************************************/
static void nb_store_times(const char *name, const NbRecord *r, double t0)
{
    Matrix *m = mat_new(r->n, 1);
    int     i;

    for (i = 0; i < r->n; i++) m->data[i] = (r->t[i] - t0) / NB_DAY_S;
    set_mat_var(name, m);
}

/*************************************************************
 * Function:    nb_store_traces
 * Input:       r (const NbRecord*), bodies (int) — 11, or 12 with asteroid
 * Output:      void — $nbody_sun, $nbody_ear and $nbody_spd
 **************************************************************/
static void nb_store_traces(const NbRecord *r, int bodies)
{
    int     rows = (bodies > NB_ASTEROID) ? 5 : 4;
    Matrix *sun  = mat_new(rows, r->n);
    Matrix *ear  = mat_new(rows, r->n);
    Matrix *spd  = mat_new(rows, r->n);
    const double *y;
    int     b, i;

    for (b = 0; b < rows; b++)
        for (i = 0; i < r->n; i++)
        {
            y = r->y + (size_t)i * NB_DIM;
            MAT(sun, b, i) = nb_dist (y, nb_traced[b], NB_SUN)   / NB_AU_KM;
            MAT(ear, b, i) = nb_dist (y, nb_traced[b], NB_EARTH) / NB_AU_KM;
            MAT(spd, b, i) = nb_speed(y, nb_traced[b], NB_SUN);
        }
    set_mat_var("nbody_sun", sun);
    set_mat_var("nbody_ear", ear);
    set_mat_var("nbody_spd", spd);
}

/*************************************************************
 * Function:    nb_shift
 * Input:       y, y0 (const double*) — changed and unchanged states
 *              b (int) — body
 * Output:      double — how far apart the two versions are, km
 * Description: Measured from each run's own Sun, so a Sun that gets
 *              nudged doesn't count as everybody else moving.  The Sun
 *              itself is measured from the barycentre.
 **************************************************************/
static double nb_shift(const double *y, const double *y0, int b)
{
    double s = 0.0, d;
    int    k;

    for (k = 0; k < 3; k++)
    {
        d = y[6 * b + k] - y0[6 * b + k];
        if (b != NB_SUN) d -= y[k] - y0[k];
        s += d * d;
    }
    return sqrt(s);
}

/*************************************************************
 * Function:    nb_store_flyby
 * Input:       s   (const NbSim*)    — for masses and the pass found
 *              r   (const NbRecord*) — the run it happened in
 *              t0  (double)          — start of the run, seconds
 * Output:      int — 1 if $nfly_* were stored
 * Description: Half-day samples turn a six-hour flyby into three
 *              dots.  So: go back to the snapshot just before it and
 *              run those few days again, slowly.
 **************************************************************/
static int nb_store_flyby(const NbSim *s, const NbRecord *r, double t0)
{
    NbSim    again = *s;
    NbRecord fly;
    Matrix  *ear, *moon, *rel;
    const double *y;
    double   half = NB_FLY_HALF_D * NB_DAY_S;
    double   from = fmax(s->earth.t - half, r->t[0]);
    double   to   = s->earth.t + half;
    int      i = 0;

    /* the run may end, or the asteroid may, before the window does */
    if (to > s->t) to = s->t;
    if (to - from < 3600.0) return 0;

    fly = nb_record_new(NB_FLY_N);
    if (!fly.t || !fly.y) { nb_record_free(&fly); return 0; }

    /* last snapshot at or before the window */
    while (i + 1 < r->n && r->t[i + 1] <= from) i++;
    memcpy(again.y, r->y + (size_t)i * NB_DIM, sizeof(again.y));
    again.t     = r->t[i];
    again.k1_ok = 0;
    again.watch = 0;                      /* already know how this ends */
    again.steps = 0;
    again.h     = 600.0;

    if (nb_advance(&again, from) != NB_OK ||
        nb_run(&again, &fly, (to - from) / (NB_FLY_N - 1), NB_FLY_N) != NB_OK)
    {
        nb_record_free(&fly);
        return 0;
    }

    ear  = mat_new(fly.n, 1);
    moon = mat_new(fly.n, 1);
    rel  = mat_new(fly.n, 1);
    for (i = 0; i < fly.n; i++)
    {
        y = fly.y + (size_t)i * NB_DIM;
        ear->data[i]  = nb_dist (y, NB_ASTEROID, NB_EARTH) / NB_LD_KM;
        moon->data[i] = nb_dist (y, NB_ASTEROID, NB_MOON)  / NB_LD_KM;
        rel->data[i]  = nb_speed(y, NB_ASTEROID, NB_EARTH);
    }
    nb_store_times("nfly_t", &fly, t0);
    nb_store_positions("nfly_", &fly, NB_MAX);
    set_mat_var("nfly_ear",  ear);
    set_mat_var("nfly_moon", moon);
    set_mat_var("nfly_rel",  rel);
    nb_record_free(&fly);
    return 1;
}

/* ═══════════════════════════════════════════════════════════
   REPORT HELPERS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    nb_date
 * Input:       t (double) — seconds from the table date
 *              buf (char*), len (size_t) — receives "YYYY-MM-DD HH:MM"
 * Output:      void — the date in UTC, as a clock on the wall has it
 **************************************************************/
static void nb_date(double t, char *buf, size_t len)
{
    jd_to_text(NB_TABLE_JD + t / NB_DAY_S - NB_TDB_UTC_D, buf, len);
}

/*************************************************************
 * Function:    nb_day
 * Input:       t (double) — seconds from the table date
 *              buf (char*), len (size_t) — receives "YYYY-MM-DD"
 * Output:      void
 * Description: The day alone, on JPL's clock.  Taking the UTC minute
 *              off here would turn a midnight start into yesterday.
 **************************************************************/
static void nb_day(double t, char *buf, size_t len)
{
    jd_to_text(NB_TABLE_JD + t / NB_DAY_S, buf, len);
    if (len > 10) buf[10] = '\0';
}

/*************************************************************
 * Function:    nb_the
 * Input:       b (int) — body
 * Output:      const char* — "the " if its name wants one, else ""
 **************************************************************/
static const char *nb_the(int b)
{
    return (b == NB_SUN || b == NB_MOON || b == NB_ASTEROID) ? "the " : "";
}

/*************************************************************
 * Function:    nb_escaped
 * Input:       s (const NbSim*), b (int) — body
 * Output:      int — 1 if it is moving too fast to ever come back
 * Description: Judged against the Sun, or against Earth for the Moon:
 *              kinetic energy beating gravity means goodbye.
 **************************************************************/
static int nb_escaped(const NbSim *s, int b)
{
    int    about = (b == NB_MOON) ? NB_EARTH : NB_SUN;
    double v     = nb_speed(s->y, b, about);

    return 0.5 * v * v > (s->gm[about] + s->gm[b]) / nb_dist(s->y, b, about);
}

/*************************************************************
 * Function:    nb_usage
 * Input:       void
 * Output:      void — prints the full usage text
 **************************************************************/
static void nb_usage(void)
{
    printf(
        "\n  N-body solar system simulator\n"
        "  ──────────────────────────────────────────────────────────\n"
        "  nbody [start=<date>] [years=<>]\n"
        "        [a=<AU> e=<> i=<deg> om=<deg> w=<deg> M=<deg> epoch=<JD>]\n"
        "        [body=<name>] [mass=<times>] [speed=<times>]\n"
        "\n"
        "  When\n"
        "    start   2029-04-13, or a Julian Date     (the asteroid's epoch,\n"
        "                                              else 2026-06-09)\n"
        "    years   how long to run, up to 100       (5)\n"
        "            Dates must stay between 1900 and 2100.\n"
        "  Asteroid (optional; all seven, as JPL's Small-Body Database lists them)\n"
        "    a e i om w M epoch\n"
        "  What if (optional)\n"
        "    body    sun mercury venus earth moon mars jupiter saturn\n"
        "            uranus neptune pluto asteroid\n"
        "    mass    times its real mass;  0 = remove its gravity     (1)\n"
        "    speed   times its real speed; 0 = stop it dead           (1)\n"
        "\n"
        "  Examples\n"
        "    nbody years=10\n"
        "    nbody body=earth speed=0            (drops Earth into the Sun)\n"
        "    nbody years=50 body=jupiter mass=100\n"
        "\n"
        "  -> $nbody_dmin $nbody_dmin_ld $nbody_tca_d $nbody_vrel $nbody_hit\n"
        "     $nbody_crash $nbody_ran $nbody_shift_e $nbody_shift_max $nbody_err\n"
        "  -> $nbody_t, $nbody_x/y/z (one row per body, AU), and more: nbody.h\n"
        "  ──────────────────────────────────────────────────────────\n\n");
}

/* ═══════════════════════════════════════════════════════════
   PUBLIC — run_nbody
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    run_nbody
 * Input:       args (const char*) — everything after "nbody"
 * Output:      void — prints a report, stores $nbody_* and $nfly_*
 * Description: Reads the settings, moves the solar system to the
 *              start date, applies the what-if, runs, and reports.
 *
 *              $nbody_info, for the graph window (scalars print with
 *              six digits, which is no way to treat a Julian Date):
 *                [0] start JD           [1] days asked for
 *                [2] days run           [3] bodies (11 or 12)
 *                [4] closest to Earth, km (-1 = no asteroid)
 *                [5] when, days from start
 *                [6] speed then, km/s   [7] stopped by a collision, 0/1
 *                [8] who  [9] hit whom  (body numbers, -1 = nobody)
 *                [10] what-if body (-1 = none)  [11] mass  [12] speed
 *                [13] 1 = $nfly_* stored
 *                [14] who shifted most (-1 = none)  [15] by, million km
 **************************************************************/
void run_nbody(const char *args)
{
    /* the simulations are a few KB each; static keeps them off the stack */
    static NbSim sim, base;

    static const char *el_key[7] = { "a", "e", "i", "om", "w", "M", "epoch" };
    double   el[7]  = { 0 };
    int      have[7] = { 0 }, n_el = 0;
    double   start = NB_TABLE_JD, years = 5.0, mass = 1.0, speed = 1.0;
    char     body_txt[16] = "none";
    int      what = -1, picked, found, rc, rc0 = NB_OK, fly = 0;

    NbRecord rec = { 0 }, ref = { 0 };
    double   t0, days, dt, e0, err, shift, shift_max = 0.0, shift_e = 0.0;
    double   ran, dmin = -1.0, tca = -1.0, vrel = 0.0;
    int      cap, b, i, k, who = -1, n_close;
    char     d1[32], d2[32];
    Matrix  *info, *m;

    while (*args && isspace((unsigned char)*args)) args++;
    if (*args == '?') { nb_usage(); return; }

    /* until this run succeeds there is nothing to plot.  Otherwise a
       typo here would plot the previous run and look perfectly happy */
    set_mat_var("nbody_info", mat_new(1, 1));

    /* ── read whatever the user gave ── */
    for (k = 0; k < 7; k++)
    {
        parse_named_param(args, el_key[k], &el[k], &have[k]);
        n_el += have[k];
    }
    parse_named_param(args, "years", &years, &found);
    parse_named_param(args, "mass",  &mass,  &found);
    parse_named_param(args, "speed", &speed, &found);
    parse_named_string_param(args, "body", body_txt, sizeof(body_txt));

    /* ── sanity: say what is wrong and what to change ── */
    if (n_el != 0 && n_el != 7)
    {
        printf("  nbody: An asteroid needs all seven of its numbers.  Missing:");
        for (k = 0; k < 7; k++) if (!have[k]) printf(" %s", el_key[k]);
        printf("\n         Fill those in, or clear the others to run without an asteroid.\n");
        return;
    }
    if (n_el == 7)
    {
        el[6] = normalise_jd(el[6]);
        if (el[0] <= 0.0)
        {
            printf("  nbody: Semi-major axis (a) must be above zero\n");
            return;
        }
        if (el[1] < 0.0 || el[1] >= 1.0)
        {
            printf("  nbody: Eccentricity (e) must be at least 0 and below 1.  Visitors from\n"
                   "         outside the solar system are not supported.\n");
            return;
        }
        if (el[6] < NB_JD_MIN || el[6] > NB_JD_MAX)
        {
            printf("  nbody: The asteroid's Epoch must fall between 1900 and 2100\n");
            return;
        }
        start = el[6];
    }
    if (nb_read_date(args, &start) < 0)
    {
        printf("  nbody: Start date not understood.  Use year-month-day, like 2029-04-13,\n"
               "         or a Julian Date.\n");
        return;
    }
    if (years <= 0.0 || years > NB_MAX_YEARS)
    {
        printf("  nbody: Years must be above zero and no more than %g\n", NB_MAX_YEARS);
        return;
    }
    if (start < NB_JD_MIN || start + years * NB_YEAR_D > NB_JD_MAX + 1.0)
    {
        printf("  nbody: The run must stay between the years 1900 and 2100.  Change the\n"
               "         Start date or shorten Years.\n");
        return;
    }
    if (strcmp(body_txt, "none") != 0)
    {
        for (b = 0; b < NB_MAX; b++)
            if (strcmp(body_txt, nb_key[b]) == 0) what = b;
        if (what < 0)
        {
            printf("  nbody: There is no body called \"%s\".  Pick sun, mercury, venus, earth,\n"
                   "         moon, mars, jupiter, saturn, uranus, neptune, pluto or asteroid.\n",
                   body_txt);
            return;
        }
    }
    if (mass < 0.0 || speed < 0.0)
    {
        printf("  nbody: Mass and Speed can't be negative\n");
        return;
    }
    if (what < 0 && (mass != 1.0 || speed != 1.0))
    {
        printf("  nbody: Mass or Speed was changed, but not whose.  Pick a body to change.\n");
        return;
    }
    if (what == NB_ASTEROID && n_el == 0)
    {
        printf("  nbody: There is no asteroid in this run to change.  Fill in its orbit first.\n");
        return;
    }
    if (what == NB_ASTEROID && mass != 1.0)
    {
        printf("  nbody: The asteroid is too light for its mass to matter.  Change its Speed\n"
               "         instead.\n");
        return;
    }
    if (what == NB_SUN && speed != 1.0)
    {
        printf("  nbody: Speed is measured round the Sun, so the Sun has none to change.\n"
               "         Change its Mass, or pick another body.\n");
        return;
    }
    picked = (what >= 0);
    if (mass == 1.0 && speed == 1.0) what = -1;     /* a change of nothing */

    /* ── move everybody to the start date.  The asteroid boards at its
          own epoch, which may be before or after the start ── */
    nb_init(&sim);
    rc = NB_OK;
    if (n_el == 7)
    {
        rc = nb_advance(&sim, (el[6] - NB_TABLE_JD) * NB_DAY_S);
        nb_add_asteroid(&sim, el);
    }
    if (rc == NB_OK) rc = nb_advance(&sim, (start - NB_TABLE_JD) * NB_DAY_S);
    if (rc != NB_OK)
    {
        printf("  nbody: The asteroid runs into trouble between its Epoch and the Start date.\n"
               "         Move the Start date closer to the Epoch.\n");
        return;
    }
    t0 = sim.t;

    /* ── how finely to record ── */
    days = years * NB_YEAR_D;
    cap  = (int)ceil(days / NB_SAMPLE_D) + 1;
    if (cap < NB_SAMPLE_MIN) cap = NB_SAMPLE_MIN;
    if (cap > NB_SAMPLE_MAX) cap = NB_SAMPLE_MAX;
    if (days / (cap - 1) > NB_SAMPLE_WIDE) cap = (int)ceil(days / NB_SAMPLE_WIDE) + 1;
    dt  = days * NB_DAY_S / (cap - 1);
    rec = nb_record_new(cap);
    if (what >= 0) ref = nb_record_new(cap);
    if (!rec.t || !rec.y || (what >= 0 && (!ref.t || !ref.y)))
    {
        printf("  nbody: Out of memory\n");
        nb_record_free(&rec);
        nb_record_free(&ref);
        return;
    }

    /* ── what if?  Run the real thing first, for comparison ── */
    if (what >= 0)
    {
        base       = sim;
        base.watch = 1;                    /* so a real impact stops it too */
        rc0        = nb_run(&base, &ref, dt, cap);
        nb_what_if(&sim, what, mass, speed);
    }

    /* ═══════════ the run ═══════════ */
    sim.watch   = 1;
    sim.steps   = 0;
    sim.earth.d = 1e30;
    e0  = nb_energy(&sim);
    rc  = nb_run(&sim, &rec, dt, cap);
    err = fabs((nb_energy(&sim) - e0) / e0);
    if (rc == NB_TOO_LONG || rc0 == NB_TOO_LONG)
    {
        printf("  nbody: Two bodies are circling each other too tightly to follow for this\n"
               "         long.  Shorten Years, or make a smaller change.\n");
        nb_record_free(&rec);
        nb_record_free(&ref);
        return;
    }
    if (rec.n < 2)
    {
        printf("  nbody: Those bodies collide almost at once.  Make a smaller change.\n");
        nb_record_free(&rec);
        nb_record_free(&ref);
        return;
    }
    ran = (sim.t - t0) / NB_DAY_S;

    /* ── closest pass of Earth.  With no turning point inside the run,
          the nearest snapshot will have to do ── */
    if (sim.n > NB_ASTEROID)
    {
        for (i = 0; i < rec.n; i++)
        {
            const double *y = rec.y + (size_t)i * NB_DIM;
            double        d = nb_dist(y, NB_ASTEROID, NB_EARTH);

            if (d < sim.earth.d)
            {
                sim.earth.d = d;
                sim.earth.t = rec.t[i];
                sim.earth.v = nb_speed(y, NB_ASTEROID, NB_EARTH);
            }
        }
        dmin = sim.earth.d;
        tca  = (sim.earth.t - t0) / NB_DAY_S;
        vrel = sim.earth.v;
        if (dmin < NB_CLOSE_KM) fly = nb_store_flyby(&sim, &rec, t0);
    }

    /* ── how far the what-if pushed everybody ── */
    if (what >= 0)
    {
        if (ref.n > rec.n) ref.n = rec.n;            /* compare like with like */
        m = mat_new(sim.n, rec.n);
        for (b = 0; b < sim.n; b++)
            for (i = 0; i < rec.n; i++)
            {
                /* if the real run ended first, hold its last comparison */
                k = (i < ref.n) ? i : ref.n - 1;
                MAT(m, b, i) = nb_shift(rec.y + (size_t)k * NB_DIM,
                                        ref.y + (size_t)k * NB_DIM, b) / 1e6;
            }
        for (b = 0; b < sim.n; b++)
        {
            shift = MAT(m, b, rec.n - 1);
            if (shift > shift_max) { shift_max = shift; who = b; }
        }
        shift_e = MAT(m, NB_EARTH, rec.n - 1);
        set_mat_var("nbody_shift", m);
        nb_store_positions("nbody_r", &ref, sim.n);
    }

    /* ═══════════ report ═══════════ */
    nb_day(t0, d1, sizeof(d1));
    nb_day(sim.t, d2, sizeof(d2));
    printf("\n  N-Body Solar System Simulator\n");
    printf("  ──────────────────────────────────────────────────────────\n");
    printf("  Run          : %s to %s  (%.4g years)\n", d1, d2, ran / NB_YEAR_D);
    printf("  Bodies       : Sun, eight planets, Moon, Pluto%s\n",
           sim.n > NB_ASTEROID ? " and the asteroid" : "");
    if (what >= 0)
        printf("  What if      : %s with %g times its real mass and %g times its real speed\n",
               nb_name[what], mass, speed);
    else if (picked)
        printf("  What if      : nothing changed — Mass and Speed are both 1\n");
    printf("  ──────────────────────────────────────────────────────────\n");

    /* ── the headline ── */
    if (rc == NB_CRASH)
    {
        nb_date(sim.t, d2, sizeof(d2));
        printf("  *** COLLISION: %s%s hits %s%s on %s UTC, %.2f days in ***\n",
               nb_the(sim.crash_a),
               sim.crash_a == NB_ASTEROID ? "asteroid" : nb_name[sim.crash_a],
               nb_the(sim.crash_b), nb_name[sim.crash_b], d2, ran);
        printf("      The run stops there.\n");
    }
    if (sim.n > NB_ASTEROID)
    {
        nb_date(sim.earth.t, d2, sizeof(d2));
        if (!(rc == NB_CRASH && sim.crash_b == NB_EARTH))
            printf("  Closest to Earth : %.0f km  (%.3f lunar distances)\n"
                   "                     %s UTC, at %.2f km/s\n",
                   dmin, dmin / NB_LD_KM, d2, vrel);

        /* everything else it passed close to */
        for (i = 0, n_close = 0; i < sim.n_ev; i++)
        {
            if (n_close == 0) printf("  Close approaches (within 0.05 AU):\n");
            if (++n_close > NB_LIST_EVENTS) continue;
            nb_date(sim.ev[i].t, d2, sizeof(d2));
            printf("    %s UTC   %-8s %12.0f km   %6.2f km/s\n", d2,
                   nb_name[sim.ev[i].body], sim.ev[i].d, sim.ev[i].v);
        }
        if (n_close > NB_LIST_EVENTS)
            printf("    ... and %d more\n", n_close - NB_LIST_EVENTS);
    }

    /* ── what the change did ── */
    if (what >= 0)
    {
        nb_day(rec.t[ref.n - 1], d2, sizeof(d2));
        printf("  Moved from where it would really have been, on %s:\n", d2);
        for (b = 1; b < sim.n; b++)
            printf("    %-9s %12.*f %s%s\n", nb_name[b],
                   MAT(m, b, rec.n - 1) < 1.0 ? 0 : 1,
                   MAT(m, b, rec.n - 1) * (MAT(m, b, rec.n - 1) < 1.0 ? 1e6 : 1.0),
                   MAT(m, b, rec.n - 1) < 1.0 ? "km" : "million km",
                   !nb_escaped(&sim, b) ? "" :
                   b == NB_MOON ? "   — has left Earth" : "   — leaving the solar system");
    }

    /* ── how far to trust it ── */
    printf("  ──────────────────────────────────────────────────────────\n");
    printf("  Self-check   : energy held to %.1g of its value over %ld steps\n",
           err, sim.steps);
    for (i = 0; i < sim.n_ev; i++)
        if (sim.ev[i].d < NB_WARN_KM && sim.ev[i].t < t0 + (ran - 30.0) * NB_DAY_S)
        {
            nb_day(sim.ev[i].t, d2, sizeof(d2));
            printf("  Caution      : the close pass of %s on %s multiplies every small\n"
                   "                 error before it.  Treat the asteroid's path after that\n"
                   "                 date as a rough guide only.\n",
                   nb_name[sim.ev[i].body], d2);
            break;
        }
    printf("\n");

    /* ═══════════ store ═══════════ */
    set_var("nbody_ran",       ran / NB_YEAR_D);
    set_var("nbody_dmin",      dmin);
    set_var("nbody_dmin_ld",   dmin > 0.0 ? dmin / NB_LD_KM : -1.0);
    set_var("nbody_tca_d",     tca);
    set_var("nbody_vrel",      vrel);
    set_var("nbody_hit",       (rc == NB_CRASH && sim.crash_a == NB_ASTEROID &&
                                sim.crash_b == NB_EARTH) ? 1.0 : 0.0);
    set_var("nbody_crash",     rc == NB_CRASH ? 1.0 : 0.0);
    set_var("nbody_shift_e",   shift_e);
    set_var("nbody_shift_max", shift_max);
    set_var("nbody_err",       err);

    nb_store_times("nbody_t", &rec, t0);
    nb_store_positions("nbody_", &rec, sim.n);
    nb_store_traces(&rec, sim.n);

    info = mat_new(NB_INFO_LEN, 1);
    info->data[0]  = start;
    info->data[1]  = days;
    info->data[2]  = ran;
    info->data[3]  = sim.n;
    info->data[4]  = dmin;
    info->data[5]  = tca;
    info->data[6]  = vrel;
    info->data[7]  = (rc == NB_CRASH);
    info->data[8]  = sim.crash_a;
    info->data[9]  = sim.crash_b;
    info->data[10] = what;
    info->data[11] = mass;
    info->data[12] = speed;
    info->data[13] = fly;
    info->data[14] = who;
    info->data[15] = shift_max;
    set_mat_var("nbody_info", info);

    printf("  $nbody_x, $nbody_y, $nbody_z  [%d bodies x %d samples]  — orbits for the plot\n\n",
           sim.n, rec.n);
    nb_record_free(&rec);
    nb_record_free(&ref);
}
