#include "parse.h"
#include "matrix.h"
#include "mathfuncs.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ───────────────────────────────────────────────────────────
   Internal helpers
   ─────────────────────────────────────────────────────────── */

static int elem_count(const Matrix *v) { return v->rows * v->cols; }

static int cmp_double(const void *a, const void *b)
{
    double da = *(const double *)a;
    double db = *(const double *)b;
    return (da > db) - (da < db);
}

/* One value plus where it came from. Sorting forgets where things were,
   so each value carries its own return address. */
typedef struct {
    double value;
    int    position;    /* counted from 1, for humans */
} RankedValue;

/*************************************************************
 * Function:    cmp_ranked_desc
 * Input:       a (const void*) — first RankedValue
 *              b (const void*) — second RankedValue
 * Output:      int — negative if a sorts first, positive if b does
 * Description: qsort ordering for vf_top: largest value first. Equal
 *              values keep their original order, and NaNs go last.
 *************************************************************/
static int cmp_ranked_desc(const void *a, const void *b)
{
    const RankedValue *ra = a;
    const RankedValue *rb = b;
    int aIsNan = isnan(ra->value) != 0;
    int bIsNan = isnan(rb->value) != 0;

    /* NaN compares false with everything, itself included, which would
       leave qsort in an existential crisis. Send it to the back. */
    if (aIsNan != bIsNan) return aIsNan - bIsNan;

    if (!aIsNan)
    {
        if (ra->value > rb->value) return -1;
        if (ra->value < rb->value) return  1;
    }

    /* A tie: qsort promises nothing here, so whoever came first wins. */
    return (ra->position > rb->position) - (ra->position < rb->position);
}

/* ───────────────────────────────────────────────────────────
   Vector -> scalar
   ─────────────────────────────────────────────────────────── */

/*************************************************************
 * Function:    vf_sum
 * Input:       v (const Matrix*) — matrix treated as flat array
 * Output:      double — sum of all elements
 *************************************************************/
double vf_sum(const Matrix *v)
{
    int    n = elem_count(v);
    double s = 0.0;
    int    i;
    for (i = 0; i < n; i++) s += v->data[i];
    return s;
}

/*************************************************************
 * Function:    vf_mean
 * Input:       v (const Matrix*) — matrix treated as flat array
 * Output:      double — arithmetic mean; 0 if empty
 *************************************************************/
double vf_mean(const Matrix *v)
{
    int n = elem_count(v);
    return (n > 0) ? vf_sum(v) / n : 0.0;
}

/*************************************************************
 * Function:    vf_median
 * Input:       v (const Matrix*) — matrix treated as flat array
 * Output:      double — median; 0 if empty
 * Description: Sorts a temporary copy so the original is not mutated.
 *              Returns the middle element (odd n) or the mean of the
 *              two middle elements (even n).
 *************************************************************/
double vf_median(const Matrix *v)
{
    int     n = elem_count(v);
    double *tmp;
    double  result;

    if (n <= 0) return 0.0;
    tmp = malloc(n * sizeof(double));
    if (!tmp) return 0.0;
    memcpy(tmp, v->data, n * sizeof(double));
    qsort(tmp, n, sizeof(double), cmp_double);
    result = (n % 2 == 1) ? tmp[n / 2]
                           : (tmp[n / 2 - 1] + tmp[n / 2]) * 0.5;
    free(tmp);
    return result;
}

/*************************************************************
 * Function:    vf_var
 * Input:       v (const Matrix*) — matrix treated as flat array
 * Output:      double — population variance; 0 if fewer than 1 element
 * Description: Two-pass method: compute mean first, then sum squared
 *              deviations.  More numerically stable than the single-pass form.
 *************************************************************/
double vf_var(const Matrix *v)
{
    int    n = elem_count(v);
    double m, acc;
    int    i;

    if (n < 1) return 0.0;
    m   = vf_mean(v);
    acc = 0.0;
    for (i = 0; i < n; i++)
    {
        double d = v->data[i] - m;
        acc += d * d;
    }
    return acc / n;
}

