/* =============================================================================
 * File:         longmath.c
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-26
 * Description:  The "digits" setting, and the long parser: the same formulas,
 *               functions, units and matrices as parse.c, worked out with the
 *               MPFR library to as many digits as the user has patience for.
 *
 *               How it is put together:
 *                 - parse.c is not slowed down by any of this.  main() hands a
 *                   line over only when digits is above FPU_DIGITS.
 *                 - Every number made while working out a line goes on one list
 *                   and is thrown away when the line is finished.  Numbers are
 *                   never changed once made, so they can be shared freely.
 *                 - The unit rules live in units.c and nowhere else.  This file
 *                   runs the double version to learn the resulting unit (or to
 *                   get the refusal, already worded), then does the arithmetic
 *                   again properly.
 *                 - Variables keep their double as well as the long copy, so
 *                   commands such as darcy can read them without knowing that
 *                   any of this exists.
 *
 *               The functions here follow their namesakes in parse.c step for
 *               step.  Teach one a new trick and the other needs to know.
 * ============================================================================= */
#include "longmath.h"
#include "parse.h"
#include "matrix.h"
#include "scalar.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mpfr.h>

/* Extra binary places carried beyond what was asked for, about 19 digits, so
   that rounding along the way never reaches the digits on show. */
#define GUARD_BITS      64

/* Binary places needed for one decimal digit: log2(10), rounded up. */
#define BITS_PER_DIGIT  3.3219280948873627

/* At this size one number takes some 42 MB.  There has to be a limit
   somewhere, and this is well past anybody's lunch break. */
#define MOST_DIGITS     100000000L

/* Sweeps allowed when hunting eigenvalues.  Ten is usual. */
#define EIG_MAX_SWEEPS  200

/* Everything rounds to nearest. */
#define RN              MPFR_RNDN

/* ── shared with parse.c ── */
extern const char *expr;
extern Variable   *vars;
extern int         parse_to_unit(Unit *target);

long math_digits = DEFAULT_DIGITS;

/* A long number and its unit. */
typedef struct {
    mpfr_ptr value;
    Unit     unit;
} LongQ;

/* A matrix of long numbers.  Row-major, like Matrix. */
typedef struct {
    int       rows, cols;
    mpfr_ptr *cell;
    Unit      unit;
} LongMat;

/* The full-length copy of a stored variable. */
struct LongStore {
    long          digits;       /* the setting when it was stored */
    int           count;
    __mpfr_struct value[];
};

static LongQ    lq_comparison(void);
static LongQ    lq_expression(void);
static LongQ    lq_factor(void);
static LongMat *lm_expression(void);

/* ═══════════════════════════════════════════════════════════
   MEMORY FOR ONE LINE
   ═══════════════════════════════════════════════════════════ */

/* One list for numbers, one for plain blocks of memory. */
typedef struct NumberNode { __mpfr_struct value; struct NumberNode *next; } NumberNode;
typedef struct BlockNode  { struct BlockNode *next; double align[]; } BlockNode;

static NumberNode *lineNumbers = NULL;
static BlockNode  *lineBlocks  = NULL;

/*************************************************************
 * Function:    out_of_memory
 * Input:       void
 * Output:      never returns
 * Description: There is no sensible way to carry on from here, so say why.
 **************************************************************/
static void out_of_memory(void)
{
    printf("Not enough memory for that many digits.\n");
    fflush(stdout);
    exit(1);
}

/*************************************************************
 * Function:    num_new
 * Input:       void
 * Output:      mpfr_ptr — a number at the current length, value not set
 * Description: It belongs to the current line and is freed with it.
 **************************************************************/
static mpfr_ptr num_new(void)
{
    NumberNode *node = malloc(sizeof(NumberNode));

    if (!node) out_of_memory();
    mpfr_init2(&node->value,
               (mpfr_prec_t)ceil((double)math_digits * BITS_PER_DIGIT) + GUARD_BITS);
    node->next  = lineNumbers;
    lineNumbers = node;
    return &node->value;
}

/*************************************************************
 * Function:    line_alloc
 * Input:       bytes (size_t)
 * Output:      void* — zeroed memory that is freed with the line
 **************************************************************/
static void *line_alloc(size_t bytes)
{
    BlockNode *node = calloc(1, sizeof(BlockNode) + bytes);

    if (!node) out_of_memory();
    node->next = lineBlocks;
    lineBlocks = node;
    return node->align;
}

/*************************************************************
 * Function:    line_free
 * Input:       void
 * Output:      void — everything made for this line is gone
 **************************************************************/
static void line_free(void)
{
    while (lineNumbers)
    {
        NumberNode *next = lineNumbers->next;

        mpfr_clear(&lineNumbers->value);
        free(lineNumbers);
        lineNumbers = next;
    }
    while (lineBlocks)
    {
        BlockNode *next = lineBlocks->next;

        free(lineBlocks);
        lineBlocks = next;
    }
}

/* ═══════════════════════════════════════════════════════════
   MAKING NUMBERS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    num_int
 * Input:       value (long)
 * Output:      mpfr_ptr — that whole number, exactly
 **************************************************************/
static mpfr_ptr num_int(long value)
{
    mpfr_ptr x = num_new();

    mpfr_set_si(x, value, RN);
    return x;
}

/*************************************************************
 * Function:    shortest_text
 * Input:       value (double), out (char*), outLen (int)
 * Output:      char* — out, the shortest decimal that reads back as value
 * Description: The double nearest 0.1 is really 0.1000000000000000055511...
 *              Nobody typed that.  They typed 0.1, so give them 0.1.
 **************************************************************/
static char *shortest_text(double value, char *out, int outLen)
{
    int digits;

    for (digits = FPU_DIGITS; digits <= 17; digits++)
    {
        snprintf(out, (size_t)outLen, "%.*g", digits, value);
        if (strtod(out, NULL) == value) break;
    }
    return out;
}

/*************************************************************
 * Function:    num_double
 * Input:       value (double)
 * Output:      mpfr_ptr — the decimal number that double stands for
 **************************************************************/
static mpfr_ptr num_double(double value)
{
    mpfr_ptr x = num_new();
    char     text[40];

    /* Infinity and not-a-number have no decimal to go through. */
    if (isfinite(value)) mpfr_set_str(x, shortest_text(value, text, sizeof(text)), 10, RN);
    else                 mpfr_set_d(x, value, RN);
    return x;
}

/*************************************************************
 * Function:    num_power_of_ten
 * Input:       power (long)
 * Output:      mpfr_ptr — 10 raised to power
 **************************************************************/
static mpfr_ptr num_power_of_ten(long power)
{
    mpfr_ptr x = num_new();

    mpfr_ui_pow_ui(x, 10, (unsigned long)labs(power), RN);
    if (power < 0) mpfr_ui_div(x, 1, x, RN);
    return x;
}

/*************************************************************
 * Function:    num_two_pi
 * Input:       void
 * Output:      mpfr_ptr — 2 pi at the current length
 **************************************************************/
static mpfr_ptr num_two_pi(void)
{
    mpfr_ptr x = num_new();

    mpfr_const_pi(x, RN);
    mpfr_mul_ui(x, x, 2, RN);
    return x;
}

/*************************************************************
 * Function:    num_ratio_power
 * Input:       power (double) — a power from a unit, such as 2 or 0.333...
 * Output:      mpfr_ptr — the exact fraction it was meant to be
 * Description: Unit powers are kept as doubles.  A third stored that way is
 *              only a third for 16 digits, so spot the simple fractions.
 **************************************************************/
static mpfr_ptr num_ratio_power(double power)
{
    mpfr_ptr x;
    int      below;

    for (below = 1; below <= 12; below++)
        if (fabs(power * below - round(power * below)) < 1e-9)
        {
            x = num_int(lround(power * below));
            mpfr_div_ui(x, x, (unsigned long)below, RN);
            return x;
        }
    return num_double(power);
}

/*************************************************************
 * Function:    q_make
 * Input:       value (mpfr_ptr), unit (const Unit*) — or NULL for a plain number
 * Output:      LongQ
 **************************************************************/
static LongQ q_make(mpfr_ptr value, const Unit *unit)
{
    LongQ q;

    q.value = value;
    if (unit) q.unit = *unit;
    else      q.unit.count = 0;
    return q;
}

/*************************************************************
 * Function:    q_int
 * Input:       value (long)
 * Output:      LongQ — a plain whole number
 **************************************************************/
static LongQ q_int(long value) { return q_make(num_int(value), NULL); }

/*************************************************************
 * Function:    q_short
 * Input:       q (LongQ)
 * Output:      Quantity — the same thing as a double, for units.c to look at
 **************************************************************/
static Quantity q_short(LongQ q)
{
    return quantity_of(mpfr_get_d(q.value, RN), &q.unit);
}

/* ═══════════════════════════════════════════════════════════
   UNITS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    long_symbol_scale
 * Input:       symbol (const char*) — table symbol, no prefix
 *              scale  (double)      — its size from the unit table
 * Output:      mpfr_ptr — the same size in full
 * Description: Most sizes in the table are short decimals and are already
 *              exact.  These are the ones that go on for ever.
 **************************************************************/
static mpfr_ptr long_symbol_scale(const char *symbol, double scale)
{
    mpfr_ptr x;

    /* Fractions of a turn. */
    if (strcmp(symbol, "rev") == 0) return num_two_pi();
    if (strcmp(symbol, "deg") == 0) { x = num_two_pi(); mpfr_div_ui(x, x, 360, RN); return x; }
    if (strcmp(symbol, "rpm") == 0) { x = num_two_pi(); mpfr_div_ui(x, x, 60,  RN); return x; }

    /* Fahrenheit's fifths and ninths. */
    if (strcmp(symbol, "degF") == 0 || strcmp(symbol, "degR") == 0)
    {
        x = num_int(5);
        mpfr_div_ui(x, x, 9, RN);
        return x;
    }

    /* Everything built out of a pound of force. */
    if (strcmp(symbol, "slug") == 0 || strcmp(symbol, "psi") == 0 || strcmp(symbol, "hp") == 0)
    {
        mpfr_ptr foot = num_double(0.3048);

        x = num_double(4.4482216152605);
        if (strcmp(symbol, "slug") == 0) mpfr_div(x, x, foot, RN);
        if (strcmp(symbol, "hp")   == 0) { mpfr_mul(x, x, foot, RN); mpfr_mul_ui(x, x, 550, RN); }
        if (strcmp(symbol, "psi")  == 0)
        {
            mpfr_ptr inch = num_double(0.0254);

            mpfr_div(x, x, inch, RN);
            mpfr_div(x, x, inch, RN);
        }
        return x;
    }
    return num_double(scale);
}

