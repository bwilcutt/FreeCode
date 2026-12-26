/* =============================================================================
 * File:         bode.c
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-26
 * Description:  Frequency response and stability margins of a control loop.
 *               See bode.h for the command and the variables it stores.
 *
 *               The open loop is
 *                 L(s) = C(s) G(s) e^(-s delay),   C(s) = Kp + Ki/s + Kd s
 *               with G(s) one of
 *                 pid     gain / (tau s + 1)          the plant "pid sim" uses
 *                 motor   Kt / (J s + B)  x  wi / (s + wi)
 *                                                     the bldc speed loop
 *                 custom  num(s) / den(s)             anything you like
 *
 *               Three choices worth knowing about:
 *                 - Phase is added up from the roots of L, one arctangent
 *                   each, so it never jumps by 360 degrees the way a phase
 *                   read off a complex number does.
 *                 - Stability comes from the closed loop itself, not from the
 *                   margins.  Margins can look healthy on a loop that is not.
 *                 - Delay is exact.  The usual trick of swapping it for a
 *                   ratio of polynomials (Pade) is not used.
 *
 *               This is the linear picture: current limits, voltage limits and
 *               integrator clamps are not in it.  "pid sim" and "bldc" have
 *               those.
 * ============================================================================= */

#include "bode.h"
#include "bldc.h"
#include "matrix.h"

#include <complex.h>

/* the shell's parser, for reading num and den */
extern const char *expr;
double parse_comparison();

/* ═══════════════════════════════════════════════════════════
   LIMITS
   ═══════════════════════════════════════════════════════════ */

#define BODE_MAX_DEG     24        /* highest power of s in the whole loop     */
#define BODE_POINTS      1200      /* samples kept for plotting                */
#define BODE_PER_DECADE  400       /* samples per decade while hunting margins */
#define BODE_WIDEN       1e3       /* hunt this far past the outermost corner  */
#define BODE_DB_LIMIT    400.0     /* dB of nothing at all; keeps logs finite  */
#define BODE_NO_LIMIT    999.0     /* a margin with nothing to limit it        */
#define BODE_NONE        (-1.0)    /* a result that doesn't exist              */
#define BODE_EDGE        1e-9      /* a root this close to the edge is on it   */
#define BODE_TWO_PI      (2.0 * M_PI)
#define BODE_DEG         (180.0 / M_PI)

/* ═══════════════════════════════════════════════════════════
   TYPES
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Struct:      Poly
 * Description: A polynomial in s.  c[k] multiplies s^k, so the
 *              list runs from the constant up — the reverse of how
 *              people write them, and much easier to program.
 *************************************************************/
typedef struct
{
    int    deg;
    double c[BODE_MAX_DEG + 1];
} Poly;

/*************************************************************
 * Struct:      Loop
 * Description: The open loop, ready to be asked about any frequency.
 *
 *   num, den   — L(s) without its delay
 *   zero, pole — their roots
 *   delay      — seconds
 *   leadSign   — sign of num's leading term over den's
 *************************************************************/
typedef struct
{
    Poly           num, den;
    double complex zero[BODE_MAX_DEG], pole[BODE_MAX_DEG];
    double         delay;
    double         leadSign;
} Loop;

/*************************************************************
 * Struct:      Margins
 * Description: Everything read off the open loop.  Frequencies are
 *              in rad/s here and Hz everywhere the user looks.
 *************************************************************/
typedef struct
{
    int    stable;
    double gmUp,  wUp;      /* least gain rise that hits the edge, dB */
    double gmLow, wLow;     /* least gain cut that hits the edge, dB  */
    double pm,    wc;       /* phase margin, deg, and its crossover   */
    double dm;              /* extra delay to the edge, s             */
} Margins;

/* ═══════════════════════════════════════════════════════════
   POLYNOMIALS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    poly_trim
 * Input:       p (Poly*)
 * Output:      void — drops leading zeros, so deg means what it says
 **************************************************************/
static void poly_trim(Poly *p)
{
    while (p->deg > 0 && p->c[p->deg] == 0.0) p->deg--;
}

/*************************************************************
 * Function:    poly_mul
 * Input:       a, b (const Poly*), out (Poly*) — may not be a or b
 * Output:      int — 1, or 0 if the product has too many powers
 **************************************************************/
static int poly_mul(const Poly *a, const Poly *b, Poly *out)
{
    int i, j;

    if (a->deg + b->deg > BODE_MAX_DEG) return 0;
    memset(out, 0, sizeof(*out));
    out->deg = a->deg + b->deg;
    for (i = 0; i <= a->deg; i++)
        for (j = 0; j <= b->deg; j++)
            out->c[i + j] += a->c[i] * b->c[j];
    poly_trim(out);
    return 1;
}

/*************************************************************
 * Function:    poly_add
 * Input:       a, b (const Poly*), out (Poly*)
 * Output:      void — out = a + b
 **************************************************************/
static void poly_add(const Poly *a, const Poly *b, Poly *out)
{
    int k;

    memset(out, 0, sizeof(*out));
    out->deg = (a->deg > b->deg) ? a->deg : b->deg;
    for (k = 0; k <= out->deg; k++)
        out->c[k] = (k <= a->deg ? a->c[k] : 0.0) + (k <= b->deg ? b->c[k] : 0.0);
    poly_trim(out);
}

/*************************************************************
 * Function:    poly_at
 * Input:       p (const Poly*), s (double complex)
 * Output:      double complex — p(s), by Horner's rule
 **************************************************************/