/*************************************************************
 * Function:    vf_std
 * Input:       v (const Matrix*) — matrix treated as flat array
 * Output:      double — population standard deviation
 *************************************************************/
double vf_std(const Matrix *v) { return sqrt(vf_var(v)); }

/*************************************************************
 * Function:    vf_min
 * Input:       v (const Matrix*) — matrix treated as flat array
 * Output:      double — smallest element; 0 if empty
 *************************************************************/
double vf_min(const Matrix *v)
{
    int    n = elem_count(v);
    double m;
    int    i;

    if (n <= 0) return 0.0;
    m = v->data[0];
    for (i = 1; i < n; i++) if (v->data[i] < m) m = v->data[i];
    return m;
}

/*************************************************************
 * Function:    vf_max
 * Input:       v (const Matrix*) — matrix treated as flat array
 * Output:      double — largest element; 0 if empty
 *************************************************************/
double vf_max(const Matrix *v)
{
    int    n = elem_count(v);
    double m;
    int    i;

    if (n <= 0) return 0.0;
    m = v->data[0];
    for (i = 1; i < n; i++) if (v->data[i] > m) m = v->data[i];
    return m;
}

/*************************************************************
 * Function:    vf_norm
 * Input:       v (const Matrix*) — matrix treated as flat array
 * Output:      double — L2 (Euclidean) norm: sqrt(sum of squares)
 *************************************************************/
double vf_norm(const Matrix *v)
{
    int    n = elem_count(v);
    double s = 0.0;
    int    i;
    for (i = 0; i < n; i++) s += v->data[i] * v->data[i];
    return sqrt(s);
}

/*************************************************************
 * Function:    vf_entropy
 * Input:       v (const Matrix*) — matrix treated as flat array; values
 *              must be zero or positive, with a total above zero
 * Output:      double — Shannon entropy in nats (natural log), from 0 to
 *              ln(element count); NaN, with a message, for bad input
 * Description: Treats each value as a share of the total, so the input
 *              need not add up to 1. Gives 0 when one element holds
 *              everything and ln(n) when all n elements are equal.
 *              exp(entropy) is the "effective number" of elements;
 *              divide by log(2) for bits.
 *************************************************************/
double vf_entropy(const Matrix *v)
{
    int    n       = elem_count(v);
    double total   = vf_sum(v);
    double entropy = 0.0;
    int    i;

    /* A negative share of a total has no meaning, outside of accounting. */
    if (vf_min(v) < 0.0)
    {
        printf("entropy: every value must be zero or positive\n");
        return NAN;
    }

    /* Catches an all-zero list, and any NaN or infinity in the total. */
    if (!isfinite(total) || total <= 0.0)
    {
        printf("entropy: the values must add up to a normal number above zero\n");
        return NAN;
    }

    /* Sum -p*ln(p). An empty share adds nothing (the limit of p*ln(p) is
       0), but log(0) is -infinity, so p must be skipped, not trusted. */
    for (i = 0; i < n; i++)
    {
        double p = v->data[i] / total;
        if (p > 0.0) entropy -= p * log(p);
    }
    return entropy;
}

/* ───────────────────────────────────────────────────────────
   Vector -> matrix
   ─────────────────────────────────────────────────────────── */

/*************************************************************
 * Function:    vf_top
 * Input:       v     (const Matrix*) — matrix treated as flat array
 *              count (double)        — how many values to return; any
 *                                      fraction is dropped
 * Output:      Matrix* — one row per value: column 1 is the value and
 *              column 2 its position, counted from 1. NULL, with a
 *              message, if count is below 1 or memory runs out.
 * Description: Returns the largest values, biggest first. Ties keep their
 *              original order. Asking for more values than exist returns
 *              them all. The original is not changed. In a matrix with
 *              several rows, positions run along each row in turn.
 *              Caller owns the returned matrix.
 *************************************************************/