/*************************************************************
 * Function:    long_unit_scale
 * Input:       unit   (const Unit*)
 *              angle  (double*) — receives the power of angle in it
 *              cycles (double*) — receives the power of Hz-style cycles
 * Output:      mpfr_ptr — how many SI units it is worth
 **************************************************************/
static mpfr_ptr long_unit_scale(const Unit *unit, double *angle, double *cycles)
{
    mpfr_ptr  total = num_int(1);
    mpfr_ptr  term  = num_new();
    UnitFacts facts;
    int       i;

    *angle = *cycles = 0.0;
    for (i = 0; i < unit->count; i++)
    {
        unit_term_facts(&unit->term[i], &facts);
        *angle  += facts.angle  * unit->term[i].power;
        *cycles += facts.cycles * unit->term[i].power;

        mpfr_mul(term, long_symbol_scale(facts.symbol, facts.scale),
                 num_double(facts.prefixScale), RN);
        mpfr_pow(term, term, num_ratio_power(unit->term[i].power), RN);
        mpfr_mul(total, total, term, RN);
    }
    return total;
}

/*************************************************************
 * Function:    apply_turns
 * Input:       value (mpfr_ptr) — changed in place
 *              fromAngle, fromCycles, toAngle, toCycles (double)
 * Output:      void
 * Description: One cycle is 2 pi radians.  Same rule as turn_factor() in
 *              units.c, with the rest of pi attached.
 **************************************************************/
static void apply_turns(mpfr_ptr value, double fromAngle, double fromCycles,
                        double toAngle, double toCycles)
{
    double   swapped = fromCycles - toCycles;
    mpfr_ptr factor;

    if (fabs(swapped) < 1e-9 || fabs(toAngle - fromAngle - swapped) > 1e-9) return;
    factor = num_new();
    mpfr_pow(factor, num_two_pi(), num_ratio_power(swapped), RN);
    mpfr_mul(value, value, factor, RN);
}

/*************************************************************
 * Function:    same_unit
 * Input:       a, b (const Unit*)
 *              symbolsOnly (int) — 1 to compare the symbols but not the powers
 * Output:      int — 1 if they are written the same way
 **************************************************************/
static int same_unit(const Unit *a, const Unit *b, int symbolsOnly)
{
    int i;

    if (a->count != b->count) return 0;
    for (i = 0; i < a->count; i++)
        if (a->term[i].symbol != b->term[i].symbol || a->term[i].prefix != b->term[i].prefix ||
            (!symbolsOnly && a->term[i].power != b->term[i].power)) return 0;
    return 1;
}

/*************************************************************
 * Function:    unit_zero
 * Input:       unit (const Unit*)
 * Output:      double — where its scale starts: 273.15 for degC, usually 0
 **************************************************************/
static double unit_zero(const Unit *unit)
{
    UnitFacts facts;

    if (!unit_is_reading(unit)) return 0.0;
    unit_term_facts(&unit->term[0], &facts);
    return facts.offset;
}

/*************************************************************
 * Function:    lq_convert
 * Input:       q        (LongQ)       — value to convert
 *              target   (const Unit*) — unit wanted, already known to fit
 *              isChange (int)         — 1 for a change in temperature
 * Output:      LongQ — q in the target unit
 **************************************************************/
static LongQ lq_convert(LongQ q, const Unit *target, int isChange)
{
    double   angA, angB, cycA, cycB;
    mpfr_ptr result, from, to;

    if (same_unit(&q.unit, target, 0)) return q;
    result = num_new();
    from   = long_unit_scale(&q.unit, &angA, &cycA);
    to     = long_unit_scale(target,  &angB, &cycB);

    /* A thermometer reading: shift to absolute zero, rescale, shift back. */
    if (!isChange && (unit_is_reading(&q.unit) || unit_is_reading(target)))
    {
        mpfr_add(result, q.value, num_double(unit_zero(&q.unit)), RN);
        mpfr_mul(result, result, from, RN);
        mpfr_div(result, result, to, RN);
        mpfr_sub(result, result, num_double(unit_zero(target)), RN);
        return q_make(result, target);
    }
    mpfr_mul(result, q.value, from, RN);
    mpfr_div(result, result, to, RN);
    apply_turns(result, angA, cycA, angB, cycB);
    return q_make(result, target);
}

/*************************************************************
 * Function:    lq_to
 * Input:       q (LongQ), target (const Unit*)
 * Output:      LongQ — q in the target unit; refused if it cannot be
 **************************************************************/
static LongQ lq_to(LongQ q, const Unit *target)
{
    quantity_to(q_short(q), target);
    return unit_error ? q : lq_convert(q, target, 0);
}

/*************************************************************
 * Function:    lq_match
 * Input:       q (LongQ), like (LongQ), verb (const char*)
 * Output:      LongQ — q in like's unit, for comparing
 **************************************************************/
static LongQ lq_match(LongQ q, LongQ like, const char *verb)
{
    Quantity shortLike;

    if (unit_is_plain(&q.unit) && unit_is_plain(&like.unit)) return q;
    shortLike = q_short(like);
    quantity_match(q_short(q), &shortLike, verb);
    return unit_error ? q : lq_convert(q, &like.unit, 0);
}

/*************************************************************
 * Function:    lq_sum
 * Input:       a, b (LongQ) — a was typed first
 *              sign (char)  — '+' or '-'
 * Output:      LongQ — a + b or a - b
 **************************************************************/
static LongQ lq_sum(LongQ a, LongQ b, char sign)
{
    mpfr_ptr result;
    Quantity shape;
    int      readingA = unit_is_reading(&a.unit), readingB = unit_is_reading(&b.unit);

    if (!unit_is_plain(&a.unit) || !unit_is_plain(&b.unit))
    {
        /* units.c decides whether this is allowed and what comes out. */
        shape = (sign == '+') ? quantity_add(q_short(a), q_short(b))
                              : quantity_sub(q_short(a), q_short(b));
        if (unit_error) return a;

        /* Reading plus or minus a change: convert b as a change. */
        b      = lq_convert(b, &a.unit, readingA && !(sign == '-' && readingB));
        a.unit = shape.unit;
    }
    result = num_new();
    if (sign == '+') mpfr_add(result, a.value, b.value, RN);
    else             mpfr_sub(result, a.value, b.value, RN);
    return q_make(result, &a.unit);
}

/*************************************************************
 * Function:    lq_product
 * Input:       a, b (LongQ)
 *              sign (int) — +1 to multiply, -1 to divide
 * Output:      LongQ — the product or quotient, in the unit units.c would pick
 * Description: Whatever the units are renamed to, the amount in SI units stays
 *              the same, so the ratio of the sizes is the whole correction.
 **************************************************************/
static LongQ lq_product(LongQ a, LongQ b, int sign)
{
    mpfr_ptr result = num_new();
    Quantity shape;
    double   angA, cycA, angB, cycB, angR, cycR;

    if (sign > 0) mpfr_mul(result, a.value, b.value, RN);
    else          mpfr_div(result, a.value, b.value, RN);
    if (unit_is_plain(&a.unit) && unit_is_plain(&b.unit)) return q_make(result, NULL);

    shape = (sign > 0) ? quantity_mul(q_short(a), q_short(b)) : quantity_div(q_short(a), q_short(b));
    if (unit_error) return a;

    /* A plain multiplier changes nothing but the number. */
    if ((unit_is_plain(&b.unit) && same_unit(&a.unit, &shape.unit, 0)) ||
        (sign > 0 && unit_is_plain(&a.unit) && same_unit(&b.unit, &shape.unit, 0)))
        return q_make(result, &shape.unit);

    mpfr_mul(result, result, long_unit_scale(&a.unit, &angA, &cycA), RN);
    if (sign > 0) mpfr_mul(result, result, long_unit_scale(&b.unit, &angB, &cycB), RN);
    else          mpfr_div(result, result, long_unit_scale(&b.unit, &angB, &cycB), RN);
    mpfr_div(result, result, long_unit_scale(&shape.unit, &angR, &cycR), RN);
    apply_turns(result, angA + sign * angB, cycA + sign * cycB, angR, cycR);
    return q_make(result, &shape.unit);
}

/*************************************************************
 * Function:    lq_power
 * Input:       base (LongQ), power (mpfr_ptr)
 * Output:      LongQ — base raised to power
 **************************************************************/
static LongQ lq_power(LongQ base, mpfr_ptr power)
{
    mpfr_ptr result = num_new(), size;
    Quantity shape;
    double   angle, cycles;

    mpfr_pow(result, base.value, power, RN);
    if (unit_is_plain(&base.unit)) return q_make(result, NULL);

    shape = quantity_pow(q_short(base), mpfr_get_d(power, RN));
    if (unit_error) return base;

    /* Same symbols with new powers, or none left: the number stands. */
    if (unit_is_plain(&shape.unit) || same_unit(&base.unit, &shape.unit, 1))
        return q_make(result, &shape.unit);

    /* Rewritten in plain metric, as sqrt(J/kg) becomes m/s. */
    size = num_new();
    mpfr_pow(size, long_unit_scale(&base.unit, &angle, &cycles), power, RN);
    mpfr_mul(result, result, size, RN);
    mpfr_div(result, result, long_unit_scale(&shape.unit, &angle, &cycles), RN);
    return q_make(result, &shape.unit);
}

/*************************************************************
 * Function:    lq_need_plain
 * Input:       q (LongQ), who (const char*) — name for the message
 * Output:      mpfr_ptr — the number; refused if it has a unit
 **************************************************************/
static mpfr_ptr lq_need_plain(LongQ q, const char *who)
{
    if (!unit_is_plain(&q.unit)) quantity_need_plain(q_short(q), who);
    return q.value;
}

/*************************************************************
 * Function:    lq_need_count
 * Input:       q (LongQ), who (const char*) — name for the message
 * Output:      double — a count, which does not need fifty decimals
 **************************************************************/
static double lq_need_count(LongQ q, const char *who)
{
    return mpfr_get_d(lq_need_plain(q, who), RN);
}

/*************************************************************
 * Function:    lq_need_angle
 * Input:       q (LongQ), who (const char*) — name for the message
 * Output:      mpfr_ptr — the angle in radians
 **************************************************************/
static mpfr_ptr lq_need_angle(LongQ q, const char *who)
{
    mpfr_ptr result;
    double   angle, cycles;

    if (unit_is_plain(&q.unit)) return q.value;
    quantity_need_angle(q_short(q), who);
    if (unit_error) return q.value;

    result = num_new();
    mpfr_mul(result, q.value, long_unit_scale(&q.unit, &angle, &cycles), RN);
    return result;
}