static double complex poly_at(const Poly *p, double complex s)
{
    double complex sum = p->c[p->deg];
    int            k;

    for (k = p->deg - 1; k >= 0; k--) sum = sum * s + p->c[k];
    return sum;
}

/*************************************************************
 * Function:    poly_roots
 * Input:       p (const Poly*), out (double complex*) — room for deg
 * Output:      void — every root, in no particular order
 * Description: Aberth's method: guess all the roots at once on a
 *              circle and let them repel each other while each heads
 *              for home.  Works in long double, on a rescaled s, since
 *              a motor's coefficients can span a dozen powers of ten.
 **************************************************************/
static void poly_roots(const Poly *p, double complex *out)
{
    long double          c[BODE_MAX_DEG + 1], scale;
    long double complex  r[BODE_MAX_DEG], val, slope, ratio, push, step;
    int                  zeros = 0, n, i, j, k, pass, moving;

    /* Roots at exactly s = 0 (integrators) come off by hand.  They must
       stay exactly zero; "nearly zero" is a different control system. */
    while (zeros < p->deg && p->c[zeros] == 0.0) out[zeros++] = 0.0;
    n = p->deg - zeros;
    if (n == 0) return;

    /* Measure s in units of the roots' typical size, and make the
       leading term 1. */
    scale = powl(fabsl((long double)p->c[zeros] / p->c[p->deg]), 1.0L / n);
    for (k = 0; k <= n; k++)
        c[k] = (long double)p->c[zeros + k] / p->c[p->deg] * powl(scale, k - n);

    /* The odd angle keeps the guesses off the real axis, where
       symmetry could hold them hostage. */
    for (i = 0; i < n; i++)
        r[i] = cexpl(I * (2.0L * (long double)M_PI * i / n + 0.4L));

    for (pass = 0, moving = 1; pass < 500 && moving; pass++)
    {
        moving = 0;
        for (i = 0; i < n; i++)
        {
            /* the polynomial and its slope at this guess */
            val = c[n];
            slope = 0.0L;
            for (k = n - 1; k >= 0; k--)
            {
                slope = slope * r[i] + val;
                val   = val * r[i] + c[k];
            }
            if (val == 0.0L) continue;              /* dead on already */

            /* Newton's step, bent away from the other guesses */
            push = 0.0L;
            for (j = 0; j < n; j++)
                if (j != i && r[i] != r[j]) push += 1.0L / (r[i] - r[j]);
            ratio = (slope != 0.0L) ? val / slope : 0.1L;
            step  = ratio / (1.0L - ratio * push);
            r[i] -= step;
            if (cabsl(step) > 1e-17L * (cabsl(r[i]) + 1e-30L)) moving = 1;
        }
    }

    for (i = 0; i < n; i++)
    {
        r[i] *= scale;
        /* a real root with a crumb of imaginary part is a real root */
        if (fabsl(cimagl(r[i])) < 1e-12L * cabsl(r[i])) r[i] = creall(r[i]);
        out[zeros + i] = (double complex)r[i];
    }
}

/* ═══════════════════════════════════════════════════════════
   THE LOOP AT ONE FREQUENCY
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    loop_at
 * Input:       lp (const Loop*), w (double) — rad/s
 * Output:      double complex — L(jw), delay included
 **************************************************************/
static double complex loop_at(const Loop *lp, double w)
{
    double complex d = poly_at(&lp->den, I * w);

    /* sitting exactly on an undamped resonance: infinite, near enough */
    if (d == 0.0) return 1e20;
    return poly_at(&lp->num, I * w) / d * cexp(-I * w * lp->delay);
}

/*************************************************************
 * Function:    to_db
 * Input:       mag (double) — a size, zero or more
 * Output:      double — decibels, kept within +/- BODE_DB_LIMIT
 **************************************************************/
static double to_db(double mag)
{
    double db;

    if (mag <= 0.0) return -BODE_DB_LIMIT;
    db = 20.0 * log10(mag);
    if (db >  BODE_DB_LIMIT) return  BODE_DB_LIMIT;
    if (db < -BODE_DB_LIMIT) return -BODE_DB_LIMIT;
    return db;
}

/*************************************************************
 * Function:    root_phase
 * Input:       r (double complex) — a root, w (double) — rad/s
 * Output:      double — phase of (jw - r) in radians, smooth in w
 * Description: A left-hand root climbs from below to +90 degrees.  A
 *              right-hand one goes the other way round, and atan2()
 *              alone would jump by 360 degrees as w passes it.
 **************************************************************/
static double root_phase(double complex r, double w)
{
    double a = creal(r), b = cimag(r);

    if (a <= 0.0) return atan2(w - b, -a);
    return (b > 0.0 ? -M_PI : M_PI) - atan2(w - b, a);
}

/*************************************************************
 * Function:    loop_phase
 * Input:       lp (const Loop*), w (double) — rad/s
 * Output:      double — phase of L(jw), degrees, continuous in w
 **************************************************************/
static double loop_phase(const Loop *lp, double w)
{
    double ph = (lp->leadSign < 0.0) ? -M_PI : 0.0;
    int    k;

    for (k = 0; k < lp->num.deg; k++) ph += root_phase(lp->zero[k], w);
    for (k = 0; k < lp->den.deg; k++) ph -= root_phase(lp->pole[k], w);
    return (ph - w * lp->delay) * BODE_DEG;
}