Matrix *vf_top(const Matrix *v, double count)
{
    int          n = elem_count(v);
    int          keep;
    int          i;
    RankedValue *ranked;
    Matrix      *top;

    /* Written as !(>=) so that a NaN count is turned away too. */
    if (!(count >= 1.0))
    {
        printf("vtop: ask for at least 1 value, as in vtop($v, 3)\n");
        return NULL;
    }

    /* Cap while still a double: squeezing 1e300 into an int is undefined
       behaviour, and C is under no obligation to be funny about it. */
    keep = (count >= n) ? n : (int)count;

    ranked = malloc(n * sizeof(RankedValue));
    if (!ranked)
    {
        printf("vtop: not enough memory\n");
        return NULL;
    }

    /* Label every value with its position, then sort biggest first. */
    for (i = 0; i < n; i++)
    {
        ranked[i].value    = v->data[i];
        ranked[i].position = i + 1;
    }
    qsort(ranked, n, sizeof(RankedValue), cmp_ranked_desc);

    /* Copy out only the winners. */
    top = mat_new(keep, 2);
    for (i = 0; i < keep; i++)
    {
        MAT(top, i, 0) = ranked[i].value;
        MAT(top, i, 1) = ranked[i].position;
    }
    free(ranked);
    return top;
}

/* ───────────────────────────────────────────────────────────
   Vector generators
   ─────────────────────────────────────────────────────────── */

/*************************************************************
 * Function:    vf_linspace
 * Input:       a (double) — start value
 *              b (double) — end value (inclusive)
 *              n (int)    — number of elements (clamped to >= 2)
 * Output:      Matrix* — column vector of n evenly-spaced values
 * Description: Produces the same sequence as MATLAB/NumPy linspace.
 *              When n==1 the single element equals a.
 *              Caller owns the returned matrix.
 *************************************************************/
Matrix *vf_linspace(double a, double b, int n)
{
    Matrix *v;
    int     i;

    if (n < 1) n = 1;
    v = mat_new(n, 1);
    if (n == 1) { v->data[0] = a; return v; }
    for (i = 0; i < n; i++)
        v->data[i] = a + (b - a) * i / (n - 1);
    return v;
}

/*************************************************************
 * Function:    vf_zeros
 * Input:       n (int) — number of elements
 * Output:      Matrix* — n-element column vector of zeros
 * Description: mat_new already zero-initialises via calloc.
 *              Caller owns the returned matrix.
 *************************************************************/
Matrix *vf_zeros(int n)
{
    if (n < 1) n = 1;
    return mat_new(n, 1);   /* calloc zero-fills */
}

/*************************************************************
 * Function:    vf_ones
 * Input:       n (int) — number of elements
 * Output:      Matrix* — n-element column vector of ones
 *              Caller owns the returned matrix.
 *************************************************************/
Matrix *vf_ones(int n)
{
    Matrix *v;
    int     i;

    if (n < 1) n = 1;
    v = mat_new(n, 1);
    for (i = 0; i < n; i++) v->data[i] = 1.0;
    return v;
}

/* ───────────────────────────────────────────────────────────
   Interpolation
   ─────────────────────────────────────────────────────────── */

/*************************************************************
 * Function:    vf_interp
 * Input:       xv (const Matrix*) — monotonically increasing x knots
 *              yv (const Matrix*) — corresponding y values (same length)
 *              x  (double)        — query point
 * Output:      double — linearly interpolated y at x
 * Description: Clamps to the first/last y value when x is outside the
 *              knot range.  Assumes xv is sorted ascending — no check
 *              is performed.  Element counts are taken from xv; yv must
 *              be at least as long.
 *************************************************************/
double vf_interp(const Matrix *xv, const Matrix *yv, double x)
{
    int    n = elem_count(xv);
    int    i;
    double t;

    if (n <= 0) return 0.0;
    if (n == 1) return yv->data[0];
    if (x <= xv->data[0])   return yv->data[0];
    if (x >= xv->data[n-1]) return yv->data[n-1];

    for (i = 0; i < n - 1; i++)
    {
        if (x >= xv->data[i] && x <= xv->data[i + 1])
        {
            t = (x - xv->data[i]) / (xv->data[i + 1] - xv->data[i]);
            return yv->data[i] + t * (yv->data[i + 1] - yv->data[i]);
        }
    }
    return yv->data[n - 1];
}