/* ═══════════════════════════════════════════════════════════
   STORED VARIABLES
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    long_free
 * Input:       store (LongStore*) — may be NULL
 * Output:      void
 **************************************************************/
void long_free(LongStore *store)
{
    int i;

    if (!store) return;
    for (i = 0; i < store->count; i++) mpfr_clear(&store->value[i]);
    free(store);
}

/*************************************************************
 * Function:    store_make
 * Input:       cell (mpfr_ptr*), count (int) — numbers to keep
 * Output:      LongStore* — copies that outlive the line
 **************************************************************/
static LongStore *store_make(mpfr_ptr *cell, int count)
{
    LongStore *store = malloc(sizeof(LongStore) + (size_t)count * sizeof(__mpfr_struct));
    int        i;

    if (!store) out_of_memory();
    store->digits = math_digits;
    store->count  = count;
    for (i = 0; i < count; i++)
    {
        mpfr_init2(&store->value[i], mpfr_get_prec(cell[i]));
        mpfr_set(&store->value[i], cell[i], RN);
    }
    return store;
}

/*************************************************************
 * Function:    store_read
 * Input:       store (const LongStore*) — may be NULL
 *              index (int)              — which number
 *              value (double)           — the ordinary copy
 * Output:      mpfr_ptr — the best version of it we have
 * Description: A number stored at 20 digits does not grow more when the
 *              setting goes up.  Going through decimal makes it end in zeros
 *              rather than in 20 good digits and 30 of fiction.
 **************************************************************/
static mpfr_ptr store_read(const LongStore *store, int index, double value)
{
    mpfr_ptr x;
    char    *text = NULL;

    if (!store) return num_double(value);

    x = num_new();
    if (store->digits < math_digits && mpfr_number_p(&store->value[index]))
    {
        if (mpfr_asprintf(&text, "%.*Re", (int)store->digits - 1, &store->value[index]) < 0)
            out_of_memory();
        mpfr_set_str(x, text, 10, RN);
        mpfr_free_str(text);
    }
    else mpfr_set(x, &store->value[index], RN);
    return x;
}

/*************************************************************
 * Function:    find_variable
 * Input:       name (const char*)
 * Output:      Variable* — or NULL.  Silent either way.
 **************************************************************/
static Variable *find_variable(const char *name)
{
    Variable *node;

    for (node = vars; node; node = node->next)
        if (strcmp(node->name, name) == 0) return node;
    return NULL;
}

/*************************************************************
 * Function:    long_take
 * Input:       name (const char*) — a number variable
 * Output:      LongStore* — its long copy, now yours; NULL if it has none
 * Description: For a command that borrows a variable.  See long_give().
 **************************************************************/
LongStore *long_take(const char *name)
{
    Variable  *node  = find_variable(name);
    LongStore *store = node ? node->big : NULL;

    if (node) node->big = NULL;
    return store;
}

/*************************************************************
 * Function:    long_give
 * Input:       name (const char*), store (LongStore*) — from long_take()
 * Output:      void — the variable has its long copy back
 **************************************************************/
void long_give(const char *name, LongStore *store)
{
    Variable *node = find_variable(name);

    if (!node || !store) { long_free(store); return; }
    long_free(node->big);
    node->big = store;
}

/*************************************************************
 * Function:    lq_get_var
 * Input:       name (const char*)
 * Output:      LongQ — its value and unit; 0 with a complaint if unknown
 **************************************************************/
static LongQ lq_get_var(const char *name)
{
    Variable *node = find_variable(name);

    if (node) return q_make(store_read(node->big, 0, node->value), &node->unit);
    printf("Unknown variable: %s\n", name);
    return q_int(0);
}

/*************************************************************
 * Function:    lm_new
 * Input:       rows, cols (int)
 * Output:      LongMat* — cells not filled in yet; freed with the line
 **************************************************************/
static LongMat *lm_new(int rows, int cols)
{
    LongMat *m = line_alloc(sizeof(LongMat));

    m->rows = rows;
    m->cols = cols;
    m->cell = line_alloc((size_t)rows * (size_t)cols * sizeof(mpfr_ptr));
    return m;
}

/* The cell in row r, column c. */
#define CELL(m, r, c)  ((m)->cell[(r) * (m)->cols + (c)])

/*************************************************************
 * Function:    lm_from
 * Input:       m (const Matrix*) — a stored matrix
 * Output:      LongMat* — the same in long numbers
 **************************************************************/
static LongMat *lm_from(const Matrix *m)
{
    LongMat *result = lm_new(m->rows, m->cols);
    int      i;

    for (i = 0; i < m->rows * m->cols; i++)
        result->cell[i] = store_read(m->big, i, m->data[i]);
    result->unit = m->unit;
    return result;
}

/* ═══════════════════════════════════════════════════════════
   PRINTING
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    num_text
 * Input:       x (mpfr_ptr)
 * Output:      char* — x to math_digits digits; freed with the line
 **************************************************************/
static char *num_text(mpfr_ptr x)
{
    char *text = NULL, *copy;

    /* Same style as %g: no trailing zeros, exponent only when needed. */
    if (mpfr_asprintf(&text, "%.*Rg", (int)math_digits, x) < 0) out_of_memory();
    copy = line_alloc(strlen(text) + 1);
    strcpy(copy, text);
    mpfr_free_str(text);
    return copy;
}

/*************************************************************
 * Function:    lq_print
 * Input:       before (const char*) — text to put in front
 *              q      (LongQ)
 * Output:      void — one line on stdout
 **************************************************************/
static void lq_print(const char *before, LongQ q)
{
    char unitText[UNIT_TEXT_LEN];

    if (unit_is_plain(&q.unit)) printf("%s%s\n", before, num_text(q.value));
    else printf("%s%s[%s]\n", before, num_text(q.value),
                unit_to_text(&q.unit, unitText, sizeof(unitText)));
}

/*************************************************************
 * Function:    lm_print
 * Input:       m (const LongMat*), label (const char*) — name, or NULL
 * Output:      void — the matrix on stdout, columns lined up
 **************************************************************/
static void lm_print(const LongMat *m, const char *label)
{
    int    count = m->rows * m->cols, width = 10, i;
    char **text  = line_alloc((size_t)count * sizeof(char *));

    for (i = 0; i < count; i++)
    {
        text[i] = num_text(m->cell[i]);
        if ((int)strlen(text[i]) > width) width = (int)strlen(text[i]);
    }

    if (label) printf("$%s =\n", label);
    for (i = 0; i < count; i++)
    {
        if (i % m->cols == 0) printf("  [");
        printf(" %*s", width, text[i]);
        if (i % m->cols == m->cols - 1) printf(" ]\n");
    }
    if (!unit_is_plain(&m->unit))
    {
        char unitText[UNIT_TEXT_LEN];
        printf("  all in [%s]\n", unit_to_text(&m->unit, unitText, sizeof(unitText)));
    }
}

/* ═══════════════════════════════════════════════════════════
   LISTS -> ONE NUMBER
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    list_sum
 * Input:       m (const LongMat*)
 * Output:      mpfr_ptr — total of every element
 **************************************************************/
static mpfr_ptr list_sum(const LongMat *m)
{
    mpfr_ptr total = num_int(0);
    int      i;

    for (i = 0; i < m->rows * m->cols; i++) mpfr_add(total, total, m->cell[i], RN);
    return total;
}

/*************************************************************
 * Function:    list_extreme
 * Input:       m (const LongMat*), want (int) — +1 for largest, -1 for smallest
 * Output:      mpfr_ptr — that element
 **************************************************************/
static mpfr_ptr list_extreme(const LongMat *m, int want)
{
    mpfr_ptr best = m->cell[0];
    int      i;

    for (i = 1; i < m->rows * m->cols; i++)
        if (want * mpfr_cmp(m->cell[i], best) > 0) best = m->cell[i];
    return best;
}

/*************************************************************
 * Function:    compare_cells
 * Input:       a, b (const void*) — each points to an mpfr_ptr
 * Output:      int — for qsort, smallest first
 **************************************************************/
static int compare_cells(const void *a, const void *b)
{
    return mpfr_cmp(*(const mpfr_ptr *)a, *(const mpfr_ptr *)b);
}

/*************************************************************
 * Function:    list_median
 * Input:       m (const LongMat*)
 * Output:      mpfr_ptr — the middle value, or the mean of the middle two
 **************************************************************/
static mpfr_ptr list_median(const LongMat *m)
{
    int       n      = m->rows * m->cols;
    mpfr_ptr *sorted = line_alloc((size_t)n * sizeof(mpfr_ptr));
    mpfr_ptr  middle;

    memcpy(sorted, m->cell, (size_t)n * sizeof(mpfr_ptr));
    qsort(sorted, (size_t)n, sizeof(mpfr_ptr), compare_cells);
    if (n % 2 == 1) return sorted[n / 2];

    middle = num_new();
    mpfr_add(middle, sorted[n / 2 - 1], sorted[n / 2], RN);
    mpfr_div_ui(middle, middle, 2, RN);
    return middle;
}

/*************************************************************
 * Function:    list_mean
 * Input:       m (const LongMat*)
 * Output:      mpfr_ptr — the average
 **************************************************************/
static mpfr_ptr list_mean(const LongMat *m)
{
    mpfr_ptr mean = list_sum(m);

    mpfr_div_si(mean, mean, m->rows * m->cols, RN);
    return mean;
}

/*************************************************************
 * Function:    list_squares
 * Input:       m (const LongMat*), centre (mpfr_ptr) — measured from here
 * Output:      mpfr_ptr — total of the squared distances
 **************************************************************/
static mpfr_ptr list_squares(const LongMat *m, mpfr_ptr centre)
{
    mpfr_ptr total = num_int(0), step = num_new();
    int      i;

    for (i = 0; i < m->rows * m->cols; i++)
    {
        mpfr_sub(step, m->cell[i], centre, RN);
        mpfr_sqr(step, step, RN);
        mpfr_add(total, total, step, RN);
    }
    return total;
}

/*************************************************************
 * Function:    list_entropy
 * Input:       m (const LongMat*)
 * Output:      mpfr_ptr — spread of the total, in nats; NaN if refused
 **************************************************************/
static mpfr_ptr list_entropy(const LongMat *m)
{
    mpfr_ptr total = list_sum(m), entropy = num_int(0), share = num_new(), piece = num_new();
    int      i;

    if (mpfr_sgn(list_extreme(m, -1)) < 0)
    {
        printf("entropy: every value must be zero or positive\n");
        mpfr_set_nan(entropy);
        return entropy;
    }
    if (!mpfr_number_p(total) || mpfr_sgn(total) <= 0)
    {
        printf("entropy: the values must add up to a normal number above zero\n");
        mpfr_set_nan(entropy);
        return entropy;
    }

    /* An empty share adds nothing, and its logarithm is best avoided. */
    for (i = 0; i < m->rows * m->cols; i++)
    {
        mpfr_div(share, m->cell[i], total, RN);
        if (mpfr_sgn(share) <= 0) continue;
        mpfr_log(piece, share, RN);
        mpfr_mul(piece, piece, share, RN);
        mpfr_sub(entropy, entropy, piece, RN);
    }
    return entropy;
}