/*************************************************************
 * Function:    loop_mag_db
 * Input:       lp (const Loop*), w (double) — rad/s
 * Output:      double — size of L(jw) in dB
 **************************************************************/
static double loop_mag_db(const Loop *lp, double w)
{
    return to_db(cabs(loop_at(lp, w)));
}

/* ═══════════════════════════════════════════════════════════
   MARGINS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    find_crossing
 * Input:       fn (function) — loop_mag_db or loop_phase
 *              lp (const Loop*), level (double) — value to hit
 *              w1, w2 (double) — fn - level changes sign between them
 * Output:      double — the frequency, rad/s
 * Description: Halving, on a log scale.  Slow by fashionable
 *              standards and has never once failed to converge.
 **************************************************************/
static double find_crossing(double (*fn)(const Loop *, double), const Loop *lp,
                            double level, double w1, double w2)
{
    int    above = fn(lp, w1) > level;
    double mid   = w1;
    int    k;

    for (k = 0; k < 80; k++)
    {
        mid = sqrt(w1 * w2);
        if ((fn(lp, mid) > level) == above) w1 = mid;
        else                                w2 = mid;
    }
    return mid;
}

/*************************************************************
 * Function:    cmp_freq
 * Input:       a, b (const void*) — two doubles
 * Output:      int — qsort order, smallest first
 **************************************************************/
static int cmp_freq(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;

    return (x > y) - (x < y);
}

/*************************************************************
 * Function:    hunt_grid
 * Input:       lp (const Loop*), lo, hi (double) — rad/s,
 *              outN (int*) — receives the count
 * Output:      double* — frequencies in order, caller frees; NULL if
 *              out of memory
 * Description: Evenly spaced on a log scale, plus a cluster round every
 *              root.  A lightly damped resonance can be far narrower
 *              than the even spacing, and it is precisely the thing
 *              that shouldn't be stepped over.
 **************************************************************/
static double *hunt_grid(const Loop *lp, double lo, double hi, int *outN)
{
    int     even  = (int)(log10(hi / lo) * BODE_PER_DECADE) + 2;
    int     roots = lp->num.deg + lp->den.deg;
    double *w     = malloc((size_t)(even + roots * 21) * sizeof(double));
    int     n = 0, i, k;

    if (!w) return NULL;
    for (i = 0; i < even; i++)
        w[n++] = lo * pow(hi / lo, (double)i / (even - 1));

    for (i = 0; i < roots; i++)
    {
        double complex r = (i < lp->num.deg) ? lp->zero[i] : lp->pole[i - lp->num.deg];
        double at = fabs(cimag(r)), half = fabs(creal(r)), extra;

        /* ten half-widths either side of the peak */
        for (k = -10; k <= 10; k++)
        {
            extra = at + k * half;
            if (extra > lo && extra < hi) w[n++] = extra;
        }
    }
    qsort(w, (size_t)n, sizeof(double), cmp_freq);
    *outN = n;
    return w;
}

/*************************************************************
 * Function:    closed_loop_stable
 * Input:       lp (const Loop*), wc (const double*) — every gain
 *              crossover, rad/s, falling (const int*) — 1 where the
 *              gain is on its way down, nc (int)
 * Output:      int — 1 if every closed loop root is in the left half
 * Description: Without delay the roots of num + den settle it.  Delay
 *              is then dialled up from zero to its real value.  Roots
 *              can only change sides at a gain crossover, at the
 *              delays where the phase there reaches -180 degrees:
 *              out if the gain is falling, back in if it is rising.
 *              Counting those crossings gives the exact answer.
 **************************************************************/
static int closed_loop_stable(const Loop *lp, const double *wc,
                              const int *falling, int nc)
{
    Poly           sum;
    double complex r[BODE_MAX_DEG];
    int            bad = 0, k;

    poly_add(&lp->num, &lp->den, &sum);
    poly_roots(&sum, r);
    for (k = 0; k < sum.deg; k++)
        if (creal(r[k]) > -BODE_EDGE * cabs(r[k]) || r[k] == 0.0) bad++;
    /* num cancelled den's leading term: a root has gone to infinity */
    if (sum.deg < lp->den.deg) bad++;

    if (lp->delay <= 0.0) return bad == 0;

    /* Gain that never drops below 1 at high frequency plus any delay
       at all: an echo that comes back louder every time. */
    if (lp->num.deg == lp->den.deg &&
        fabs(lp->num.c[lp->num.deg]) >= fabs(lp->den.c[lp->den.deg])) return 0;

    for (k = 0; k < nc; k++)
    {
        /* phase left before -180 with no delay, wrapped to (0, 360] */
        double room = fmod(loop_phase(lp, wc[k]) + wc[k] * lp->delay * BODE_DEG + 180.0, 360.0);
        double used = wc[k] * lp->delay * BODE_DEG;

        if (room <= 0.0) room += 360.0;
        /* one pair of roots crosses at "room", and another every turn after */
        if (used >= room)
            bad += (falling[k] ? 2 : -2) * ((int)((used - room) / 360.0) + 1);
    }
    return bad == 0;
}

/*************************************************************
 * Function:    note_gain_room
 * Input:       m (Margins*), room (double) — dB from here to a gain of 1
 *              w (double) — rad/s where the phase is -180
 * Output:      void — keeps it if it is the tightest seen so far
 **************************************************************/
static void note_gain_room(Margins *m, double room, double w)
{
    if (room >= 0.0 && room < m->gmUp)  { m->gmUp  = room; m->wUp  = w; }
    if (room <  0.0 && room > m->gmLow) { m->gmLow = room; m->wLow = w; }
}

