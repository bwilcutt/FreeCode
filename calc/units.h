/* =============================================================================
 * File:         units.h
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-26
 * Description:  Units of measurement for parse.  A Quantity is a number plus
 *               the unit it was typed with, so 10[ft] stays 10 and "ft" until
 *               somebody asks for something else.
 *
 *               The rules, as a user sees them:
 *                 10[ft]              a number with a unit
 *                 10[ft] + 2[m]       converted; answer in the first unit
 *                 10[ft] + 2          refused: 2 what?
 *                 5[kg] * 2[m/s^2]    named when there is one obvious name (N)
 *                 100[N] * 2[m]       left as N*m; could be torque or energy
 *                 $d to [m]           converts the answer
 *
 *               A number without a unit behaves exactly as it always has.
 * ============================================================================= */
#ifndef UNITS_H
#define UNITS_H

/* Base dimensions: length, mass, time, current, temperature, amount. */
#define UNIT_DIMS       6

/* Most different symbols one unit can hold.  Nobody needs nine. */
#define UNIT_MAX_TERMS  8

/* Room for a unit, or a number with its unit, written out as text. */
#define UNIT_TEXT_LEN   160

/* One symbol raised to a power: the "s^2" in m/s^2. */
typedef struct {
    short  symbol;      /* row in the unit table                  */
    short  prefix;      /* row in the prefix table, 0 = no prefix */
    double power;
} UnitTerm;

/* A whole unit.  count == 0 means "plain number". */
typedef struct {
    int      count;
    UnitTerm term[UNIT_MAX_TERMS];
} Unit;

/* A number and its unit, in the units the user typed. */
typedef struct {
    double value;
    Unit   unit;
} Quantity;

/* What the unit table knows about one symbol. */
typedef struct {
    const char *symbol;         /* without its prefix                      */
    double      scale;          /* how many SI units it is                 */
    double      prefixScale;    /* 1000 for k, 1 for no prefix             */
    double      offset;         /* degC and degF: where zero sits          */
    double      angle;          /* 1 for radians and friends               */
    double      cycles;         /* 1 for Hz                                */
} UnitFacts;

/* ── errors ──
   A refusal prints one plain-English line and raises this flag.  The caller
   checks it before printing or storing an answer. */
extern int  unit_error;
extern void unit_fail(const char *format, ...);

/* ── making and reading ── */
extern Quantity    quantity_plain(double value);
extern Quantity    quantity_of(double value, const Unit *unit);
extern int         unit_is_plain(const Unit *unit);
extern int         unit_parse(const char *text, Unit *out);
extern const char *unit_read_bracket(const char *text, Unit *out);
extern char       *unit_to_text(const Unit *unit, char *out, int outLen);
extern char       *quantity_to_text(const Quantity *q, char *out, int outLen);
extern const char *unit_kind(const Unit *unit, char *out, int outLen);

/* ── converting ── */
extern int      unit_same_kind(const Unit *a, const Unit *b);
extern int      quantity_convert(const Quantity *q, const Unit *target,
                                 int isChange, double *out);
extern Quantity quantity_to(Quantity q, const Unit *target);
extern Quantity quantity_match(Quantity q, const Quantity *like, const char *verb);
extern int      unit_is_reading(const Unit *unit);
extern Unit     unit_of_change(const Unit *unit);
extern void     unit_term_facts(const UnitTerm *term, UnitFacts *facts);

/* ── arithmetic ── */
extern Quantity quantity_add(Quantity a, Quantity b);
extern Quantity quantity_sub(Quantity a, Quantity b);
extern Quantity quantity_mul(Quantity a, Quantity b);
extern Quantity quantity_div(Quantity a, Quantity b);
extern Quantity quantity_pow(Quantity base, double power);
extern double   quantity_need_plain(Quantity q, const char *who);
extern double   quantity_need_angle(Quantity q, const char *who);

/* ── the "units" command ── */
extern void units_list(const char *args);

#endif /* UNITS_H */