/*************************************************************
 * Function:    lq_list_function
 * Input:       funcName (const char*)    — "vsum", "vmean" and so on
 *              m        (const LongMat*) — the list
 * Output:      LongQ — the answer in the unit that makes sense for it
 **************************************************************/
static LongQ lq_list_function(const char *funcName, const LongMat *m)
{
    mpfr_ptr value;
    Unit     unit;
    Quantity squared;

    /* Counting and proportions do not depend on the unit. */
    if (strcmp(funcName, "vlen")    == 0) return q_int((long)m->rows * m->cols);
    if (strcmp(funcName, "entropy") == 0) return q_make(list_entropy(m), NULL);

    /* These answer in the same unit as the list. */
    if (strcmp(funcName, "vmean")   == 0) return q_make(list_mean(m),        &m->unit);
    if (strcmp(funcName, "vmedian") == 0) return q_make(list_median(m),      &m->unit);
    if (strcmp(funcName, "vmin")    == 0) return q_make(list_extreme(m, -1), &m->unit);
    if (strcmp(funcName, "vmax")    == 0) return q_make(list_extreme(m, +1), &m->unit);

    /* Spread is a difference: for degC readings it comes out in K. */
    unit = unit_of_change(&m->unit);
    if (strcmp(funcName, "vvar") == 0 || strcmp(funcName, "vstd") == 0)
    {
        value = list_squares(m, list_mean(m));
        mpfr_div_si(value, value, m->rows * m->cols, RN);
        if (strcmp(funcName, "vvar") == 0)
        {
            squared = quantity_pow(quantity_of(1.0, &unit), 2.0);
            return q_make(value, &squared.unit);
        }
        mpfr_sqrt(value, value, RN);
        return q_make(value, &unit);
    }

    /* Totals.  Adding up thermometer readings means nothing. */
    if (unit_is_reading(&m->unit))
        unit_fail("%s can't total temperature readings. Try vmean, or convert "
                  "the list to [K] first.", funcName);
    if (strcmp(funcName, "vsum") == 0) return q_make(list_sum(m), &m->unit);

    /* vnorm */
    value = list_squares(m, num_int(0));
    mpfr_sqrt(value, value, RN);
    return q_make(value, &m->unit);
}

/*************************************************************
 * Function:    list_interp
 * Input:       xs, ys (const LongMat*) — a table, xs in rising order
 *              x      (mpfr_ptr)       — where to look
 * Output:      mpfr_ptr — y at x, on straight lines between the points;
 *              beyond either end, the end value
 **************************************************************/
static mpfr_ptr list_interp(const LongMat *xs, const LongMat *ys, mpfr_ptr x)
{
    int      n = xs->rows * xs->cols, i;
    mpfr_ptr part, gap, result;

    if (n == 1 || mpfr_cmp(x, xs->cell[0]) <= 0) return ys->cell[0];
    if (mpfr_cmp(x, xs->cell[n - 1]) >= 0)       return ys->cell[n - 1];

    for (i = 0; i < n - 1; i++)
    {
        if (mpfr_cmp(x, xs->cell[i]) < 0 || mpfr_cmp(x, xs->cell[i + 1]) > 0) continue;

        part = num_new(); gap = num_new(); result = num_new();
        mpfr_sub(part,   x,               xs->cell[i], RN);
        mpfr_sub(gap,    xs->cell[i + 1], xs->cell[i], RN);
        mpfr_div(part,   part, gap, RN);
        mpfr_sub(gap,    ys->cell[i + 1], ys->cell[i], RN);
        mpfr_mul(result, part, gap, RN);
        mpfr_add(result, result, ys->cell[i], RN);
        return result;
    }
    return ys->cell[n - 1];
}

/* ═══════════════════════════════════════════════════════════
   READING FORMULAS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    skip_spaces
 * Input:       void
 * Output:      void — expr is at the next thing worth reading
 **************************************************************/
static void skip_spaces(void)
{
    while (isspace((unsigned char)*expr)) expr++;
}

/*************************************************************
 * Function:    skip_char
 * Input:       wanted (char)
 * Output:      void — moves past any spaces, and past wanted if it is there
 * Description: Forgiving about missing punctuation, exactly as parse.c is.
 **************************************************************/
static void skip_char(char wanted)
{
    skip_spaces();
    if (*expr == wanted) expr++;
}

/*************************************************************
 * Function:    read_name
 * Input:       out (char*), outLen (int)
 * Output:      void — letters, digits and underscores, as many as will fit
 **************************************************************/
static void read_name(char *out, int outLen)
{
    int used = 0;

    while (isalnum((unsigned char)*expr) || *expr == '_')
    {
        if (used < outLen - 1) out[used++] = *expr;
        expr++;
    }
    out[used] = '\0';
}

/*************************************************************
 * Function:    read_number
 * Input:       void — reads from the global cursor expr
 * Output:      mpfr_ptr — every digit of it, or NULL if there is no number here
 **************************************************************/
static mpfr_ptr read_number(void)
{
    char    *end, *copy;
    mpfr_ptr x;

    /* strtod decides where the number stops, so both parsers always agree. */
    strtod(expr, &end);
    if (end == expr) return NULL;

    copy = line_alloc((size_t)(end - expr) + 1);
    memcpy(copy, expr, (size_t)(end - expr));
    x = num_new();
    mpfr_strtofr(x, copy, NULL, 0, RN);
    expr = end;
    return x;
}

/* MPFR functions of one number, all called the same way. */
typedef int (*NumFunction)(mpfr_ptr, mpfr_srcptr, mpfr_rnd_t);

static const struct { const char *name; NumFunction run; } plainFunctions[] = {
    { "log",   mpfr_log   }, { "log10", mpfr_log10 }, { "log2",  mpfr_log2  },
    { "log1p", mpfr_log1p }, { "exp",   mpfr_exp   }, { "expm1", mpfr_expm1 },
    { "asin",  mpfr_asin  }, { "acos",  mpfr_acos  }, { "atan",  mpfr_atan  },
    { "sinh",  mpfr_sinh  }, { "cosh",  mpfr_cosh  }, { "tanh",  mpfr_tanh  },
    { "asinh", mpfr_asinh }, { "acosh", mpfr_acosh }, { "atanh", mpfr_atanh },
};
#define PLAIN_COUNT ((int)(sizeof(plainFunctions) / sizeof(plainFunctions[0])))

/*************************************************************
 * Function:    is_one_of
 * Input:       name (const char*), list (const char*) — words between spaces
 * Output:      int — 1 if name is one of the words
 **************************************************************/
static int is_one_of(const char *name, const char *list)
{
    size_t      len = strlen(name);
    const char *at  = list;

    while (len && (at = strstr(at, name)) != NULL)
    {
        if ((at == list || at[-1] == ' ') && (at[len] == ' ' || at[len] == '\0')) return 1;
        at += len;
    }
    return 0;
}

/*************************************************************
 * Function:    lq_two_arguments
 * Input:       funcName (const char*) — atan2, pow, mod, min, max or hypot
 * Output:      LongQ — reads "(a, b)" and works it out
 **************************************************************/
static LongQ lq_two_arguments(const char *funcName)
{
    LongQ    a, b;
    mpfr_ptr result = num_new();

    skip_char('(');  a = lq_comparison();
    skip_char(',');  b = lq_comparison();
    skip_char(')');

    /* pow is the odd one out: its second argument is a bare power. */
    if (strcmp(funcName, "pow") == 0) return lq_power(a, lq_need_plain(b, "The power in pow()"));

    b = lq_match(b, a, "compare");
    if (strcmp(funcName, "min") == 0) return mpfr_less_p(a.value, b.value)    ? a : b;
    if (strcmp(funcName, "max") == 0) return mpfr_greater_p(a.value, b.value) ? a : b;
    if (strcmp(funcName, "atan2") == 0)
    {
        mpfr_atan2(result, a.value, b.value, RN);
        return q_make(result, NULL);
    }
    if (strcmp(funcName, "mod")   == 0) mpfr_fmod(result, a.value, b.value, RN);
    if (strcmp(funcName, "hypot") == 0) mpfr_hypot(result, a.value, b.value, RN);
    return q_make(result, &a.unit);
}

/*************************************************************
 * Function:    lq_function
 * Input:       void — expr is at the first letter of a function name
 * Output:      LongQ — the function's answer
 **************************************************************/