/*************************************************************
 * Function:    find_margins
 * Input:       lp (const Loop*), lo, hi (double) — rad/s to search
 *              m (Margins*) — filled in
 * Output:      int — 1, or 0 if out of memory
 * Description: Walks up the frequencies noting every place the gain
 *              passes 1 (0 dB) and every place the phase passes -180
 *              (or a full turn from it), and keeps the tightest.
 **************************************************************/
static int find_margins(const Loop *lp, double lo, double hi, Margins *m)
{
    int     n, i, nc = 0;
    double *w = hunt_grid(lp, lo, hi, &n);
    double *wc;
    int    *falling;
    double  mag, magPrev, ph, phPrev;

    m->gmUp = BODE_NO_LIMIT;   m->wUp  = BODE_NONE;
    m->gmLow = -BODE_NO_LIMIT; m->wLow = BODE_NONE;
    m->pm   = BODE_NO_LIMIT;   m->wc   = BODE_NONE;
    m->dm   = BODE_NONE;

    wc      = w ? malloc((size_t)n * sizeof(double)) : NULL;
    falling = w ? malloc((size_t)n * sizeof(int))    : NULL;
    if (!w || !wc || !falling) { free(w); free(wc); free(falling); return 0; }

    magPrev = loop_mag_db(lp, w[0]);
    phPrev  = loop_phase(lp, w[0]);
    for (i = 1; i < n; i++)
    {
        if (w[i] <= w[i - 1]) continue;
        mag = loop_mag_db(lp, w[i]);
        ph  = loop_phase(lp, w[i]);

        /* ── gain passes 0 dB: phase margin is what's left to -180 ── */
        if ((mag > 0.0) != (magPrev > 0.0))
        {
            double at   = find_crossing(loop_mag_db, lp, 0.0, w[i - 1], w[i]);
            double left = remainder(loop_phase(lp, at) + 180.0, 360.0);
            double lag  = (left > 0.0) ? left : left + 360.0;
            double dm   = lag / BODE_DEG / at;

            wc[nc]        = at;
            falling[nc++] = magPrev > 0.0;
            if (fabs(left) < fabs(m->pm))      { m->pm = left; m->wc = at; }
            if (m->dm < 0.0 || dm < m->dm)     m->dm = dm;
        }

        /* ── phase passes -180, or -540, or +180...: gain margin is
              how far the gain is from 1 there ── */
        if (fabs(ph - phPrev) < 180.0 &&
            floor((ph + 180.0) / 360.0) != floor((phPrev + 180.0) / 360.0))
        {
            double level = 360.0 * floor((fmax(ph, phPrev) + 180.0) / 360.0) - 180.0;
            double at    = find_crossing(loop_phase, lp, level, w[i - 1], w[i]);
            double room  = -loop_mag_db(lp, at);

            /* an undamped resonance flips the phase in no distance at
               all; that isn't a crossing, it's a teleport */
            if (fabs(loop_phase(lp, at) - level) < 0.01)
            {
                note_gain_room(m, room, at);
            }
        }
        magPrev = mag;
        phPrev  = ph;
    }

    /* ── the two ends of the axis, which no grid ever reaches.  A gain
          that is negative at a standstill, or at infinite frequency,
          is sitting at -180 degrees there ── */
    if (lp->den.c[0] != 0.0 && lp->num.c[0] / lp->den.c[0] < 0.0)
        note_gain_room(m, -to_db(fabs(lp->num.c[0] / lp->den.c[0])), 0.0);
    if (lp->num.deg == lp->den.deg && lp->delay <= 0.0 && lp->leadSign < 0.0)
        note_gain_room(m, -to_db(fabs(lp->num.c[lp->num.deg] / lp->den.c[lp->den.deg])),
                       INFINITY);

    m->stable = closed_loop_stable(lp, wc, falling, nc);
    free(w);
    free(wc);
    free(falling);
    return 1;
}

/*************************************************************
 * Function:    stable_with_gain
 * Input:       lp (const Loop*), factor (double) — multiplies the gain
 *              lo, hi (double) — rad/s to search
 * Output:      int — 1 if the closed loop would then be stable
 * Description: Checks advice before giving it.
 **************************************************************/
static int stable_with_gain(const Loop *lp, double factor, double lo, double hi)
{
    Loop    trial = *lp;
    Margins m;
    int     k;

    for (k = 0; k <= trial.num.deg; k++) trial.num.c[k] *= factor;
    return find_margins(&trial, lo, hi, &m) && m.stable;
}

/* ═══════════════════════════════════════════════════════════
   HELPERS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    named_poly
 * Input:       args (const char*), key (const char*) — "num" or "den"
 *              out (Poly*) — filled in, constant term first
 *              found (int*) — set to 1 if key= was there
 * Output:      int — 1, or 0 (with a message) if the list is no good
 * Description: Accepts [1, 2, 3], a $matrix or a plain number.  The
 *              list is written highest power first, as in textbooks:
 *              [1, 2, 3] is s^2 + 2s + 3.
 **************************************************************/