static LongQ lq_function(void)
{
    char     funcName[32], name[32], name2[32];
    LongQ    arg, low, high;
    mpfr_ptr x, result;
    int      i;

    read_name(funcName, sizeof(funcName));

    if (is_one_of(funcName, "atan2 pow mod min max hypot")) return lq_two_arguments(funcName);

    if (strcmp(funcName, "clamp") == 0)
    {
        skip_char('(');  arg  = lq_comparison();
        skip_char(',');  low  = lq_comparison();
        skip_char(',');  high = lq_comparison();
        skip_char(')');
        low  = lq_match(low,  arg, "compare");
        high = lq_match(high, arg, "compare");
        if (mpfr_less_p(arg.value, low.value))     return low;
        if (mpfr_greater_p(arg.value, high.value)) return high;
        return arg;
    }

    /* ── lists: the argument must be $name ── */
    if (is_one_of(funcName, "vsum vmean vmedian vstd vvar vmin vmax vnorm vlen entropy"))
    {
        Matrix *list;

        skip_char('(');
        skip_char('$');
        read_name(name, sizeof(name));
        skip_char(')');
        list = get_mat_var(name);
        if (list) return lq_list_function(funcName, lm_from(list));
        printf("%s: unknown matrix variable $%s\n", funcName, name);
        return q_int(0);
    }

    /* ── interp($xs, $ys, x) ── */
    if (strcmp(funcName, "interp") == 0)
    {
        Matrix  *xs, *ys;
        LongMat *longXs;

        skip_char('(');  skip_char('$');  read_name(name,  sizeof(name));
        skip_char(',');  skip_char('$');  read_name(name2, sizeof(name2));
        skip_char(',');  arg = lq_comparison();
        skip_char(')');

        xs = get_mat_var(name);
        ys = get_mat_var(name2);
        if (!xs || !ys) { printf("interp: unknown variable\n"); return q_int(0); }
        if (ys->rows * ys->cols < xs->rows * xs->cols)
        {
            printf("interp: the second list is shorter than the first\n");
            return q_int(0);
        }

        /* Look x up in the unit of the x list; answer in that of the y list. */
        longXs = lm_from(xs);
        arg    = lq_match(arg, q_make(longXs->cell[0], &xs->unit), "compare");
        return q_make(list_interp(longXs, lm_from(ys), arg.value), &ys->unit);
    }

    /* ── one argument ──
       With brackets, stop at the closing one, so that sqrt(4)[m] puts the
       metres on the 2 and not on the 4. */
    skip_spaces();
    if (*expr == '(')
    {
        expr++;
        arg = lq_comparison();
        if (*expr == ')') expr++;
    }
    else arg = lq_factor();
    result = num_new();

    /* These keep the unit they were given. */
    if (is_one_of(funcName, "abs floor ceil round trunc"))
    {
        if (strcmp(funcName, "abs")   == 0) mpfr_abs(result, arg.value, RN);
        if (strcmp(funcName, "floor") == 0) mpfr_floor(result, arg.value);
        if (strcmp(funcName, "ceil")  == 0) mpfr_ceil(result, arg.value);
        if (strcmp(funcName, "round") == 0) mpfr_round(result, arg.value);
        if (strcmp(funcName, "trunc") == 0) mpfr_trunc(result, arg.value);
        return q_make(result, &arg.unit);
    }

    /* Roots take the root of the unit too. */
    if (strcmp(funcName, "sqrt") == 0)
    {
        if (!unit_is_plain(&arg.unit)) return lq_power(arg, num_ratio_power(0.5));
        mpfr_sqrt(result, arg.value, RN);
        return q_make(result, NULL);
    }
    if (strcmp(funcName, "cbrt") == 0)
    {
        mpfr_cbrt(result, arg.value, RN);
        if (unit_is_plain(&arg.unit)) return q_make(result, NULL);

        /* A negative has a cube root, but not according to pow(). */
        mpfr_abs(result, arg.value, RN);
        low = lq_power(q_make(result, &arg.unit), num_ratio_power(1.0 / 3.0));
        if (unit_error || mpfr_sgn(arg.value) >= 0) return low;
        high = q_make(num_new(), &low.unit);
        mpfr_neg(high.value, low.value, RN);
        return high;
    }
    if (strcmp(funcName, "sign") == 0)
        return q_int(mpfr_nan_p(arg.value) ? 0 : (mpfr_sgn(arg.value) > 0) - (mpfr_sgn(arg.value) < 0));

    /* Trig takes radians, or anything that is an angle. */
    if (is_one_of(funcName, "sin cos tan"))
    {
        char who[40];

        snprintf(who, sizeof(who), "%s()", funcName);
        x = lq_need_angle(arg, who);
        if (strcmp(funcName, "sin") == 0) mpfr_sin(result, x, RN);
        if (strcmp(funcName, "cos") == 0) mpfr_cos(result, x, RN);
        if (strcmp(funcName, "tan") == 0) mpfr_tan(result, x, RN);
        return q_make(result, NULL);
    }

    /* Everything below only makes sense for a plain number. */
    x = lq_need_plain(arg, funcName);
    for (i = 0; i < PLAIN_COUNT; i++)
        if (strcmp(funcName, plainFunctions[i].name) == 0)
        {
            plainFunctions[i].run(result, x, RN);
            return q_make(result, NULL);
        }

    /* Radians to degrees and back: 360 degrees to 2 pi. */
    if (strcmp(funcName, "deg") == 0)
    {
        mpfr_mul_ui(result, x, 360, RN);
        mpfr_div(result, result, num_two_pi(), RN);
        return q_make(result, NULL);
    }
    if (strcmp(funcName, "rad") == 0)
    {
        mpfr_mul(result, x, num_two_pi(), RN);
        mpfr_div_ui(result, result, 360, RN);
        return q_make(result, NULL);
    }

    /* Decibels: 20 log for amplitude, 10 log for power. */
    if (strcmp(funcName, "db") == 0 || strcmp(funcName, "dbp") == 0)
    {
        mpfr_abs(result, x, RN);
        mpfr_log10(result, result, RN);
        mpfr_mul_ui(result, result, funcName[2] ? 10 : 20, RN);
        return q_make(result, NULL);
    }

    printf("Unknown function: %s\n", funcName);
    return q_int(0);
}

/*************************************************************
 * Function:    lq_operand
 * Input:       void — reads from the global cursor expr
 * Output:      LongQ — brackets, $name, function, sign or number
 * Description: See parse_q_operand().  A unit after it is left for lq_factor().
 **************************************************************/
static LongQ lq_operand(void)
{
    char     name[32];
    LongQ    result;
    mpfr_ptr x;

    skip_spaces();
    if (*expr == '(')
    {
        expr++;
        result = lq_comparison();
        if (*expr == ')') expr++;
        return result;
    }
    if (*expr == '$')
    {
        expr++;
        read_name(name, sizeof(name));
        return lq_get_var(name);
    }
    if (isalpha((unsigned char)*expr)) return lq_function();
    if (*expr == '-')
    {
        expr++;
        result = lq_factor();
        x      = num_new();
        mpfr_neg(x, result.value, RN);
        return q_make(x, &result.unit);
    }
    if (*expr == '+') { expr++; return lq_factor(); }

    x = read_number();
    return x ? q_make(x, NULL) : q_int(0);
}

/*************************************************************
 * Function:    refuse_second_unit
 * Input:       have (const Unit*) — unit it already has
 *              want (const Unit*) — unit that was typed after it
 * Output:      void — reports it
 **************************************************************/
static void refuse_second_unit(const Unit *have, const Unit *want)
{
    char haveText[UNIT_TEXT_LEN], wantText[UNIT_TEXT_LEN];

    unit_fail("That already has a unit, [%s]. To convert it, end the line with: to [%s]",
              unit_to_text(have, haveText, sizeof(haveText)),
              unit_to_text(want, wantText, sizeof(wantText)));
}

/*************************************************************
 * Function:    lq_factor
 * Input:       void — reads from the global cursor expr
 * Output:      LongQ — an operand with its [unit], if one follows
 **************************************************************/
static LongQ lq_factor(void)
{
    LongQ       result = lq_operand();
    const char *scan   = expr;
    Unit        unit;

    while (isspace((unsigned char)*scan)) scan++;
    if (*scan != '[') return result;

    expr = unit_read_bracket(scan, &unit);
    if (unit_error) return result;
    if (!unit_is_plain(&result.unit)) refuse_second_unit(&result.unit, &unit);
    else                              result.unit = unit;
    return result;
}

/*************************************************************
 * Function:    lq_raise
 * Input:       void — reads from the global cursor expr
 * Output:      LongQ — base^power, working from the right: 2^3^2 is 512
 **************************************************************/
static LongQ lq_raise(void)
{
    LongQ base = lq_factor(), power;

    skip_spaces();
    if (*expr != '^') return base;
    expr++;
    power = lq_raise();
    return lq_power(base, lq_need_plain(power, "A power"));
}

/*************************************************************
 * Function:    lq_term
 * Input:       void — reads from the global cursor expr
 * Output:      LongQ — a run of '*' and '/'
 **************************************************************/
static LongQ lq_term(void)
{
    LongQ result = lq_raise();
    char  operatorChar;

    for (skip_spaces(); *expr == '*' || *expr == '/'; skip_spaces())
    {
        operatorChar = *expr++;
        result       = lq_product(result, lq_raise(), (operatorChar == '*') ? 1 : -1);
    }
    return result;
}

/*************************************************************
 * Function:    lq_expression
 * Input:       void — reads from the global cursor expr
 * Output:      LongQ — a run of '+' and '-'
 **************************************************************/
static LongQ lq_expression(void)
{
    LongQ result = lq_term();
    char  operatorChar;

    for (skip_spaces(); *expr == '+' || *expr == '-'; skip_spaces())
    {
        operatorChar = *expr++;
        result       = lq_sum(result, lq_term(), operatorChar);
    }
    return result;
}

/*************************************************************
 * Function:    lq_nearly_equal
 * Input:       a, b (LongQ) — already in the same unit
 * Output:      int — 1 if they agree to within the last digit or so
 * Description: parse.c allows a difference of 1e-9.  At fifty digits that would
 *              call 1/3 and 0.3333333333 the same number, which is the sort of
 *              thing people turn on fifty digits to avoid.  So the allowance
 *              shrinks to match the setting.
 **************************************************************/
static int lq_nearly_equal(LongQ a, LongQ b)
{
    mpfr_ptr gap = num_new(), size = num_new(), other = num_new();

    /* Two infinities are equal; their difference is not a number. */
    if (mpfr_equal_p(a.value, b.value)) return 1;

    mpfr_sub(gap, a.value, b.value, RN);
    mpfr_abs(gap, gap, RN);
    mpfr_abs(size,  a.value, RN);
    mpfr_abs(other, b.value, RN);
    mpfr_max(size, size, other, RN);
    if (!mpfr_number_p(gap)) return 0;

    /* Plain numbers near zero get a fixed allowance, or sin(pi) could never
       be 0.  With units it is always relative: 1[nm] is not 2[nm]. */
    if (unit_is_plain(&a.unit) && mpfr_cmp_ui(size, 1) < 0) mpfr_set_ui(size, 1, RN);
    mpfr_mul(size, size, num_power_of_ten(1 - math_digits), RN);
    return mpfr_less_p(gap, size) != 0;
}

/*************************************************************
 * Function:    lq_comparison
 * Input:       void — reads from the global cursor expr
 * Output:      LongQ — 1 or 0 for a comparison, otherwise just the value
 **************************************************************/
static LongQ lq_comparison(void)
{
    static const char *const symbols[] = { "==", "!=", "<=", ">=", "<", ">" };
    LongQ left = lq_expression(), right;
    int   which, same, answer = 0;

    for (;;)
    {
        skip_spaces();
        for (which = 0; which < 6; which++)
            if (strncmp(expr, symbols[which], strlen(symbols[which])) == 0) break;
        if (which == 6) return left;
        expr += strlen(symbols[which]);

        right = lq_match(lq_expression(), left, "compare");
        same  = lq_nearly_equal(left, right);
        switch (which)
        {
            case 0: answer = same;                                               break;
            case 1: answer = !same;                                              break;
            case 2: answer = same || mpfr_less_p(left.value, right.value);       break;
            case 3: answer = same || mpfr_greater_p(left.value, right.value);    break;
            case 4: answer = mpfr_less_p(left.value, right.value)    != 0;       break;
            case 5: answer = mpfr_greater_p(left.value, right.value) != 0;       break;
        }
        left = q_int(answer);
    }
}

/* ═══════════════════════════════════════════════════════════
   MATRICES
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    lm_sum
 * Input:       a, b (const LongMat*), sign (char) — '+' or '-'
 * Output:      LongMat* — or NULL if the shapes differ or the units clash
 **************************************************************/
static LongMat *lm_sum(const LongMat *a, const LongMat *b, char sign)
{
    LongMat *result;
    LongQ    element;
    int      i;

    if (a->rows != b->rows || a->cols != b->cols)
    {
        printf("%s: dimension mismatch (%dx%d vs %dx%d)\n", (sign == '+') ? "add" : "sub",
               a->rows, a->cols, b->rows, b->cols);
        return NULL;
    }
    result = lm_new(a->rows, a->cols);
    for (i = 0; i < a->rows * a->cols; i++)
    {
        element = lq_sum(q_make(a->cell[i], &a->unit), q_make(b->cell[i], &b->unit), sign);
        if (unit_error) return NULL;
        result->cell[i] = element.value;
        result->unit    = element.unit;
    }
    return result;
}

/*************************************************************
 * Function:    lm_scale
 * Input:       m (const LongMat*), by (LongQ)
 * Output:      LongMat* — every element times by, units included
 **************************************************************/
static LongMat *lm_scale(const LongMat *m, LongQ by)
{
    LongMat *result = lm_new(m->rows, m->cols);
    int      i;

    /* The units only need multiplying once. */
    by = lq_product(q_make(num_int(1), &m->unit), by, 1);
    if (unit_error) return NULL;
    for (i = 0; i < m->rows * m->cols; i++)
    {
        result->cell[i] = num_new();
        mpfr_mul(result->cell[i], m->cell[i], by.value, RN);
    }
    result->unit = by.unit;
    return result;
}

/*************************************************************
 * Function:    lm_multiply
 * Input:       a, b (const LongMat*)
 * Output:      LongMat* — the matrix product, or NULL if they do not fit
 **************************************************************/
static LongMat *lm_multiply(const LongMat *a, const LongMat *b)
{
    LongMat *result;
    mpfr_ptr piece;
    int      r, c, k;

    if (a->cols != b->rows)
    {
        printf("mul: inner dimensions must match (%dx%d * %dx%d)\n",
               a->rows, a->cols, b->rows, b->cols);
        return NULL;
    }
    result = lm_new(a->rows, b->cols);
    piece  = num_new();
    for (r = 0; r < a->rows; r++)
        for (c = 0; c < b->cols; c++)
        {
            mpfr_ptr total = CELL(result, r, c) = num_int(0);

            for (k = 0; k < a->cols; k++)
            {
                mpfr_mul(piece, CELL(a, r, k), CELL(b, k, c), RN);
                mpfr_add(total, total, piece, RN);
            }
        }
    if (unit_is_plain(&a->unit) && unit_is_plain(&b->unit)) return result;

    /* One unit for the lot, plus whatever converting it costs. */
    result->unit = a->unit;
    return lm_scale(result, q_make(num_int(1), &b->unit));
}

/*************************************************************
 * Function:    lm_transpose
 * Input:       m (const LongMat*)
 * Output:      LongMat* — rows and columns swapped
 **************************************************************/
static LongMat *lm_transpose(const LongMat *m)
{
    LongMat *result = lm_new(m->cols, m->rows);
    int      r, c;

    for (r = 0; r < m->rows; r++)
        for (c = 0; c < m->cols; c++) CELL(result, c, r) = CELL(m, r, c);
    result->unit = m->unit;
    return result;
}

/*************************************************************
 * Function:    lm_largest
 * Input:       m (const LongMat*)
 * Output:      mpfr_ptr — size of the largest element, ignoring signs
 **************************************************************/
static mpfr_ptr lm_largest(const LongMat *m)
{
    mpfr_ptr best = num_int(0);
    int      i;

    for (i = 0; i < m->rows * m->cols; i++)
        if (mpfr_cmpabs(m->cell[i], best) > 0) mpfr_abs(best, m->cell[i], RN);
    return best;
}

/*************************************************************
 * Function:    lm_reduce
 * Input:       m       (const LongMat*) — square
 *              inverse (LongMat*)       — receives the inverse, or NULL if
 *                                         only the determinant is wanted
 * Output:      mpfr_ptr — the determinant; exactly 0 if there is no inverse
 * Description: Gauss-Jordan elimination with row swaps.
 **************************************************************/
static mpfr_ptr lm_reduce(const LongMat *m, LongMat *inverse)
{
    int       n     = m->rows, wide = inverse ? 2 * n : n, r, c, k, best;
    mpfr_ptr *work  = line_alloc((size_t)n * (size_t)wide * sizeof(mpfr_ptr));
    mpfr_ptr  det   = num_int(1), factor = num_new(), piece = num_new(), tiny = num_new();
    mpfr_ptr  hold;

#define W(row, col) work[(row) * wide + (col)]

    /* Our own copies: this is the one place that scribbles on numbers. */
    for (r = 0; r < n; r++)
        for (c = 0; c < wide; c++)
        {
            W(r, c) = num_int(c - n == r);
            if (c < n) mpfr_set(W(r, c), CELL(m, r, c), RN);
        }

    /* A pivot this far below the biggest element is rounding, not data. */
    mpfr_mul(tiny, lm_largest(m), num_power_of_ten(-math_digits - 10), RN);

    for (c = 0; c < n; c++)
    {
        /* Bring up the biggest number available in this column. */
        for (best = c, r = c + 1; r < n; r++)
            if (mpfr_cmpabs(W(r, c), W(best, c)) > 0) best = r;
        if (mpfr_cmpabs(W(best, c), tiny) <= 0) return num_int(0);
        if (best != c)
        {
            for (k = 0; k < wide; k++) { hold = W(c, k); W(c, k) = W(best, k); W(best, k) = hold; }
            mpfr_neg(det, det, RN);
        }
        mpfr_mul(det, det, W(c, c), RN);

        /* Clear the column: below the pivot, and above it too for an inverse. */
        for (r = inverse ? 0 : c + 1; r < n; r++)
        {
            if (r == c || mpfr_zero_p(W(r, c))) continue;
            mpfr_div(factor, W(r, c), W(c, c), RN);
            for (k = c; k < wide; k++)
            {
                mpfr_mul(piece, factor, W(c, k), RN);
                mpfr_sub(W(r, k), W(r, k), piece, RN);
            }
        }
    }

    /* What is left on the right-hand side, over the pivots. */
    if (inverse)
        for (r = 0; r < n; r++)
            for (c = 0; c < n; c++)
            {
                mpfr_div(W(r, c + n), W(r, c + n), W(r, r), RN);
                CELL(inverse, r, c) = W(r, c + n);
            }
#undef W
    return det;
}

/*************************************************************
 * Function:    lm_inverse
 * Input:       m (const LongMat*)
 * Output:      LongMat* — or NULL if it has none
 **************************************************************/
static LongMat *lm_inverse(const LongMat *m)
{
    LongMat *result;

    if (m->rows != m->cols)
    {
        printf("inv: matrix must be square (got %dx%d)\n", m->rows, m->cols);
        return NULL;
    }
    result = lm_new(m->rows, m->cols);
    if (mpfr_zero_p(lm_reduce(m, result)))
    {
        printf("inv: matrix is singular\n");
        return NULL;
    }
    result->unit = quantity_pow(quantity_of(1.0, &m->unit), -1.0).unit;
    return result;
}

/*************************************************************
 * Function:    lm_rotate
 * Input:       x, y (mpfr_ptr) — a pair of numbers, changed in place
 *              s, t (mpfr_ptr) — sine, and tangent of half the angle
 * Output:      void — the pair turned through that angle
 **************************************************************/
static void lm_rotate(mpfr_ptr x, mpfr_ptr y, mpfr_ptr s, mpfr_ptr t,
                      mpfr_ptr work1, mpfr_ptr work2)
{
    /* x' = x - s(y + t x),  y' = y + s(x - t y): kinder to small angles than
       the textbook version. */
    mpfr_mul(work1, t, x, RN);  mpfr_add(work1, work1, y, RN);  mpfr_mul(work1, work1, s, RN);
    mpfr_mul(work2, t, y, RN);  mpfr_sub(work2, x, work2, RN);  mpfr_mul(work2, work2, s, RN);
    mpfr_sub(x, x, work1, RN);
    mpfr_add(y, y, work2, RN);
}

/*************************************************************
 * Function:    lm_eigen
 * Input:       m           (const LongMat*) — symmetric
 *              wantVectors (int)            — 1 for eigenvectors, 0 for values
 * Output:      LongMat* — a column of eigenvalues, smallest first, or a matrix
 *              whose columns are the matching eigenvectors; NULL if refused
 * Description: Jacobi's method: keep turning pairs of axes until nothing is
 *              left off the diagonal.  Slower than the one in matrix.c and
 *              gets every digit right, which is the point of being here.
 **************************************************************/