static int named_poly(const char *args, const char *key, Poly *out, int *found)
{
    size_t  keyLen = strlen(key);
    char    name[32] = { 0 };
    Matrix *m = NULL;
    int     n, k, i;

    /* find key= at the start of a word */
    while (*args)
    {
        while (*args && isspace(*args)) args++;
        if (strncmp(args, key, keyLen) == 0 && args[keyLen] == '=') break;
        while (*args && !isspace(*args)) args++;
    }
    if (!*args) return 1;                    /* not given: leave the default */
    *found = 1;
    expr   = args + keyLen + 1;

    /* a $name may be a matrix or a number; everything else says so itself */
    if (*expr == '$')
        for (i = 0; i < 31 && (isalnum(expr[i + 1]) || expr[i + 1] == '_'); i++)
            name[i] = expr[i + 1];

    memset(out, 0, sizeof(*out));
    if (*expr != '[' && !is_mat_var(name))
    {
        out->c[0] = parse_comparison();
        return 1;
    }

    m = parse_mat_expr();
    if (!m)
    {
        printf("  bode: I couldn't read %s.  Write it like %s=[1, 2, 3]\n", key, key);
        return 0;
    }
    n = m->rows * m->cols;
    if (n > BODE_MAX_DEG + 1)
    {
        printf("  bode: %s has %d numbers in it; the most I can take is %d\n",
               key, n, BODE_MAX_DEG + 1);
        mat_free(m);
        return 0;
    }
    out->deg = n - 1;
    for (k = 0; k < n; k++) out->c[n - 1 - k] = m->data[k];
    mat_free(m);
    poly_trim(out);
    return 1;
}

/*************************************************************
 * Function:    note_corner
 * Input:       w (double) — rad/s, lo, hi (double*) — range so far
 * Output:      void — widens the range to include w
 **************************************************************/
static void note_corner(double w, double *lo, double *hi)
{
    if (!(w > 0.0) || !isfinite(w)) return;
    if (*lo <= 0.0 || w < *lo) *lo = w;
    if (w > *hi)               *hi = w;
}

/*************************************************************
 * Function:    fmt_where
 * Input:       out (char*), len (size_t), w (double) — rad/s
 * Output:      void — "read at 2.5 Hz", or words for the ends of the axis
 **************************************************************/
static void fmt_where(char *out, size_t len, double w)
{
    if (w == 0.0)        snprintf(out, len, "read at a standstill");
    else if (isinf(w))   snprintf(out, len, "read at very high frequency");
    else                 snprintf(out, len, "read at %.4g Hz", w / BODE_TWO_PI);
}

/*************************************************************
 * Function:    bode_store
 * Input:       name (const char*) — matrix variable, no '$'
 *              data (const double*), n (int)
 * Output:      void — a new column vector, owned by the store
 **************************************************************/
static void bode_store(const char *name, const double *data, int n)
{
    Matrix *m = mat_new(n, 1);

    memcpy(m->data, data, (size_t)n * sizeof(double));
    set_mat_var(name, m);
}

/*************************************************************
 * Function:    bode_usage
 * Input:       void
 * Output:      void — prints the full usage text
 **************************************************************/
static void bode_usage(void)
{
    printf(
        "\n  Frequency response of a control loop (Bode plot)\n"
        "  ──────────────────────────────────────────────────────────\n"
        "  bode system=pid     a PID controller on the plant \"pid sim\" uses\n"
        "    gain   plant gain                           (1)\n"
        "    tau    plant time constant      s           (1)\n"
        "    delay  dead time in the loop    s           (0.1)\n"
        "\n"
        "  bode system=motor   the speed loop of the \"bldc\" command\n"
        "    Kt     torque constant          N·m/A       (0.05)\n"
        "    J      inertia                  kg·m²       (5e-5)\n"
        "    B      viscous friction         N·m·s/rad   (1e-5)\n"
        "    bwi    current loop bandwidth   Hz          (1000)\n"
        "    bws    speed loop bandwidth     Hz          (50)\n"
        "\n"
        "  bode system=custom  num=[..] den=[..]\n"
        "    lists of numbers, highest power of s first:\n"
        "    den=[1, 2, 3] means s^2 + 2s + 3\n"
        "\n"
        "  Controller, for any of them:  Kp + Ki/s + Kd*s\n"
        "    Kp Ki Kd   pid:    3, 2, 0\n"
        "               motor:  worked out from bws, as bldc does\n"
        "               custom: 1, 0, 0  (your system on its own)\n"
        "  Any of them can also take\n"
        "    delay  dead time in the loop    s           (0 unless pid)\n"
        "    boost  turn all three gains up  dB          (0)\n"
        "    fmin   lowest frequency         Hz          (picked to suit)\n"
        "    fmax   highest frequency        Hz          (picked to suit)\n"
        "    The range is rounded out to whole powers of ten.\n"
        "\n"
        "  -> $bode_stable $bode_gm $bode_fpc $bode_gmlow $bode_pm $bode_fc\n"
        "     $bode_dm $bode_ms $bode_bw $bode_peak $bode_boost\n"
        "     $bode_usedKp $bode_usedKi $bode_usedKd\n"
        "     (a margin of 999 = nothing limits it; -1 elsewhere = none)\n"
        "  -> vectors $bode_f $bode_lf $bode_mag $bode_phase $bode_re $bode_im\n"
        "     $bode_cl\n"
        "  ──────────────────────────────────────────────────────────\n\n");
}

/* ═══════════════════════════════════════════════════════════
   PUBLIC — run_bode
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    run_bode
 * Input:       args (const char*) — everything after "bode"
 * Output:      void — prints a report, stores $bode_* variables
 * Description: Builds the loop, finds its margins, then samples it
 *              for plotting.
 **************************************************************/