static LongMat *lm_eigen(const LongMat *m, int wantVectors)
{
    int       n = m->rows, sweep, p, q, k, r;
    LongMat  *a, *v, *result;
    int      *order;
    mpfr_ptr  tiny, theta, t, c, s, half, step, work1, work2;

    if (m->rows != m->cols)
    {
        printf("eig: matrix must be square (got %dx%d)\n", m->rows, m->cols);
        return NULL;
    }

    /* Working copy, and the axes, which start out unturned. */
    a = lm_new(n, n);
    v = lm_new(n, n);
    for (p = 0; p < n; p++)
        for (q = 0; q < n; q++)
        {
            CELL(a, p, q) = num_new();
            mpfr_set(CELL(a, p, q), CELL(m, p < q ? p : q, p < q ? q : p), RN);
            CELL(v, p, q) = num_int(p == q);
        }

    tiny = num_new();  theta = num_new();  t     = num_new();  c     = num_new();
    s    = num_new();  half  = num_new();  step  = num_new();  work1 = num_new();
    work2 = num_new();

    /* Symmetric matrices only.  Check, rather than quietly return nonsense.
       Mirror images must agree to the last digit or so of the biggest entry. */
    mpfr_mul(tiny, lm_largest(m), num_power_of_ten(1 - math_digits), RN);
    for (p = 0; p < n; p++)
        for (q = p + 1; q < n; q++)
        {
            mpfr_sub(step, CELL(m, p, q), CELL(m, q, p), RN);
            if (mpfr_cmpabs(step, tiny) <= 0) continue;
            printf("eig: matrix must be symmetric (row %d col %d is %s, but row %d col %d is %s)\n",
                   p + 1, q + 1, num_text(CELL(m, p, q)), q + 1, p + 1, num_text(CELL(m, q, p)));
            return NULL;
        }

    /* From here on, "tiny" means too small to be worth another turn. */
    mpfr_mul(tiny, lm_largest(m), num_power_of_ten(-math_digits - 12), RN);

    for (sweep = 0; ; sweep++)
    {
        int turned = 0;

        for (p = 0; p < n - 1; p++)
            for (q = p + 1; q < n; q++)
            {
                if (mpfr_cmpabs(CELL(a, p, q), tiny) <= 0) continue;
                turned = 1;

                /* The angle that makes this pair vanish. */
                mpfr_sub(theta, CELL(a, q, q), CELL(a, p, p), RN);
                mpfr_div(theta, theta, CELL(a, p, q), RN);
                mpfr_div_ui(theta, theta, 2, RN);
                mpfr_sqr(work1, theta, RN);
                mpfr_add_ui(work1, work1, 1, RN);
                mpfr_sqrt(work1, work1, RN);
                mpfr_abs(work2, theta, RN);
                mpfr_add(work1, work1, work2, RN);
                mpfr_ui_div(t, 1, work1, RN);
                if (mpfr_sgn(theta) < 0) mpfr_neg(t, t, RN);
                mpfr_sqr(work1, t, RN);
                mpfr_add_ui(work1, work1, 1, RN);
                mpfr_rec_sqrt(c, work1, RN);
                mpfr_mul(s, t, c, RN);
                mpfr_add_ui(half, c, 1, RN);
                mpfr_div(half, s, half, RN);

                /* Diagonal first, then the rest of both rows and columns. */
                mpfr_mul(step, t, CELL(a, p, q), RN);
                mpfr_sub(CELL(a, p, p), CELL(a, p, p), step, RN);
                mpfr_add(CELL(a, q, q), CELL(a, q, q), step, RN);
                mpfr_set_ui(CELL(a, p, q), 0, RN);
                mpfr_set_ui(CELL(a, q, p), 0, RN);
                for (k = 0; k < n; k++)
                {
                    if (k != p && k != q)
                    {
                        lm_rotate(CELL(a, k, p), CELL(a, k, q), s, half, work1, work2);
                        mpfr_set(CELL(a, p, k), CELL(a, k, p), RN);
                        mpfr_set(CELL(a, q, k), CELL(a, k, q), RN);
                    }
                    if (wantVectors) lm_rotate(CELL(v, k, p), CELL(v, k, q), s, half, work1, work2);
                }
            }
        if (!turned) break;
        if (sweep == EIG_MAX_SWEEPS) { printf("eig: did not converge\n"); return NULL; }
    }

    /* Smallest eigenvalue first. */
    order = line_alloc((size_t)n * sizeof(int));
    for (p = 0; p < n; p++)
    {
        for (k = p; k > 0 && mpfr_greater_p(CELL(a, order[k - 1], order[k - 1]), CELL(a, p, p)); k--)
            order[k] = order[k - 1];
        order[k] = p;
    }

    if (!wantVectors)
    {
        result = lm_new(n, 1);
        for (p = 0; p < n; p++) result->cell[p] = CELL(a, order[p], order[p]);
        result->unit = m->unit;
        return result;
    }

    /* Same sign rule as matrix.c: the largest entry of each is positive. */
    result = lm_new(n, n);
    for (p = 0; p < n; p++)
    {
        int big = 0;

        for (r = 1; r < n; r++)
            if (mpfr_cmpabs(CELL(v, r, order[p]), CELL(v, big, order[p])) > 0) big = r;
        q = mpfr_sgn(CELL(v, big, order[p])) < 0;
        for (r = 0; r < n; r++)
        {
            if (q) mpfr_neg(CELL(v, r, order[p]), CELL(v, r, order[p]), RN);
            CELL(result, r, p) = CELL(v, r, order[p]);
        }
    }
    return result;
}

/*************************************************************
 * Function:    lm_top
 * Input:       m (const LongMat*), count (double) — how many to keep
 * Output:      LongMat* — the largest values beside their positions from 1
 **************************************************************/
static LongMat *lm_top(const LongMat *m, double count)
{
    int      n = m->rows * m->cols, keep, i, k, best;
    char    *used;
    LongMat *result;

    if (!(count >= 1.0))
    {
        printf("vtop: ask for at least 1 value, as in vtop($v, 3)\n");
        return NULL;
    }
    keep   = (count >= n) ? n : (int)count;
    used   = line_alloc((size_t)n);
    result = lm_new(keep, 2);

    /* Pick the biggest left, over and over.  A tie goes to whoever came first,
       and anything that is not a number goes last. */
    for (k = 0; k < keep; k++)
    {
        for (best = -1, i = 0; i < n; i++)
        {
            if (used[i]) continue;
            if (best < 0 || (mpfr_nan_p(m->cell[best]) && !mpfr_nan_p(m->cell[i])) ||
                mpfr_greater_p(m->cell[i], m->cell[best])) best = i;
        }
        used[best]         = 1;
        CELL(result, k, 0) = m->cell[best];
        CELL(result, k, 1) = num_int(best + 1);
    }
    return result;
}

/*************************************************************
 * Function:    lm_linspace
 * Input:       from, to (mpfr_ptr), count (int)
 * Output:      LongMat* — a column of evenly spaced values
 **************************************************************/
static LongMat *lm_linspace(mpfr_ptr from, mpfr_ptr to, int count)
{
    LongMat *result;
    int      i;

    if (count < 1) count = 1;
    result          = lm_new(count, 1);
    result->cell[0] = from;
    for (i = 1; i < count; i++)
    {
        mpfr_ptr x = result->cell[i] = num_new();

        mpfr_sub(x, to, from, RN);
        mpfr_mul_si(x, x, i, RN);
        mpfr_div_si(x, x, count - 1, RN);
        mpfr_add(x, x, from, RN);
    }
    return result;
}

/*************************************************************
 * Function:    lm_literal
 * Input:       void — expr is at the '['
 * Output:      LongMat* — or NULL if the rows do not match
 **************************************************************/
static LongMat *lm_literal(void)
{
    mpfr_ptr *cell = NULL, *grown, x;
    size_t    room = 0, total = 0;
    int       rows = 0, wide = -1, inRow = 0;
    LongMat  *result;

    for (expr++; ; )
    {
        while (*expr == ' ' || *expr == '\t' || *expr == ',') expr++;

        /* End of a row, or of everything.  A trailing ';' ends no extra row. */
        if (!*expr || *expr == ']' || *expr == ';')
        {
            if (*expr == ';' || inRow > 0)
            {
                if (wide < 0) wide = inRow;
                else if (inRow != wide)
                {
                    printf((*expr == ';') ? "matrix literal: row widths differ\n"
                                          : "matrix literal: last row width differs\n");
                    return NULL;
                }
                rows++;
                inRow = 0;
            }
            if (*expr != ';') break;
            expr++;
            continue;
        }

        x = read_number();
        if (!x) { expr++; continue; }

        /* [1[m] 2[m]]: one unit covers the whole matrix, so it goes outside. */
        if (*expr == '[')
        {
            unit_fail("Put the unit after the whole matrix, like [1 2 3][m].");
            return NULL;
        }
        if (total == room)
        {
            grown = line_alloc((room = room ? 2 * room : 64) * sizeof(mpfr_ptr));
            if (total) memcpy(grown, cell, total * sizeof(mpfr_ptr));
            cell = grown;
        }
        cell[total++] = x;
        inRow++;
    }
    if (*expr == ']') expr++;
    if (rows == 0 || wide <= 0)
    {
        printf("matrix literal: empty matrix\n");
        return NULL;
    }
    result = lm_new(rows, wide);
    memcpy(result->cell, cell, total * sizeof(mpfr_ptr));
    return result;
}

/*************************************************************
 * Function:    lm_function
 * Input:       void — expr is at the first letter of a function name
 * Output:      LongMat* — or NULL on any error, already reported
 **************************************************************/
static LongMat *lm_function(void)
{
    char     funcName[32];
    LongMat *arg, *result;
    LongQ    from, to;
    double   count;
    int      i;

    read_name(funcName, sizeof(funcName));
    skip_char('(');

    if (is_one_of(funcName, "transpose inv eig eigvec"))
    {
        arg = lm_expression();
        skip_char(')');
        if (!arg) return NULL;
        if (strcmp(funcName, "transpose") == 0) return lm_transpose(arg);
        if (strcmp(funcName, "inv")       == 0) return lm_inverse(arg);
        return lm_eigen(arg, strcmp(funcName, "eigvec") == 0);
    }
    if (strcmp(funcName, "scale") == 0)
    {
        arg = lm_expression();
        skip_char(',');
        from = lq_expression();
        skip_char(')');
        return arg ? lm_scale(arg, from) : NULL;
    }
    if (strcmp(funcName, "vtop") == 0)
    {
        arg = lm_expression();
        skip_char(',');
        count = lq_need_count(lq_expression(), "The count in vtop()");
        skip_char(')');
        if (!arg) return NULL;
        if (!unit_is_plain(&arg->unit))
        {
            unit_fail("vtop() lists values beside their positions, so it can't keep a unit. "
                      "Give it a plain list.");
            return NULL;
        }
        return lm_top(arg, count);
    }
    if (strcmp(funcName, "linspace") == 0)
    {
        from = lq_expression();
        skip_char(',');
        to = lq_expression();
        skip_char(',');
        count = lq_need_count(lq_expression(), "The count in linspace()");
        skip_char(')');
        to           = lq_match(to, from, "compare");
        result       = lm_linspace(from.value, to.value, (int)count);
        result->unit = from.unit;
        return result;
    }
    if (strcmp(funcName, "zeros") == 0 || strcmp(funcName, "ones") == 0)
    {
        count = lq_need_count(lq_expression(), (funcName[0] == 'z') ? "The count in zeros()"
                                                                    : "The count in ones()");
        skip_char(')');
        result = lm_new((count < 1.0) ? 1 : (int)count, 1);
        for (i = 0; i < result->rows; i++) result->cell[i] = num_int(funcName[0] == 'o');
        return result;
    }

    printf("Unknown matrix function: %s\n", funcName);
    while (*expr && *expr != ')') expr++;
    if (*expr == ')') expr++;
    return NULL;
}

/*************************************************************
 * Function:    lm_primary
 * Input:       void — reads from the global cursor expr
 * Output:      LongMat* — one matrix, with its [unit] if one follows, or NULL
 **************************************************************/
static LongMat *lm_primary(void)
{
    char        name[32];
    LongMat    *result = NULL;
    Matrix     *stored;
    const char *scan;
    Unit        unit;

    skip_spaces();
    if      (*expr == '[') result = lm_literal();
    else if (*expr == '(')
    {
        expr++;
        result = lm_expression();
        skip_char(')');
    }
    else if (*expr == '$')
    {
        expr++;
        read_name(name, sizeof(name));
        stored = get_mat_var(name);
        if (stored) result = lm_from(stored);
        else        printf("Unknown matrix variable: $%s\n", name);
    }
    else if (isalpha((unsigned char)*expr)) result = lm_function();
    else printf("Matrix parse error near: %.12s\n", expr);

    scan = expr;
    while (isspace((unsigned char)*scan)) scan++;
    if (!result || *scan != '[') return result;

    expr = unit_read_bracket(scan, &unit);
    if (!unit_error && !unit_is_plain(&result->unit)) refuse_second_unit(&result->unit, &unit);
    if (unit_error) return NULL;
    result->unit = unit;
    return result;
}

/*************************************************************
 * Function:    lm_term
 * Input:       void — reads from the global cursor expr
 * Output:      LongMat* — a run of matrix '*', or NULL
 **************************************************************/
static LongMat *lm_term(void)
{
    LongMat *left = lm_primary(), *right;

    for (skip_spaces(); *expr == '*'; skip_spaces())
    {
        expr++;
        right = lm_primary();
        left  = (left && right) ? lm_multiply(left, right) : NULL;
    }
    return left;
}

/*************************************************************
 * Function:    lm_expression
 * Input:       void — reads from the global cursor expr
 * Output:      LongMat* — a run of matrix '+' and '-', or NULL
 **************************************************************/
static LongMat *lm_expression(void)
{
    LongMat *left = lm_term(), *right;
    char     sign;

    for (skip_spaces(); *expr == '+' || *expr == '-'; skip_spaces())
    {
        sign  = *expr++;
        right = lm_term();
        left  = (left && right) ? lm_sum(left, right, sign) : NULL;
    }
    return left;
}

/* ═══════════════════════════════════════════════════════════
   RUNNING A LINE
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    save_scalar
 * Input:       name (const char*), q (LongQ)
 * Output:      void — stored both ways, long and double
 **************************************************************/
static void save_scalar(const char *name, LongQ q)
{
    set_var_quantity(name, q_short(q));
    long_give(name, store_make(&q.value, 1));
}

/*************************************************************
 * Function:    save_matrix
 * Input:       name (const char*), m (const LongMat*)
 * Output:      void — stored both ways, long and double
 **************************************************************/
static void save_matrix(const char *name, const LongMat *m)
{
    Matrix *stored = mat_new(m->rows, m->cols);
    int     i, n = m->rows * m->cols;

    for (i = 0; i < n; i++) stored->data[i] = mpfr_get_d(m->cell[i], RN);
    stored->unit = m->unit;
    stored->big  = store_make(m->cell, n);
    set_mat_var(name, stored);
}

/*************************************************************
 * Function:    run_scalar
 * Input:       text (const char*) — a formula
 *              name (const char*) — variable to store it in, or NULL
 * Output:      void — the answer on stdout, or the refusal
 **************************************************************/
static void run_scalar(const char *text, const char *name)
{
    char  label[40] = "";
    LongQ result;
    Unit  target;

    expr   = text;
    result = lq_comparison();
    if (!unit_error && parse_to_unit(&target)) result = lq_to(result, &target);

    /* A refused calculation leaves the variable as it was. */
    if (unit_error) return;
    if (name)
    {
        save_scalar(name, result);
        snprintf(label, sizeof(label), "$%s = ", name);
    }
    lq_print(label, result);
}

/*************************************************************
 * Function:    run_matrix
 * Input:       text (const char*), name (const char*) — as for run_scalar
 * Output:      void — the answer on stdout, or the refusal
 **************************************************************/
static void run_matrix(const char *text, const char *name)
{
    LongMat *result;
    Unit     target;
    int      i;

    expr   = text;
    result = lm_expression();
    if (result && !unit_error && parse_to_unit(&target))
    {
        for (i = 0; i < result->rows * result->cols && !unit_error; i++)
            result->cell[i] = lq_to(q_make(result->cell[i], &result->unit), &target).value;
        result->unit = target;
    }
    if (!result || unit_error) return;
    if (name) save_matrix(name, result);
    lm_print(result, name);
}

/*************************************************************
 * Function:    run_determinant
 * Input:       text (const char*) — what follows "det("
 * Output:      void — the answer on stdout, or the refusal
 **************************************************************/
static void run_determinant(const char *text)
{
    LongMat *m;
    LongQ    result;
    Unit     target;

    expr = text;
    m    = lm_expression();
    skip_char(')');
    if (!m || unit_error) return;
    if (m->rows != m->cols)
    {
        printf("det: matrix must be square (got %dx%d)\n", m->rows, m->cols);
        lq_print("", q_int(0));
        return;
    }

    /* An n x n determinant is a sum of products of n elements. */
    result = lq_power(q_make(num_int(1), &m->unit), num_int(m->rows));
    if (unit_error) return;
    result = q_make(lm_reduce(m, NULL), &result.unit);
    if (parse_to_unit(&target)) result = lq_to(result, &target);
    if (!unit_error) lq_print("", result);
}

/*************************************************************
 * Function:    long_line
 * Input:       line (const char*) — an assignment or a formula
 * Output:      void — the answer on stdout
 * Description: Sorts out what kind of line it is, the same way main() does.
 **************************************************************/
void long_line(const char *line)
{
    const char *equals = strchr(line, '=');
    const char *start  = line;
    char        name[32];
    int         len;

    while (isspace((unsigned char)*start)) start++;

    /* $name = something, but not $name == something. */
    if (line[0] == '$' && equals && equals[1] != '=' && !strchr("!<>", equals[-1]))
    {
        memset(name, 0, sizeof(name));
        sscanf(line + 1, "%31[^=]", name);
        for (len = (int)strlen(name); len > 0 && isspace((unsigned char)name[len - 1]); )
            name[--len] = '\0';

        if (is_matrix_context(equals + 1)) run_matrix(equals + 1, name);
        else                               run_scalar(equals + 1, name);
    }
    else if (strncmp(start, "det(", 4) == 0) run_determinant(start + 4);
    else if (is_matrix_context(line))        run_matrix(line, NULL);
    else                                     run_scalar(line, NULL);

    line_free();
}

/*************************************************************
 * Function:    long_note_command
 * Input:       line (const char*) — the whole line as typed
 * Output:      void — a reminder on stdout, if one is due
 * Description: Commands such as darcy work in doubles whatever digits is set
 *              to.  Better to say so than to let 15 good digits pass for 50.
 **************************************************************/
void long_note_command(const char *line)
{
    static const char *const commands[] = {
        "manning", "reynolds", "bernoulli", "orifice", "darcy", "navier", "channel",
        "slittest", "stress", "mohrs", "beam", "specheat", "idealgas", "heatcond",
        "pid", "bldc", "stepper", "bode", "schrodinger", "asteroid", "nbody",
        "ifft", "fft",
    };
    size_t i;

    if (!long_active()) return;
    for (i = 0; i < sizeof(commands) / sizeof(commands[0]); i++)
        if (strncmp(line, commands[i], strlen(commands[i])) == 0)
        {
            printf("  (digits is %ld, but commands work to %d.)\n", math_digits, FPU_DIGITS);
            return;
        }
}

/* ═══════════════════════════════════════════════════════════
   THE SETTING, AND SHOWING VARIABLES
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    long_active
 * Input:       void
 * Output:      int — 1 if formulas should come here instead of the FPU
 **************************************************************/
int long_active(void) { return math_digits > FPU_DIGITS; }

/*************************************************************
 * Function:    shown_digits
 * Input:       void
 * Output:      int — digits to print for a number held in a double
 **************************************************************/
int shown_digits(void) { return long_active() ? FPU_DIGITS : (int)math_digits; }

/*************************************************************
 * Function:    digits_command
 * Input:       args (const char*) — what follows "digits": a number, or nothing
 * Output:      void — the setting is changed, or shown
 **************************************************************/
void digits_command(const char *args)
{
    char  *end;
    double wanted;

    while (isspace((unsigned char)*args)) args++;
    if (*args)
    {
        wanted = strtod(args, &end);
        while (isspace((unsigned char)*end)) end++;
        if (end == args || *end || !(wanted >= 1.0) || wanted != floor(wanted))
        {
            printf("digits needs a whole number, such as: digits 50\n");
            return;
        }
        if (wanted > MOST_DIGITS)
        {
            printf("The most digits I can work with is %ld.\n", MOST_DIGITS);
            return;
        }
        math_digits = (long)wanted;
    }

    if (long_active())
        printf("digits = %ld  (long math)\n", math_digits);
    else
        printf("digits = %ld  (fast math)\n", math_digits);
}

/*************************************************************
 * Function:    long_list_vars
 * Input:       void
 * Output:      void — every number variable at the current length
 **************************************************************/
void long_list_vars(void)
{
    Variable *node;
    char      label[40];

    printf("\n  Scalar variables:\n");
    for (node = vars; node; node = node->next)
    {
        snprintf(label, sizeof(label), "    $%-20s = ", node->name);
        lq_print(label, lq_get_var(node->name));
    }
    printf("\n");
    line_free();
}

/*************************************************************
 * Function:    long_list_mats
 * Input:       void
 * Output:      void — every matrix variable at the current length
 **************************************************************/
void long_list_mats(void)
{
    MatVar *node;

    printf("\n  Matrix variables:\n");
    for (node = mat_vars; node; node = node->next)
    {
        printf("    $%s  [%dx%d]\n", node->name, node->mat->rows, node->mat->cols);
        lm_print(lm_from(node->mat), NULL);
        line_free();
    }
    printf("\n");
}

/*************************************************************
 * Function:    value_command
 * Input:       args (const char*) — what follows "value": "$name"
 * Output:      void — the variable as a double, with nothing rounded off
 * Description: For programs that read parse's answers, Mathrix above all.
 *              "$name" shows what a person asked to see; this gives what a
 *              drawing needs, whatever digits is set to.
 **************************************************************/
void value_command(const char *args)
{
    char      name[32], text[40], unitText[UNIT_TEXT_LEN];
    Variable *node;

    expr = args;
    skip_char('$');
    read_name(name, sizeof(name));
    node = find_variable(name);
    if (!node && is_mat_var(name)) { mat_print(get_mat_var(name), NULL); return; }
    if (!node) { printf("Unknown variable: %s\n", name); return; }

    shortest_text(node->value, text, sizeof(text));
    if (unit_is_plain(&node->unit)) printf("%s\n", text);
    else printf("%s[%s]\n", text, unit_to_text(&node->unit, unitText, sizeof(unitText)));
}