void run_bode(const char *args)
{
    /* ── settings.  Kp and friends start as "not given" since their
          defaults depend on the system ── */
    char   system[16] = "pid";
    double gain = 1.0, tau = 1.0, delay = 0.0;
    double Kt = 0.05, J = 5e-5, B = 1e-5, bwi = 1000.0, bws = 50.0;
    double Kp = 1.0, Ki = 0.0, Kd = 0.0, fmin = 0.0, fmax = 0.0, boostDb = 0.0;
    int    found = 0, gotNum = 0, gotDen = 0;

    /* ── the loop ── */
    Poly    cNum = { 0 }, cDen = { 0 }, gNum = { 0 }, gDen = { 0 }, lag, tmp;
    Loop    lp;
    Margins m;
    double  lo = 0.0, hi = 0.0, huntLo, huntHi, wi, room, cut, boost;
    char    where[48];
    int     k;

    /* ── sampled traces ── */
    double *f, *lf, *mag, *ph, *re, *im, *cl;
    double  dcl, peak = -BODE_DB_LIMIT, ms = 0.0, bw = BODE_NONE;
    double  decLo, decHi, w;
    double complex L;

    while (*args && isspace(*args)) args++;
    if (*args == '?') { bode_usage(); return; }

    parse_named_string_param(args, "system", system, sizeof(system));

    /* ═══════════ the system being controlled ═══════════ */
    if (strcmp(system, "pid") == 0)
    {
        Kp = 3.0;  Ki = 2.0;  delay = 0.1;
        parse_named_param(args, "gain", &gain, &found);
        parse_named_param(args, "tau",  &tau,  &found);
        if (gain == 0.0) { printf("  bode: The plant gain can't be zero\n");               return; }
        if (tau  <  0.0) { printf("  bode: The plant time constant can't be negative\n");  return; }
        gNum.c[0] = gain;
        gDen.c[0] = 1.0;  gDen.c[1] = tau;  gDen.deg = 1;
        poly_trim(&gDen);
    }
    else if (strcmp(system, "motor") == 0)
    {
        parse_named_param(args, "Kt",  &Kt,  &found);
        parse_named_param(args, "J",   &J,   &found);
        parse_named_param(args, "B",   &B,   &found);
        parse_named_param(args, "bwi", &bwi, &found);
        parse_named_param(args, "bws", &bws, &found);
        if (Kt <= 0.0) { printf("  bode: Torque constant (Kt) must be above zero\n"); return; }
        if (J  <= 0.0) { printf("  bode: Inertia (J) must be above zero\n");          return; }
        if (B  <  0.0) { printf("  bode: Friction (B) can't be negative\n");          return; }
        if (bwi <= 0.0 || bws <= 0.0)
        {
            printf("  bode: Both loop bandwidths (bwi, bws) must be above zero\n");
            return;
        }
        bldc_speed_gains(J, Kt, bws, &Kp, &Ki);

        /* the shaft: torque in, speed out... */
        gNum.c[0] = Kt;
        gDen.c[0] = B;  gDen.c[1] = J;  gDen.deg = 1;
        /* ...and the current loop, which takes a moment to do as it's told */
        wi = BODE_TWO_PI * bwi;
        memset(&lag, 0, sizeof(lag));
        lag.c[0] = 1.0;  lag.c[1] = 1.0 / wi;  lag.deg = 1;
        poly_mul(&gDen, &lag, &tmp);
        gDen = tmp;
    }
    else if (strcmp(system, "custom") == 0)
    {
        gNum.c[0] = 1.0;
        if (!named_poly(args, "num", &gNum, &gotNum)) return;
        if (!named_poly(args, "den", &gDen, &gotDen)) return;
        if (!gotDen)
        {
            printf("  bode: A custom system needs den, for example  num=[1] den=[1, 2, 1]\n");
            return;
        }
        if (gNum.deg == 0 && gNum.c[0] == 0.0) { printf("  bode: num can't be all zeros\n"); return; }
        if (gDen.deg == 0 && gDen.c[0] == 0.0) { printf("  bode: den can't be all zeros\n"); return; }
    }
    else
    {
        printf("  bode: system must be pid, motor or custom — not \"%s\"\n", system);
        return;
    }

    /* ═══════════ the controller:  Kp + Ki/s + Kd s ═══════════ */
    parse_named_param(args, "Kp",    &Kp,    &found);
    parse_named_param(args, "Ki",    &Ki,    &found);
    parse_named_param(args, "Kd",    &Kd,    &found);
    parse_named_param(args, "delay", &delay, &found);
    parse_named_param(args, "fmin",  &fmin,  &found);
    parse_named_param(args, "fmax",  &fmax,  &found);
    parse_named_param(args, "boost", &boostDb, &found);
    if (Kp == 0.0 && Ki == 0.0 && Kd == 0.0)
    {
        printf("  bode: With Kp, Ki and Kd all zero there is no controller to look at\n");
        return;
    }
    if (delay < 0.0) { printf("  bode: The delay can't be negative\n"); return; }
    if (fmin < 0.0 || fmax < 0.0 || (fmin > 0.0 && fmax > 0.0 && fmax <= fmin))
    {
        printf("  bode: fmin and fmax must be above zero, with fmax the bigger one\n");
        return;
    }

    /* the gain knob: turns the whole controller up or down together */
    Kp *= pow(10.0, boostDb / 20.0);
    Ki *= pow(10.0, boostDb / 20.0);
    Kd *= pow(10.0, boostDb / 20.0);

    if (Ki != 0.0)
    {
        cNum.c[0] = Ki;  cNum.c[1] = Kp;  cNum.c[2] = Kd;  cNum.deg = 2;
        cDen.c[1] = 1.0; cDen.deg = 1;
    }
    else
    {
        cNum.c[0] = Kp;  cNum.c[1] = Kd;  cNum.deg = 1;
        cDen.c[0] = 1.0;
    }
    poly_trim(&cNum);

    /* ═══════════ the open loop ═══════════ */
    memset(&lp, 0, sizeof(lp));
    if (!poly_mul(&cNum, &gNum, &lp.num) || !poly_mul(&cDen, &gDen, &lp.den))
    {
        printf("  bode: That is too big: the loop can hold powers of s up to %d\n", BODE_MAX_DEG);
        return;
    }
    if (lp.num.deg > lp.den.deg)
    {
        printf("  bode: This loop's gain would keep growing with frequency for ever, which\n"
               "        nothing real does.  %s\n",
               Kd != 0.0 ? "Set Kd to 0, or give den a higher power of s."
                         : "Give den at least as many numbers as num.");
        return;
    }
    lp.delay    = delay;
    lp.leadSign = lp.num.c[lp.num.deg] * lp.den.c[lp.den.deg];
    poly_roots(&lp.num, lp.zero);
    poly_roots(&lp.den, lp.pole);

    /* ── where things happen: every root is a corner on the plot ── */
    for (k = 0; k < lp.num.deg; k++) note_corner(cabs(lp.zero[k]), &lo, &hi);
    for (k = 0; k < lp.den.deg; k++) note_corner(cabs(lp.pole[k]), &lo, &hi);
    if (delay > 0.0) note_corner(1.0 / delay, &lo, &hi);
    /* a high gain can cross 1 far outside the corners: follow the
       straight lines the plot turns into at each end, and see where
       they get there */
    k = lp.den.deg - lp.num.deg;
    if (k > 0)
        note_corner(pow(fabs(lp.num.c[lp.num.deg] / lp.den.c[lp.den.deg]), 1.0 / k), &lo, &hi);
    for (k = 0; lp.den.c[k] == 0.0; k++) ;
    if (k > 0 && lp.num.c[0] != 0.0)
        note_corner(pow(fabs(lp.num.c[0] / lp.den.c[k]), 1.0 / k), &lo, &hi);
    if (hi <= 0.0) lo = hi = 1.0;            /* pure gain or integrator: start anywhere */

    huntLo = lo / BODE_WIDEN;
    huntHi = hi * BODE_WIDEN;
    if (!find_margins(&lp, huntLo, huntHi, &m))
    {
        printf("  bode: out of memory\n");
        return;
    }

    /* ── the range to show: the corners and both margins, with some
          air round them, out to whole powers of ten ── */
    note_corner(m.wc,  &lo, &hi);
    note_corner(m.wUp, &lo, &hi);
    note_corner(m.wLow, &lo, &hi);
    room  = 3.0 * BODE_TWO_PI;
    decLo = floor(log10(fmin > 0.0 ? fmin * 1.0000001 : lo / room));
    decHi = ceil (log10(fmax > 0.0 ? fmax / 1.0000001 : hi * 3.0 / BODE_TWO_PI));
    if (decHi <= decLo) decHi = decLo + 1.0;

    /* ═══════════ sample it ═══════════ */
    f   = malloc(BODE_POINTS * sizeof(double));  lf = malloc(BODE_POINTS * sizeof(double));
    mag = malloc(BODE_POINTS * sizeof(double));  ph = malloc(BODE_POINTS * sizeof(double));
    re  = malloc(BODE_POINTS * sizeof(double));  im = malloc(BODE_POINTS * sizeof(double));
    cl  = malloc(BODE_POINTS * sizeof(double));
    if (!f || !lf || !mag || !ph || !re || !im || !cl)
    {
        printf("  bode: out of memory\n");
        free(f); free(lf); free(mag); free(ph); free(re); free(im); free(cl);
        return;
    }
    for (k = 0; k < BODE_POINTS; k++)
    {
        lf[k]  = decLo + (decHi - decLo) * k / (BODE_POINTS - 1);
        f[k]   = pow(10.0, lf[k]);
        w      = BODE_TWO_PI * f[k];
        L      = loop_at(&lp, w);
        mag[k] = to_db(cabs(L));
        ph[k]  = loop_phase(&lp, w);
        re[k]  = creal(L);
        im[k]  = cimag(L);
        cl[k]  = to_db(cabs(L / (1.0 + L)));

        /* worst case for disturbances: how near L comes to -1 */
        if (1.0 / cabs(1.0 + L) > ms) ms = 1.0 / cabs(1.0 + L);
        if (cl[k] > peak) peak = cl[k];
    }

    /* ── bandwidth: where the closed loop last leaves -3 dB of its
          low frequency value ── */
    dcl = cl[0];
    for (k = BODE_POINTS - 1; k > 0 && bw < 0.0; k--)
        if (cl[k] < dcl - 3.0103 && cl[k - 1] >= dcl - 3.0103)
            bw = pow(10.0, lf[k - 1] + (lf[k] - lf[k - 1]) *
                           (cl[k - 1] - dcl + 3.0103) / (cl[k - 1] - cl[k]));

    /* An unstable loop has no steady state to have a bandwidth in. */
    if (!m.stable) { bw = BODE_NONE; ms = BODE_NONE; peak = BODE_NONE; m.dm = BODE_NONE; }

    /* ═══════════ report ═══════════ */
    printf("\n  Frequency Response — %s\n",
           strcmp(system, "pid")   == 0 ? "PID Loop" :
           strcmp(system, "motor") == 0 ? "Brushless Motor Speed Loop" : "Custom System");
    printf("  ──────────────────────────────────────────────────────────\n");
    if (strcmp(system, "pid") == 0)
        printf("  Plant       : gain=%g  tau=%g s\n", gain, tau);
    else if (strcmp(system, "motor") == 0)
        printf("  Motor       : Kt=%g N·m/A  J=%g kg·m²  B=%g  current loop %g Hz\n", Kt, J, B, bwi);
    else
    {
        printf("  num         :");
        for (k = gNum.deg; k >= 0; k--) printf(" %g", gNum.c[k]);
        printf("\n  den         :");
        for (k = gDen.deg; k >= 0; k--) printf(" %g", gDen.c[k]);
        printf("   (highest power of s first)\n");
    }
    printf("  Controller  : Kp=%g  Ki=%g  Kd=%g\n", Kp, Ki, Kd);
    printf("  Delay       : %g s\n", delay);
    printf("  ──────────────────────────────────────────────────────────\n");
    printf("  Closed loop : %s\n", m.stable ? "STABLE" : "UNSTABLE");

    if (m.wc > 0.0)
        printf("  Phase margin               : %.4g deg  at %.4g Hz\n", m.pm, m.wc / BODE_TWO_PI);
    else
        printf("  Phase margin               : no limit (the gain never passes 1)\n");
    if (m.stable)
    {
        if (m.wUp >= 0.0)
        {
            fmt_where(where, sizeof(where), m.wUp);
            printf("  Gain can rise by           : %.4g dB  (x%.4g)  %s\n",
                   m.gmUp, pow(10.0, m.gmUp / 20.0), where);
        }
        else
            printf("  Gain can rise by           : no limit\n");
        if (m.wLow >= 0.0)
        {
            fmt_where(where, sizeof(where), m.wLow);
            printf("  Gain can fall by           : %.4g dB  (x%.4g)  %s\n",
                   -m.gmLow, pow(10.0, m.gmLow / 20.0), where);
        }
    }
    if (m.stable)
    {
        if (m.dm >= 0.0) printf("  Extra delay it can take    : %.4g s\n", m.dm);
        printf("  Peak sensitivity           : %.3g   (under 2 is comfortable)\n", ms);
        if (bw >= 0.0) printf("  Closed loop bandwidth      : %.4g Hz\n", bw);
        printf("  Closed loop peak           : %.3g dB\n", peak);
    }
    printf("  ──────────────────────────────────────────────────────────\n");

    /* ── what it means, for people with a machine to fix ── */
    if (!m.stable)
    {
        /* just inside each edge: would less gain, or more, do it? */
        cut   = pow(10.0, m.gmLow / 20.0);
        boost = pow(10.0, m.gmUp  / 20.0);
        if (m.wc > 0.0 && fabs(m.pm) < 1e-6)
            printf("  This loop sits exactly on the edge: it would ring for ever.\n");
        else
            printf("  This loop will not settle: any nudge grows.\n");
        if (m.wLow >= 0.0 && stable_with_gain(&lp, cut * 0.99, huntLo, huntHi))
            printf("  Cutting the gain to below x%.4g of what it is would fix it.\n", cut);
        else if (m.wUp >= 0.0 && stable_with_gain(&lp, boost * 1.01, huntLo, huntHi))
            printf("  Raising the gain to above x%.4g of what it is would fix it.\n", boost);
        else
            printf("  Changing the gain alone may not fix it.  Try some Kd, or less delay.\n");
    }
    else if (ms > 2.0)
        printf("  Stable, but not by much.  Expect overshoot and ringing; lower gains\n"
               "  or less delay would calm it.\n");
    else
        printf("  Stable with room to spare.\n");
    printf("\n");

    /* ═══════════ store ═══════════ */
    /* An unstable loop's gain margin is the nearer edge, signed: below
       zero means the gain is already that far past it. */
    if (!m.stable && -m.gmLow < m.gmUp) { m.gmUp = m.gmLow; m.wUp = m.wLow; }
    set_var("bode_stable", m.stable);
    set_var("bode_gm",     m.gmUp);
    set_var("bode_fpc",    m.wUp >= 0.0 && isfinite(m.wUp) ? m.wUp / BODE_TWO_PI : BODE_NONE);
    set_var("bode_gmlow",  m.gmLow);
    set_var("bode_pm",     m.pm);
    set_var("bode_fc",     m.wc   > 0.0 ? m.wc   / BODE_TWO_PI : BODE_NONE);
    set_var("bode_dm",     m.dm);
    set_var("bode_ms",     ms);
    set_var("bode_bw",     bw);
    set_var("bode_peak",   peak);
    set_var("bode_boost",  boostDb);
    set_var("bode_usedKp",   Kp);
    set_var("bode_usedKi",   Ki);
    set_var("bode_usedKd",   Kd);
    bode_store("bode_f",     f,   BODE_POINTS);
    bode_store("bode_lf",    lf,  BODE_POINTS);
    bode_store("bode_mag",   mag, BODE_POINTS);
    bode_store("bode_phase", ph,  BODE_POINTS);
    bode_store("bode_re",    re,  BODE_POINTS);
    bode_store("bode_im",    im,  BODE_POINTS);
    bode_store("bode_cl",    cl,  BODE_POINTS);

    free(f); free(lf); free(mag); free(ph); free(re); free(im); free(cl);
}
