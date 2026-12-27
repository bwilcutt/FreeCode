/* =============================================================================
 * File:         units.c
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-26
 * Description:  Units of measurement for parse: the table of units, reading and
 *               writing them, converting between them, and arithmetic that keeps
 *               track of them.  See units.h for the rules a user sees.
 *
 *               To add a unit, add one row to unitTable[].  That is all.
 *
 *               Three things that are less obvious than they look:
 *                 - Values stay in the unit they were typed in.  10[ft] is
 *                   stored as 10, not 3.048, so nothing gets rounded until
 *                   there is a real reason to convert.
 *                 - Celsius and Fahrenheit do not start at zero heat.  A lone
 *                   degC or degF is a thermometer reading; inside a bigger unit
 *                   such as J/(kg*degC) it is only a size of step.
 *                 - Hz counts turns, rad/s counts radians, and rpm counts turns
 *                   per minute.  They are all "one over time" on paper, which is
 *                   how people lose a factor of 6.28 and an afternoon.
 * ============================================================================= */
#include "units.h"
#include "longmath.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define TWO_PI (2.0 * M_PI)

/* ═══════════════════════════════════════════════════════════
   THE TABLES
   ═══════════════════════════════════════════════════════════ */

/* What a unit is allowed to do. */
#define U_PREFIX  1     /* takes metric prefixes: mm, kPa, GHz            */
#define U_US      2     /* US customary                                   */
#define U_FORCE   4     /* a force: times a length, may be a torque       */
#define U_ENERGY  8     /* an energy                                      */
#define U_BASE    16    /* one of the plain metric building blocks        */

typedef struct {
    const char *symbol;
    const char *group;              /* heading in the "units" listing     */
    double      dim[UNIT_DIMS];     /* m, kg, s, A, K, mol                */
    double      angle;              /* 1 for radians and friends          */
    double      cycles;             /* 1 for Hz                           */
    double      scale;              /* how many SI units this one is      */
    double      offset;             /* degC and degF: where zero sits     */
    int         flags;
    const char *name;               /* spelled out; after a comma, a note */
    const char *common;             /* everyday prefixed forms of it      */
} UnitDef;

static const UnitDef unitTable[] = {
    /* symbol   group                 m  kg   s   A   K mol  ang cyc  scale             offset  flags,  name, common forms */
    { "m",      "Length",           { 1,  0,  0,  0,  0,  0 }, 0, 0, 1.0,                0, U_PREFIX | U_BASE,
      "meter", "km cm mm um nm" },
    { "in",     "Length",           { 1,  0,  0,  0,  0,  0 }, 0, 0, 0.0254,             0, U_US,
      "inch", "" },
    { "ft",     "Length",           { 1,  0,  0,  0,  0,  0 }, 0, 0, 0.3048,             0, U_US,
      "foot", "" },
    { "yd",     "Length",           { 1,  0,  0,  0,  0,  0 }, 0, 0, 0.9144,             0, U_US,
      "yard", "" },
    { "mi",     "Length",           { 1,  0,  0,  0,  0,  0 }, 0, 0, 1609.344,           0, U_US,
      "mile", "" },
    { "AU",     "Length",           { 1,  0,  0,  0,  0,  0 }, 0, 0, 149597870700.0,     0, 0,
      "astronomical unit, Earth to Sun", "" },

    { "g",      "Mass",             { 0,  1,  0,  0,  0,  0 }, 0, 0, 1e-3,               0, U_PREFIX | U_BASE,
      "gram", "kg mg ug" },
    { "lb",     "Mass",             { 0,  1,  0,  0,  0,  0 }, 0, 0, 0.45359237,         0, U_US,
      "pound, as a mass", "" },
    { "slug",   "Mass",             { 0,  1,  0,  0,  0,  0 }, 0, 0, 4.4482216152605 / 0.3048, 0, U_US,
      "slug", "" },

    { "s",      "Time",             { 0,  0,  1,  0,  0,  0 }, 0, 0, 1.0,                0, U_PREFIX | U_BASE,
      "second", "ms us ns" },
    { "min",    "Time",             { 0,  0,  1,  0,  0,  0 }, 0, 0, 60.0,               0, 0,
      "minute", "" },
    { "hr",     "Time",             { 0,  0,  1,  0,  0,  0 }, 0, 0, 3600.0,             0, 0,
      "hour", "" },
    { "day",    "Time",             { 0,  0,  1,  0,  0,  0 }, 0, 0, 86400.0,            0, 0,
      "day", "" },
    { "yr",     "Time",             { 0,  0,  1,  0,  0,  0 }, 0, 0, 86400.0 * 365.25,   0, 0,
      "year of 365.25 days", "" },

    { "N",      "Force",            { 1,  1, -2,  0,  0,  0 }, 0, 0, 1.0,                0, U_PREFIX | U_FORCE,
      "newton", "kN MN mN" },
    { "lbf",    "Force",            { 1,  1, -2,  0,  0,  0 }, 0, 0, 4.4482216152605,    0, U_US | U_FORCE,
      "pound-force, the weight of one pound", "" },

    { "Pa",     "Pressure",         {-1,  1, -2,  0,  0,  0 }, 0, 0, 1.0,                0, U_PREFIX,
      "pascal", "kPa MPa GPa" },
    { "bar",    "Pressure",         {-1,  1, -2,  0,  0,  0 }, 0, 0, 1e5,                0, U_PREFIX,
      "bar", "mbar" },
    { "atm",    "Pressure",         {-1,  1, -2,  0,  0,  0 }, 0, 0, 101325.0,           0, 0,
      "standard atmosphere", "" },
    { "psi",    "Pressure",         {-1,  1, -2,  0,  0,  0 }, 0, 0, 4.4482216152605 / (0.0254 * 0.0254), 0, U_US,
      "pound-force per square inch", "" },

    { "J",      "Energy",           { 2,  1, -2,  0,  0,  0 }, 0, 0, 1.0,                0, U_PREFIX | U_ENERGY,
      "joule", "kJ MJ mJ" },
    { "cal",    "Energy",           { 2,  1, -2,  0,  0,  0 }, 0, 0, 4.184,              0, U_PREFIX | U_ENERGY,
      "calorie", "kcal" },
    { "BTU",    "Energy",           { 2,  1, -2,  0,  0,  0 }, 0, 0, 1055.05585262,      0, U_US | U_ENERGY,
      "British thermal unit", "" },
    { "eV",     "Energy",           { 2,  1, -2,  0,  0,  0 }, 0, 0, 1.602176634e-19,    0, U_PREFIX | U_ENERGY,
      "electron-volt", "keV MeV" },

    { "W",      "Power",            { 2,  1, -3,  0,  0,  0 }, 0, 0, 1.0,                0, U_PREFIX,
      "watt", "kW MW mW" },
    { "hp",     "Power",            { 2,  1, -3,  0,  0,  0 }, 0, 0, 550.0 * 0.3048 * 4.4482216152605, 0, U_US,
      "horsepower", "" },

    { "A",      "Electrical",       { 0,  0,  0,  1,  0,  0 }, 0, 0, 1.0,                0, U_PREFIX | U_BASE,
      "amp", "mA uA" },
    { "V",      "Electrical",       { 2,  1, -3, -1,  0,  0 }, 0, 0, 1.0,                0, U_PREFIX,
      "volt", "kV mV" },
    { "ohm",    "Electrical",       { 2,  1, -3, -2,  0,  0 }, 0, 0, 1.0,                0, U_PREFIX,
      "ohm", "kohm Mohm mohm" },
    { "F",      "Electrical",       {-2, -1,  4,  2,  0,  0 }, 0, 0, 1.0,                0, U_PREFIX,
      "farad", "uF nF pF" },
    { "H",      "Electrical",       { 2,  1, -2, -2,  0,  0 }, 0, 0, 1.0,                0, U_PREFIX,
      "henry", "mH uH" },
    { "C",      "Electrical",       { 0,  0,  1,  1,  0,  0 }, 0, 0, 1.0,                0, U_PREFIX,
      "coulomb", "mC uC" },

    { "rad",    "Angle, rotation",  { 0,  0,  0,  0,  0,  0 }, 1, 0, 1.0,                0, U_PREFIX,
      "radian", "mrad" },
    { "deg",    "Angle, rotation",  { 0,  0,  0,  0,  0,  0 }, 1, 0, M_PI / 180.0,       0, 0,
      "degree", "" },
    { "rev",    "Angle, rotation",  { 0,  0,  0,  0,  0,  0 }, 1, 0, TWO_PI,             0, 0,
      "revolution", "" },
    { "rpm",    "Angle, rotation",  { 0,  0, -1,  0,  0,  0 }, 1, 0, TWO_PI / 60.0,      0, 0,
      "revolutions per minute", "" },
    { "Hz",     "Angle, rotation",  { 0,  0, -1,  0,  0,  0 }, 0, 1, 1.0,                0, U_PREFIX,
      "hertz, one cycle per second", "kHz MHz GHz" },

    { "L",      "Volume",           { 3,  0,  0,  0,  0,  0 }, 0, 0, 1e-3,               0, U_PREFIX,
      "liter", "mL" },
    { "gal",    "Volume",           { 3,  0,  0,  0,  0,  0 }, 0, 0, 3.785411784e-3,     0, U_US,
      "US gallon", "" },

    { "K",      "Temperature",      { 0,  0,  0,  0,  1,  0 }, 0, 0, 1.0,                0, U_PREFIX | U_BASE,
      "kelvin", "mK" },
    { "degC",   "Temperature",      { 0,  0,  0,  0,  1,  0 }, 0, 0, 1.0,           273.15, 0,
      "degree Celsius", "" },
    { "degF",   "Temperature",      { 0,  0,  0,  0,  1,  0 }, 0, 0, 5.0 / 9.0,     459.67, U_US,
      "degree Fahrenheit", "" },
    { "degR",   "Temperature",      { 0,  0,  0,  0,  1,  0 }, 0, 0, 5.0 / 9.0,          0, U_US,
      "degree Rankine", "" },

    { "mol",    "Amount",           { 0,  0,  0,  0,  0,  1 }, 0, 0, 1.0,                0, U_PREFIX | U_BASE,
      "mole", "mmol kmol" },
    { "lbmol",  "Amount",           { 0,  0,  0,  0,  0,  1 }, 0, 0, 453.59237,          0, U_US,
      "pound-mole", "" },
};
#define UNIT_COUNT ((int)(sizeof(unitTable) / sizeof(unitTable[0])))

/* Metric prefixes.  Row 0 is "none".  Case matters: a milliwatt and a
   megawatt differ by a billion, and only one of them needs a fence. */
typedef struct { const char *symbol; double scale; int naming; const char *name; } PrefixDef;
static const PrefixDef prefixTable[] = {
    { "",  1.0,   1, ""      },
    { "k", 1e3,   1, "kilo"  },
    { "M", 1e6,   1, "mega"  },
    { "G", 1e9,   1, "giga"  },
    { "T", 1e12,  1, "tera"  },
    { "m", 1e-3,  1, "milli" },
    { "u", 1e-6,  1, "micro" },
    { "n", 1e-9,  1, "nano"  },
    { "p", 1e-12, 1, "pico"  },
    { "c", 1e-2,  0, "centi" },     /* read, but never chosen for an answer */
};
#define PREFIX_COUNT ((int)(sizeof(prefixTable) / sizeof(prefixTable[0])))

/* Combinations worth showing.  Any others work too; this is a menu, not
   a fence. */
static const char *const comboTable[][2] = {
    { "Area",                  "m^2  cm^2  mm^2  ft^2  in^2" },
    { "Volume from lengths",   "m^3  cm^3  ft^3  in^3" },
    { "Speed",                 "m/s  km/hr  mi/hr  ft/s" },
    { "Acceleration",          "m/s^2  ft/s^2" },
    { "Rotation speed",        "rad/s  deg/s  rev/s" },
    { "Rotation speed-up",     "rpm/s  rad/s^2" },
    { "Flow rate",             "m^3/s  L/min  gal/min  ft^3/s" },
    { "Density",               "kg/m^3  g/cm^3  lb/ft^3" },
    { "Torque",                "N*m  lbf*ft  lbf*in" },
    { "Force per length",      "N/m  kN/m  lbf/ft" },
    { "Viscosity",             "Pa*s  mPa*s" },
    { "Kinematic viscosity",   "m^2/s  mm^2/s" },
    { "Energy used",           "W*hr  kW*hr" },
    { "Specific heat",         "J/(kg*K)  BTU/(lb*degF)" },
    { "Thermal conductivity",  "W/(m*K)  BTU/(hr*ft*degF)" },
    { "Torque constant",       "N*m/A" },
    { "Rotational inertia",    "kg*m^2  g*cm^2" },
    { "Friction (rotating)",   "N*m*s/rad" },
};
#define COMBO_COUNT ((int)(sizeof(comboTable) / sizeof(comboTable[0])))

/* What people type when they mean something else.  Used only for hints. */
static const char *const nearMisses[][2] = {
    { "feet", "ft" },    { "foot", "ft" },     { "inch", "in" },    { "inches", "in" },
    { "meter", "m" },    { "meters", "m" },    { "metre", "m" },    { "metres", "m" },
    { "mile", "mi" },    { "miles", "mi" },    { "yard", "yd" },    { "yards", "yd" },
    { "gram", "g" },     { "grams", "g" },     { "lbs", "lb" },     { "lbm", "lb" },
    { "pound", "lb" },   { "pounds", "lb" },   { "sec", "s" },      { "secs", "s" },
    { "second", "s" },   { "seconds", "s" },   { "h", "hr" },       { "hour", "hr" },
    { "hours", "hr" },   { "minute", "min" },  { "minutes", "min" },{ "days", "day" },
    { "year", "yr" },    { "years", "yr" },    { "mph", "mi/hr" },  { "kph", "km/hr" },
    { "newton", "N" },   { "newtons", "N" },   { "volt", "V" },     { "volts", "V" },
    { "amp", "A" },      { "amps", "A" },      { "watt", "W" },     { "watts", "W" },
    { "joule", "J" },    { "joules", "J" },    { "ohms", "ohm" },   { "degree", "deg" },
    { "degrees", "deg" },{ "radian", "rad" },  { "radians", "rad" },{ "celsius", "degC" },
    { "fahrenheit", "degF" }, { "kelvin", "K" }, { "liter", "L" },  { "liters", "L" },
    { "gallon", "gal" }, { "gallons", "gal" }, { "moles", "mol" },
};
#define NEAR_MISS_COUNT ((int)(sizeof(nearMisses) / sizeof(nearMisses[0])))

/* Plain-English names for common combinations, for error messages. */
typedef struct { const char *name; double dim[UNIT_DIMS]; double angle; } KindDef;
static const KindDef kindTable[] = {
    { "a length",             { 1, 0, 0, 0, 0, 0 }, 0 },
    { "an area",              { 2, 0, 0, 0, 0, 0 }, 0 },
    { "a volume",             { 3, 0, 0, 0, 0, 0 }, 0 },
    { "a mass",               { 0, 1, 0, 0, 0, 0 }, 0 },
    { "a time",               { 0, 0, 1, 0, 0, 0 }, 0 },
    { "a current",            { 0, 0, 0, 1, 0, 0 }, 0 },
    { "a temperature",        { 0, 0, 0, 0, 1, 0 }, 0 },
    { "an amount",            { 0, 0, 0, 0, 0, 1 }, 0 },
    { "an angle",             { 0, 0, 0, 0, 0, 0 }, 1 },
    { "a ratio",              { 0, 0, 0, 0, 0, 0 }, 0 },
    { "a speed",              { 1, 0,-1, 0, 0, 0 }, 0 },
    { "an acceleration",      { 1, 0,-2, 0, 0, 0 }, 0 },
    { "a frequency or rotation speed", { 0, 0,-1, 0, 0, 0 }, 0 },
    { "a frequency or rotation speed", { 0, 0,-1, 0, 0, 0 }, 1 },
    { "a rotation speed-up",  { 0, 0,-2, 0, 0, 0 }, 1 },
    { "a force",              { 1, 1,-2, 0, 0, 0 }, 0 },
    { "a force per length",   { 0, 1,-2, 0, 0, 0 }, 0 },
    { "a pressure",           {-1, 1,-2, 0, 0, 0 }, 0 },
    { "an energy or torque",  { 2, 1,-2, 0, 0, 0 }, 0 },
    { "a power",              { 2, 1,-3, 0, 0, 0 }, 0 },
    { "a voltage",            { 2, 1,-3,-1, 0, 0 }, 0 },
    { "a resistance",         { 2, 1,-3,-2, 0, 0 }, 0 },
    { "a capacitance",        {-2,-1, 4, 2, 0, 0 }, 0 },
    { "an inductance",        { 2, 1,-2,-2, 0, 0 }, 0 },
    { "a charge",             { 0, 0, 1, 1, 0, 0 }, 0 },
    { "a density",            {-3, 1, 0, 0, 0, 0 }, 0 },
    { "a flow rate",          { 3, 0,-1, 0, 0, 0 }, 0 },
    { "a kinematic viscosity",{ 2, 0,-1, 0, 0, 0 }, 0 },
    { "a viscosity",          {-1, 1,-1, 0, 0, 0 }, 0 },
    { "an inertia",           { 2, 1, 0, 0, 0, 0 }, 0 },
};
#define KIND_COUNT ((int)(sizeof(kindTable) / sizeof(kindTable[0])))

int unit_error = 0;

/* ═══════════════════════════════════════════════════════════
   SMALL HELPERS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    unit_fail
 * Input:       format (const char*), ... — printf-style message
 * Output:      void — one line on stdout; unit_error is set
 * Description: Reports a refusal.  Only the first one per line of input is
 *              printed: once a calculation is wrong, the rest of the complaints
 *              are just the same mistake wearing different hats.
 **************************************************************/
void unit_fail(const char *format, ...)
{
    va_list args;

    if (unit_error) return;
    unit_error = 1;

    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    printf("\n");
}

/*************************************************************
 * Function:    near
 * Input:       a, b (double) — two exponents
 * Output:      int — 1 if they are the same for our purposes
 * Description: Exponents go fractional after a root (cbrt gives thirds), so
 *              they cannot be compared with ==.
 **************************************************************/
static int near(double a, double b)
{
    return fabs(a - b) < 1e-9;
}

/*************************************************************
 * Function:    raise_to
 * Input:       base (double), power (double)
 * Output:      double — base^power
 * Description: Whole-number powers are multiplied out, which keeps conversions
 *              like ft^2 exact to the last digit instead of nearly.
 **************************************************************/
static double raise_to(double base, double power)
{
    int    n = (int)lround(fabs(power));
    double result = 1.0;

    if (!near(fabs(power), n) || n > 16) return pow(base, power);
    while (n-- > 0) result *= base;
    return (power < 0) ? 1.0 / result : result;
}

/*************************************************************
 * Function:    term_scale
 * Input:       t (const UnitTerm*)
 * Output:      double — SI size of the symbol with its prefix, before its power
 **************************************************************/
static double term_scale(const UnitTerm *t)
{
    return prefixTable[t->prefix].scale * unitTable[t->symbol].scale;
}

/*************************************************************
 * Function:    unit_scale
 * Input:       u (const Unit*)
 * Output:      double — how many SI units one of u is
 **************************************************************/
static double unit_scale(const Unit *u)
{
    double scale = 1.0;
    int    i;

    for (i = 0; i < u->count; i++)
        scale *= raise_to(term_scale(&u->term[i]), u->term[i].power);
    return scale;
}

/*************************************************************
 * Function:    unit_measure
 * Input:       u      (const Unit*)
 *              dim    (double[UNIT_DIMS]) — receives the base dimensions
 *              angle  (double*) — receives the power of angle
 *              cycles (double*) — receives the power of Hz-style cycles
 * Output:      void
 * Description: Adds up what a unit is made of, ignoring how big it is.
 **************************************************************/
static void unit_measure(const Unit *u, double dim[UNIT_DIMS],
                         double *angle, double *cycles)
{
    int i, d;

    for (d = 0; d < UNIT_DIMS; d++) dim[d] = 0.0;
    *angle = *cycles = 0.0;

    for (i = 0; i < u->count; i++)
    {
        const UnitDef *def = &unitTable[u->term[i].symbol];

        for (d = 0; d < UNIT_DIMS; d++) dim[d] += def->dim[d] * u->term[i].power;
        *angle  += def->angle  * u->term[i].power;
        *cycles += def->cycles * u->term[i].power;
    }
}

/*************************************************************
 * Function:    same_dims
 * Input:       a, b (const double[UNIT_DIMS])
 * Output:      int — 1 if every base dimension matches
 **************************************************************/
static int same_dims(const double *a, const double *b)
{
    int d;

    for (d = 0; d < UNIT_DIMS; d++) if (!near(a[d], b[d])) return 0;
    return 1;
}

/*************************************************************
 * Function:    unit_add_term
 * Input:       u      (Unit*) — unit to extend
 *              symbol (int), prefix (int), power (double)
 * Output:      int — 1 on success, 0 if the unit is full
 * Description: Folds a symbol into the unit.  The same symbol twice adds the
 *              powers, and anything that ends up at power zero drops out.
 **************************************************************/
static int unit_add_term(Unit *u, int symbol, int prefix, double power)
{
    int i;

    for (i = 0; i < u->count; i++)
    {
        if (u->term[i].symbol != symbol || u->term[i].prefix != prefix) continue;

        u->term[i].power += power;
        if (near(u->term[i].power, 0.0))
        {
            /* Cancelled: close the gap, keeping the rest in order. */
            memmove(&u->term[i], &u->term[i + 1],
                    (size_t)(u->count - i - 1) * sizeof(UnitTerm));
            u->count--;
        }
        return 1;
    }

    if (near(power, 0.0)) return 1;
    if (u->count == UNIT_MAX_TERMS)
    {
        unit_fail("That unit has too many parts (the limit is %d).", UNIT_MAX_TERMS);
        return 0;
    }
    u->term[u->count].symbol = (short)symbol;
    u->term[u->count].prefix = (short)prefix;
    u->term[u->count].power  = power;
    u->count++;
    return 1;
}

/*************************************************************
 * Function:    find_symbol
 * Input:       name (const char*) — table symbol, no prefix
 * Output:      int — row in unitTable, or -1
 **************************************************************/
static int find_symbol(const char *name)
{
    int i;

    for (i = 0; i < UNIT_COUNT; i++)
        if (strcmp(unitTable[i].symbol, name) == 0) return i;
    return -1;
}

/*************************************************************
 * Function:    lookup_symbol
 * Input:       name   (const char*) — as typed, e.g. "kPa"
 *              symbol (int*), prefix (int*) — receive the table rows
 * Output:      int — 1 if recognised
 * Description: Tries the whole name first, then a prefix plus a metric unit.
 *              The order matters: "min" is a minute, not a milli-inch.
 **************************************************************/
static int lookup_symbol(const char *name, int *symbol, int *prefix)
{
    int p;

    *prefix = 0;
    if ((*symbol = find_symbol(name)) >= 0) return 1;

    for (p = 1; p < PREFIX_COUNT; p++)
    {
        if (name[0] != prefixTable[p].symbol[0] || name[1] == '\0') continue;
        *symbol = find_symbol(name + 1);
        if (*symbol >= 0 && (unitTable[*symbol].flags & U_PREFIX))
        {
            *prefix = p;
            return 1;
        }
    }
    return 0;
}

/*************************************************************
 * Function:    same_ignoring_case
 * Input:       a, b (const char*)
 * Output:      int — 1 if equal apart from upper and lower case
 **************************************************************/
static int same_ignoring_case(const char *a, const char *b)
{
    while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { a++; b++; }
    return *a == '\0' && *b == '\0';
}

/*************************************************************
 * Function:    fail_unknown_symbol
 * Input:       name (const char*) — what the user typed
 * Output:      void — reports it, with a suggestion when there is a good one
 **************************************************************/
static void fail_unknown_symbol(const char *name)
{
    char candidate[32];
    int  i, p;

    /* Spelled out, or a common habit from elsewhere? */
    for (i = 0; i < NEAR_MISS_COUNT; i++)
        if (same_ignoring_case(name, nearMisses[i][0]))
        {
            unit_fail("I don't know the unit [%s]. Did you mean [%s]?", name, nearMisses[i][1]);
            return;
        }

    /* Right letters, wrong case? */
    for (i = 0; i < UNIT_COUNT; i++)
        for (p = 0; p < PREFIX_COUNT; p++)
        {
            if (p > 0 && !(unitTable[i].flags & U_PREFIX)) continue;
            snprintf(candidate, sizeof(candidate), "%s%s",
                     prefixTable[p].symbol, unitTable[i].symbol);
            if (same_ignoring_case(name, candidate))
            {
                unit_fail("I don't know the unit [%s]. Did you mean [%s]? "
                          "Upper and lower case matter.", name, candidate);
                return;
            }
        }

    unit_fail("I don't know the unit [%s]. Type units to see the ones I do.", name);
}

/* ═══════════════════════════════════════════════════════════
   READING AND WRITING UNITS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    tidy_symbols
 * Input:       text (const char*) — unit text, perhaps with m², Ω, µ or °
 *              out  (char*), outLen (int)
 * Output:      void — the same unit in plain keyboard characters
 * Description: Lets a unit copied out of a document, or out of Mathrix's own
 *              labels, read the same as one that was typed.
 **************************************************************/
static void tidy_symbols(const char *text, char *out, int outLen)
{
    static const char *const swaps[][2] = {
        { "\xc2\xb7", "*" },    { "\xc3\x97", "*" },        /* middle dot, times sign */
        { "\xc2\xb2", "^2" },   { "\xc2\xb3", "^3" },       /* superscript 2 and 3    */
        { "\xe2\x81\xb4", "^4" },                           /* superscript 4          */
        { "\xce\xa9", "ohm" },  { "\xe2\x84\xa6", "ohm" },  /* omega, ohm sign        */
        { "\xc2\xb5", "u" },    { "\xce\xbc", "u" },        /* micro sign, Greek mu   */
        { "\xc2\xb0", "deg" },                              /* degree sign            */
    };
    int used = 0;
    size_t s;

    while (*text && used < outLen - 4)
    {
        for (s = 0; s < sizeof(swaps) / sizeof(swaps[0]); s++)
        {
            size_t len = strlen(swaps[s][0]);

            if (strncmp(text, swaps[s][0], len) != 0) continue;
            strcpy(out + used, swaps[s][1]);
            used += (int)strlen(swaps[s][1]);
            text += len;
            break;
        }
        if (s == sizeof(swaps) / sizeof(swaps[0])) out[used++] = *text++;
    }
    out[used] = '\0';
}

static int read_product(const char **cursor, Unit *out);

/*************************************************************
 * Function:    read_power
 * Input:       cursor (const char**) — moved past any "^n"
 *              power  (double*)      — receives n, or 1 if there is none
 * Output:      int — 1 on success, 0 if "^" is not followed by a number
 * Description: Reads ^2, ^-1, ^0.5 and ^(1/3).
 **************************************************************/
static int read_power(const char **cursor, double *power)
{
    char *end;
    int   wrapped = 0;

    *power = 1.0;
    while (isspace((unsigned char)**cursor)) (*cursor)++;
    if (**cursor != '^') return 1;
    (*cursor)++;

    while (isspace((unsigned char)**cursor)) (*cursor)++;
    if (**cursor == '(') { wrapped = 1; (*cursor)++; }

    *power = strtod(*cursor, &end);
    if (end == *cursor) return 0;
    *cursor = end;

    if (wrapped)
    {
        /* A fraction is only read inside parentheses, since m^1/s means
           "metres per second" and not "the s-th root of something". */
        if (**cursor == '/')
        {
            double bottom = strtod(*cursor + 1, &end);

            if (end == *cursor + 1 || bottom == 0.0) return 0;
            *power /= bottom;
            *cursor = end;
        }
        if (**cursor != ')') return 0;
        (*cursor)++;
    }
    return 1;
}

/*************************************************************
 * Function:    read_piece
 * Input:       cursor (const char**) — moved past the piece
 *              out    (Unit*)        — receives it
 * Output:      int — 1 on success; 0 on failure (unit_error may be set)
 * Description: Reads one symbol, a "1" as in 1/s, or something in parentheses,
 *              with its power.
 **************************************************************/
static int read_piece(const char **cursor, Unit *out)
{
    char   name[32];
    int    len = 0, symbol, prefix, i;
    double power;

    out->count = 0;
    while (isspace((unsigned char)**cursor)) (*cursor)++;

    if (**cursor == '(')
    {
        Unit inner;

        (*cursor)++;
        if (!read_product(cursor, &inner)) return 0;
        while (isspace((unsigned char)**cursor)) (*cursor)++;
        if (**cursor != ')') return 0;
        (*cursor)++;
        if (!read_power(cursor, &power)) return 0;
        for (i = 0; i < inner.count; i++)
            if (!unit_add_term(out, inner.term[i].symbol, inner.term[i].prefix,
                               inner.term[i].power * power)) return 0;
        return 1;
    }

    /* The "1" in 1/s carries no unit of its own. */
    if (**cursor == '1' && !isdigit((unsigned char)(*cursor)[1])) { (*cursor)++; return 1; }

    while (isalpha((unsigned char)**cursor) && len < 31) name[len++] = *(*cursor)++;
    name[len] = '\0';
    if (len == 0) return 0;

    if (!lookup_symbol(name, &symbol, &prefix)) { fail_unknown_symbol(name); return 0; }
    if (!read_power(cursor, &power)) return 0;
    return unit_add_term(out, symbol, prefix, power);
}

/*************************************************************
 * Function:    read_product
 * Input:       cursor (const char**) — moved past what was read
 *              out    (Unit*)        — receives the unit
 * Output:      int — 1 on success, 0 on failure
 * Description: Reads pieces joined by * and /, left to right, the same way
 *              the calculator itself reads them.
 **************************************************************/
static int read_product(const char **cursor, Unit *out)
{
    Unit   piece;
    double sign = 1.0;
    int    i;

    out->count = 0;
    while (1)
    {
        if (!read_piece(cursor, &piece)) return 0;
        for (i = 0; i < piece.count; i++)
            if (!unit_add_term(out, piece.term[i].symbol, piece.term[i].prefix,
                               sign * piece.term[i].power)) return 0;

        while (isspace((unsigned char)**cursor)) (*cursor)++;
        if      (**cursor == '*') sign =  1.0;
        else if (**cursor == '/') sign = -1.0;
        else return 1;
        (*cursor)++;
    }
}

/*************************************************************
 * Function:    unit_parse
 * Input:       text (const char*) — a unit without its brackets, e.g. "m/s^2"
 *              out  (Unit*)       — receives it
 * Output:      int — 1 on success, 0 if it was refused (already reported)
 **************************************************************/
int unit_parse(const char *text, Unit *out)
{
    char        tidy[UNIT_TEXT_LEN];
    const char *cursor = tidy;
    int         ok;

    out->count = 0;
    tidy_symbols(text, tidy, sizeof(tidy));

    ok = read_product(&cursor, out);
    while (isspace((unsigned char)*cursor)) cursor++;
    if (ok && *cursor == '\0') return 1;

    unit_fail("I can't read the unit [%s]. Write it like [m], [m/s^2] or [N*m].", text);
    out->count = 0;
    return 0;
}

/*************************************************************
 * Function:    unit_read_bracket
 * Input:       text (const char*) — points at the '['
 *              out  (Unit*)       — receives the unit
 * Output:      const char* — just past the ']'.  Check unit_error.
 **************************************************************/
const char *unit_read_bracket(const char *text, Unit *out)
{
    char        inside[UNIT_TEXT_LEN];
    const char *end = strchr(text, ']');
    size_t      len;

    out->count = 0;
    if (!end)
    {
        unit_fail("A unit is missing its closing bracket. Write it like 10[ft].");
        return text + strlen(text);
    }

    len = (size_t)(end - text - 1);
    if (len >= sizeof(inside)) len = sizeof(inside) - 1;
    memcpy(inside, text + 1, len);
    inside[len] = '\0';
    unit_parse(inside, out);
    return end + 1;
}

/*************************************************************
 * Function:    append_term
 * Input:       out (char*), outLen (int), t (const UnitTerm*), power (double)
 * Output:      void — symbol, with its power when that is not 1
 **************************************************************/
static void append_term(char *out, int outLen, const UnitTerm *t, double power)
{
    size_t used = strlen(out);

    if (near(power, 1.0))
        snprintf(out + used, (size_t)outLen - used, "%s%s",
                 prefixTable[t->prefix].symbol, unitTable[t->symbol].symbol);
    else
        snprintf(out + used, (size_t)outLen - used, "%s%s^%g",
                 prefixTable[t->prefix].symbol, unitTable[t->symbol].symbol, power);
}

/*************************************************************
 * Function:    unit_to_text
 * Input:       u (const Unit*), out (char*), outLen (int)
 * Output:      char* — out, holding e.g. "kg*m/s^2", with no brackets
 * Description: Everything it writes can be typed straight back in.
 **************************************************************/
char *unit_to_text(const Unit *u, char *out, int outLen)
{
    int i, below = 0, done = 0;

    out[0] = '\0';
    for (i = 0; i < u->count; i++)
    {
        if (u->term[i].power < 0) { below++; continue; }
        if (done++) strncat(out, "*", (size_t)outLen - strlen(out) - 1);
        append_term(out, outLen, &u->term[i], u->term[i].power);
    }
    if (below == 0) return out;

    /* Everything under the line.  Two or more need parentheses, or J/kg*K
       would read as (J/kg)*K — a classic way to ruin a heat calculation. */
    if (done == 0) strncat(out, "1", (size_t)outLen - strlen(out) - 1);
    strncat(out, (below > 1) ? "/(" : "/", (size_t)outLen - strlen(out) - 1);
    for (i = 0, done = 0; i < u->count; i++)
    {
        if (u->term[i].power > 0) continue;
        if (done++) strncat(out, "*", (size_t)outLen - strlen(out) - 1);
        append_term(out, outLen, &u->term[i], -u->term[i].power);
    }
    if (below > 1) strncat(out, ")", (size_t)outLen - strlen(out) - 1);
    return out;
}

/*************************************************************
 * Function:    quantity_to_text
 * Input:       q (const Quantity*), out (char*), outLen (int)
 * Output:      char* — out, holding e.g. "16.56167979[ft]" or plain "42"
 * Description: Shows as many digits as the "digits" setting asks for.
 **************************************************************/
char *quantity_to_text(const Quantity *q, char *out, int outLen)
{
    char unitText[UNIT_TEXT_LEN];

    if (unit_is_plain(&q->unit)) snprintf(out, (size_t)outLen, "%.*g", shown_digits(), q->value);
    else snprintf(out, (size_t)outLen, "%.*g[%s]", shown_digits(), q->value,
                  unit_to_text(&q->unit, unitText, sizeof(unitText)));
    return out;
}

/*************************************************************
 * Function:    unit_kind
 * Input:       u (const Unit*), out (char*), outLen (int)
 * Output:      const char* — "a length", "a time"; or the unit itself when
 *              there is no everyday word for it
 **************************************************************/
const char *unit_kind(const Unit *u, char *out, int outLen)
{
    double dim[UNIT_DIMS], angle, cycles;
    char   unitText[UNIT_TEXT_LEN];
    int    i, pass;

    if (unit_is_plain(u)) return "a plain number";
    unit_measure(u, dim, &angle, &cycles);

    /* First insist on the angle matching, then settle for the dimensions. */
    for (pass = 0; pass < 2; pass++)
        for (i = 0; i < KIND_COUNT; i++)
            if (same_dims(dim, kindTable[i].dim) && (pass || near(angle, kindTable[i].angle)))
                return kindTable[i].name;

    snprintf(out, (size_t)outLen, "in [%s]", unit_to_text(u, unitText, sizeof(unitText)));
    return out;
}

/* ═══════════════════════════════════════════════════════════
   MAKING AND CONVERTING
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    quantity_plain
 * Input:       value (double)
 * Output:      Quantity — the number with no unit
 **************************************************************/
Quantity quantity_plain(double value)
{
    Quantity q;

    q.value      = value;
    q.unit.count = 0;
    return q;
}

/*************************************************************
 * Function:    quantity_of
 * Input:       value (double), unit (const Unit*)
 * Output:      Quantity
 **************************************************************/
Quantity quantity_of(double value, const Unit *unit)
{
    Quantity q;

    q.value = value;
    q.unit  = *unit;
    return q;
}

/*************************************************************
 * Function:    unit_is_plain
 * Input:       u (const Unit*)
 * Output:      int — 1 if there is no unit at all
 **************************************************************/
int unit_is_plain(const Unit *u)
{
    return u->count == 0;
}

/*************************************************************
 * Function:    unit_is_reading
 * Input:       u (const Unit*)
 * Output:      int — 1 for a lone degC or degF
 * Description: 20 degC is a reading on a scale whose zero was picked by somebody
 *              with a bucket of ice.  Twice that is not 40 degC, so these get
 *              special care.
 **************************************************************/
int unit_is_reading(const Unit *u)
{
    return u->count == 1 && near(u->term[0].power, 1.0) &&
           unitTable[u->term[0].symbol].offset != 0.0;
}

/*************************************************************
 * Function:    unit_of_change
 * Input:       u (const Unit*)
 * Output:      Unit — the unit for a difference between two values in u
 * Description: The gap between two Celsius readings is in K, and between two
 *              Fahrenheit readings in degR.  Every other unit is its own.
 **************************************************************/
Unit unit_of_change(const Unit *u)
{
    Unit change = *u;

    if (unit_is_reading(u))
        change.term[0].symbol = (short)find_symbol(
            (unitTable[u->term[0].symbol].flags & U_US) ? "degR" : "K");
    return change;
}

/*************************************************************
 * Function:    unit_term_facts
 * Input:       term  (const UnitTerm*)
 *              facts (UnitFacts*) — receives what the tables say about it
 * Output:      void
 * Description: For the long parser, which needs the sizes but should not have
 *              to know how the tables are laid out.
 **************************************************************/
void unit_term_facts(const UnitTerm *term, UnitFacts *facts)
{
    const UnitDef *def = &unitTable[term->symbol];

    facts->symbol      = def->symbol;
    facts->scale       = def->scale;
    facts->prefixScale = prefixTable[term->prefix].scale;
    facts->offset      = def->offset;
    facts->angle       = def->angle;
    facts->cycles      = def->cycles;
}

/*************************************************************
 * Function:    turn_factor
 * Input:       fromAngle, fromCycles, toAngle, toCycles (double)
 * Output:      double — extra factor between Hz and radian-style units
 * Description: One turn is one cycle is 2 pi radians.  When a conversion swaps
 *              cycles for angle (Hz to rpm) or back, this supplies the 2 pi.
 *              In every other case it is 1.
 **************************************************************/
static double turn_factor(double fromAngle, double fromCycles,
                          double toAngle, double toCycles)
{
    double swapped = fromCycles - toCycles;

    if (near(swapped, 0.0) || !near(toAngle - fromAngle, swapped)) return 1.0;
    return raise_to(TWO_PI, swapped);
}

/*************************************************************
 * Function:    unit_same_kind
 * Input:       a, b (const Unit*)
 * Output:      int — 1 if one can be converted into the other
 * Description: Angle on its own has no dimensions, so an angle and a plain
 *              ratio would look alike; those are kept apart.
 **************************************************************/
int unit_same_kind(const Unit *a, const Unit *b)
{
    double dimA[UNIT_DIMS], dimB[UNIT_DIMS], angA, angB, cycA, cycB;

    int    d;

    unit_measure(a, dimA, &angA, &cycA);
    unit_measure(b, dimB, &angB, &cycB);
    if (!same_dims(dimA, dimB)) return 0;

    for (d = 0; d < UNIT_DIMS && near(dimA[d], 0.0); d++) ;
    return d < UNIT_DIMS || (near(angA, angB) && near(cycA, cycB));
}

/*************************************************************
 * Function:    quantity_convert
 * Input:       q        (const Quantity*) — value to convert
 *              target   (const Unit*)     — unit wanted
 *              isChange (int)             — 1 if this is a change in temperature
 *                                           rather than a reading
 *              out      (double*)         — receives the number
 * Output:      int — 1 on success, 0 if the units are of different kinds
 *              (nothing is reported; the caller knows how to phrase it)
 **************************************************************/
int quantity_convert(const Quantity *q, const Unit *target, int isChange, double *out)
{
    double dim[UNIT_DIMS], angA, angB, cycA, cycB;
    double fromScale, toScale;

    if (!unit_same_kind(&q->unit, target)) return 0;
    fromScale = unit_scale(&q->unit);
    toScale   = unit_scale(target);

    /* A thermometer reading: shift to absolute zero, rescale, shift back. */
    if (!isChange && (unit_is_reading(&q->unit) || unit_is_reading(target)))
    {
        double fromZero = unit_is_reading(&q->unit) ? unitTable[q->unit.term[0].symbol].offset : 0.0;
        double toZero   = unit_is_reading(target)   ? unitTable[target->term[0].symbol].offset  : 0.0;

        *out = (q->value + fromZero) * (fromScale / toScale) - toZero;
        return 1;
    }

    unit_measure(&q->unit, dim, &angA, &cycA);
    unit_measure(target,   dim, &angB, &cycB);
    *out = q->value * (fromScale / toScale) * turn_factor(angA, cycA, angB, cycB);
    return 1;
}

/*************************************************************
 * Function:    quantity_to
 * Input:       q (Quantity), target (const Unit*)
 * Output:      Quantity — q in the target unit; refused if it cannot be
 * Description: This is the "to" at the end of a line.
 **************************************************************/
Quantity quantity_to(Quantity q, const Unit *target)
{
    char     from[UNIT_TEXT_LEN], to[UNIT_TEXT_LEN], kindA[UNIT_TEXT_LEN], kindB[UNIT_TEXT_LEN];
    Quantity result = q;

    if (unit_error) return q;
    unit_to_text(target, to, sizeof(to));

    if (unit_is_plain(&q.unit))
    {
        unit_fail("%g has no unit, so I can't turn it into [%s]. Did you mean %g[%s]?",
                  q.value, to, q.value, to);
        return q;
    }
    if (!quantity_convert(&q, target, 0, &result.value))
    {
        unit_to_text(&q.unit, from, sizeof(from));
        unit_fail("Can't turn [%s] into [%s]: one is %s, the other is %s.%s", from, to,
                  unit_kind(&q.unit, kindA, sizeof(kindA)),
                  unit_kind(target, kindB, sizeof(kindB)),
                  /* C is a coulomb and F is a farad.  Everybody does this once. */
                  (strcmp(from, "C") == 0 || strcmp(from, "F") == 0 ||
                   strcmp(to,   "C") == 0 || strcmp(to,   "F") == 0)
                      ? " For temperature use [degC] and [degF]." : "");
        return q;
    }
    result.unit = *target;
    return result;
}

/*************************************************************
 * Function:    check_pair
 * Input:       a, b (const Quantity*) — a was typed first
 *              verb (const char*)     — "add", "subtract" or "compare"
 * Output:      int — 1 if they can be combined, 0 if refused and reported
 **************************************************************/
static int check_pair(const Quantity *a, const Quantity *b, const char *verb)
{
    char aText[UNIT_TEXT_LEN], bText[UNIT_TEXT_LEN], unitText[UNIT_TEXT_LEN];
    char kindA[UNIT_TEXT_LEN], kindB[UNIT_TEXT_LEN];
    const Quantity *bare, *full;

    if (unit_error) return 0;

    /* One has a unit and the other does not: say which, and offer the fix. */
    if (unit_is_plain(&a->unit) != unit_is_plain(&b->unit))
    {
        bare = unit_is_plain(&a->unit) ? a : b;
        full = unit_is_plain(&a->unit) ? b : a;
        unit_fail("Can't %s %s and %s: the %g has no unit. Did you mean %g[%s]?", verb,
                  quantity_to_text(a, aText, sizeof(aText)),
                  quantity_to_text(b, bText, sizeof(bText)),
                  bare->value, bare->value,
                  unit_to_text(&full->unit, unitText, sizeof(unitText)));
        return 0;
    }
    if (!unit_same_kind(&a->unit, &b->unit))
    {
        unit_fail("Can't %s %s and %s: one is %s, the other is %s.", verb,
                  quantity_to_text(a, aText, sizeof(aText)),
                  quantity_to_text(b, bText, sizeof(bText)),
                  unit_kind(&a->unit, kindA, sizeof(kindA)),
                  unit_kind(&b->unit, kindB, sizeof(kindB)));
        return 0;
    }
    return 1;
}

/*************************************************************
 * Function:    quantity_match
 * Input:       q    (Quantity)        — value to convert
 *              like (const Quantity*) — value whose unit to use
 *              verb (const char*)     — for the message if it is refused
 * Output:      Quantity — q in like's unit
 * Description: For comparing, min, max and so on.
 **************************************************************/
Quantity quantity_match(Quantity q, const Quantity *like, const char *verb)
{
    Quantity result = q;

    if (unit_is_plain(&q.unit) && unit_is_plain(&like->unit)) return q;
    if (!check_pair(like, &q, verb)) return q;
    quantity_convert(&q, &like->unit, 0, &result.value);
    result.unit = like->unit;
    return result;
}

/* ═══════════════════════════════════════════════════════════
   ARITHMETIC
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    quantity_add
 * Input:       a, b (Quantity) — a was typed first
 * Output:      Quantity — a + b in a's unit
 * Description: A temperature reading plus a change is a reading.  Two readings
 *              added together are nothing at all, so that is refused.
 **************************************************************/
Quantity quantity_add(Quantity a, Quantity b)
{
    double other = 0.0;
    char   aText[UNIT_TEXT_LEN], bText[UNIT_TEXT_LEN], stepText[UNIT_TEXT_LEN];

    /* The everyday case, and the one that must stay exactly as it was. */
    if (unit_is_plain(&a.unit) && unit_is_plain(&b.unit)) { a.value += b.value; return a; }
    if (!check_pair(&a, &b, "add")) return a;

    if (unit_is_reading(&a.unit) && unit_is_reading(&b.unit))
    {
        Unit step = unit_of_change(&b.unit);

        unit_to_text(&step, stepText, sizeof(stepText));
        unit_fail("Can't add %s and %s: both are temperature readings. "
                  "For a rise of %g degrees, use %g[%s].",
                  quantity_to_text(&a, aText, sizeof(aText)),
                  quantity_to_text(&b, bText, sizeof(bText)), b.value, b.value, stepText);
        return a;
    }

    /* When a is the reading, b is a change.  Otherwise convert normally. */
    quantity_convert(&b, &a.unit, unit_is_reading(&a.unit), &other);
    a.value += other;
    return a;
}

/*************************************************************
 * Function:    quantity_sub
 * Input:       a, b (Quantity) — a was typed first
 * Output:      Quantity — a - b
 * Description: Two readings subtracted give a change, which is reported in K
 *              or degR so that it cannot be mistaken for another reading.
 **************************************************************/
Quantity quantity_sub(Quantity a, Quantity b)
{
    double other = 0.0;
    int    bothReadings;

    if (unit_is_plain(&a.unit) && unit_is_plain(&b.unit)) { a.value -= b.value; return a; }
    if (!check_pair(&a, &b, "subtract")) return a;

    bothReadings = unit_is_reading(&a.unit) && unit_is_reading(&b.unit);
    quantity_convert(&b, &a.unit, unit_is_reading(&a.unit) && !bothReadings, &other);
    a.value -= other;
    if (bothReadings) a.unit = unit_of_change(&a.unit);
    return a;
}

/*************************************************************
 * Function:    any_flag
 * Input:       u (const Unit*), flag (int)
 * Output:      int — 1 if any symbol in the unit has that flag
 **************************************************************/
static int any_flag(const Unit *u, int flag)
{
    int i;

    for (i = 0; i < u->count; i++)
        if (unitTable[u->term[i].symbol].flags & flag) return 1;
    return 0;
}

/*************************************************************
 * Function:    all_base
 * Input:       u (const Unit*)
 * Output:      int — 1 if it is made only of m, g, s, A, K and mol
 **************************************************************/
static int all_base(const Unit *u)
{
    int i;

    for (i = 0; i < u->count; i++)
        if (!(unitTable[u->term[i].symbol].flags & U_BASE)) return 0;
    return 1;
}

/*************************************************************
 * Function:    give_name
 * Input:       q (Quantity) — the result of a multiply or divide
 * Output:      Quantity — the same amount under its proper name, if it has one
 * Description: kg*m/s^2 becomes N, V*A becomes W, lbf/in^2 becomes psi.
 *              A name is used only when it changes nothing but the label (or a
 *              metric prefix), and only when there is a single obvious choice.
 *              N*m stays N*m: it could be a torque or an energy, and guessing
 *              wrong is worse than not guessing.
 **************************************************************/
static Quantity give_name(Quantity q)
{
    static const char *const names[] = {
        "N", "Pa", "W", "V", "ohm", "F", "H", "C", "J",     /* derived units */
        "A", "m", "g", "s", "K", "mol",                     /* building blocks */
        "lbf", "psi"                                        /* US, exact only */
    };
    double dim[UNIT_DIMS], angle, cycles, scale, ratio;
    int    i, p, symbol;

    if (unit_error || q.unit.count == 0) return q;
    unit_measure(&q.unit, dim, &angle, &cycles);
    scale = unit_scale(&q.unit);

    /* Everything cancelled (m/mm, Hz*s, rpm/Hz): back to a plain number. */
    for (i = 0; i < UNIT_DIMS && near(dim[i], 0.0); i++) ;
    if (i == UNIT_DIMS && (near(angle, 0.0) || near(angle + cycles, 0.0)))
    {
        if (!near(angle, 0.0)) scale *= raise_to(TWO_PI, cycles);
        return quantity_plain(q.value * scale);
    }

    /* A single symbol already has a name.  1/Hz is the exception: seconds. */
    if (q.unit.count == 1 && !near(q.unit.term[0].power, -1.0)) return q;

    /* Torque times rotation speed is power.  This one does change the number,
       because "N*m*rpm" is not a thing anybody wants to read. */
    if (near(angle, 1.0) && near(cycles, 0.0))
    {
        symbol = find_symbol(any_flag(&q.unit, U_US) ? "hp" : "W");
        if (same_dims(dim, unitTable[symbol].dim))
        {
            q.value     *= scale / unitTable[symbol].scale;
            q.unit.count = 0;
            unit_add_term(&q.unit, symbol, 0, 1.0);
        }
        return q;
    }
    if (!near(angle, 0.0)) return q;

    /* Torque times Hz hides a 2 pi, so leave that one for the user. */
    if (!near(cycles, 0.0) && any_flag(&q.unit, U_FORCE)) return q;

    for (i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++)
    {
        const UnitDef *def;

        symbol = find_symbol(names[i]);
        def    = &unitTable[symbol];
        if (!same_dims(dim, def->dim)) continue;

        /* The ambiguous ones: torque or energy, pressure or energy density. */
        if (strcmp(names[i], "J")  == 0 && (any_flag(&q.unit, U_FORCE) || all_base(&q.unit))) continue;
        if (strcmp(names[i], "Pa") == 0 && any_flag(&q.unit, U_ENERGY)) continue;

        /* Is it exactly this unit, or this unit with a metric prefix? */
        ratio = scale / def->scale;
        for (p = 0; p < PREFIX_COUNT; p++)
        {
            if (p > 0 && !(def->flags & U_PREFIX)) break;
            if (!prefixTable[p].naming) continue;
            if (fabs(ratio / prefixTable[p].scale - 1.0) > 1e-12) continue;
            q.unit.count = 0;
            unit_add_term(&q.unit, symbol, p, 1.0);
            return q;
        }
    }
    return q;
}

/*************************************************************
 * Function:    fail_if_reading
 * Input:       q (const Quantity*), verb (const char*)
 * Output:      int — 1 if q is a degC or degF reading, which is then reported
 **************************************************************/
static int fail_if_reading(const Quantity *q, const char *verb)
{
    char text[UNIT_TEXT_LEN];
    int  us;

    if (!unit_is_reading(&q->unit)) return 0;
    us = unitTable[q->unit.term[0].symbol].flags & U_US;
    unit_fail("Can't %s %s: %s doesn't start at absolute zero. Convert it to [%s] first.",
              verb, quantity_to_text(q, text, sizeof(text)),
              us ? "Fahrenheit" : "Celsius", us ? "degR" : "K");
    return 1;
}

/*************************************************************
 * Function:    combine
 * Input:       a, b (Quantity) — operands
 *              sign (double)   — +1 to multiply, -1 to divide
 * Output:      Quantity — the product or quotient, named if possible
 * Description: Two units of the same kind are merged into the first one typed,
 *              so 10[ft] * 2[m] comes out in ft^2 and not in ft*m, a unit that
 *              deserves no encouragement.
 **************************************************************/
static Quantity combine(Quantity a, Quantity b, double sign)
{
    const char *verb = (sign > 0) ? "multiply" : "divide";
    int         i, k;

    /* Readings are checked first, so the message quotes what was typed. */
    if (!unit_error && (fail_if_reading(&a, verb) || fail_if_reading(&b, verb))) return a;

    a.value = (sign > 0) ? a.value * b.value : a.value / b.value;
    if (unit_error || (unit_is_plain(&a.unit) && unit_is_plain(&b.unit))) return a;

    /* A plain multiplier changes the number and nothing else. */
    if (unit_is_plain(&b.unit)) return a;

    for (i = 0; i < b.unit.count; i++)
    {
        const UnitTerm *t   = &b.unit.term[i];
        const UnitDef  *def = &unitTable[t->symbol];
        double          power = sign * t->power;

        /* Look for a partner of the same kind already in the answer. */
        for (k = 0; k < a.unit.count; k++)
        {
            const UnitDef *other = &unitTable[a.unit.term[k].symbol];

            if (same_dims(def->dim, other->dim) && def->angle == other->angle &&
                def->cycles == other->cycles) break;
        }
        if (k < a.unit.count)
        {
            a.value *= raise_to(term_scale(t) / term_scale(&a.unit.term[k]), power);
            unit_add_term(&a.unit, a.unit.term[k].symbol, a.unit.term[k].prefix, power);
        }
        else if (!unit_add_term(&a.unit, t->symbol, t->prefix, power)) return a;
    }
    return give_name(a);
}

/*************************************************************
 * Function:    quantity_mul
 * Input:       a, b (Quantity)
 * Output:      Quantity — a * b
 **************************************************************/
Quantity quantity_mul(Quantity a, Quantity b)
{
    /* 2 * 5[ft] should keep the ft exactly as typed, so let it lead. */
    if (unit_is_plain(&a.unit) && !unit_is_plain(&b.unit) && !unit_is_reading(&b.unit))
    {
        b.value = a.value * b.value;
        return b;
    }
    return combine(a, b, 1.0);
}

/*************************************************************
 * Function:    quantity_div
 * Input:       a, b (Quantity)
 * Output:      Quantity — a / b
 **************************************************************/
Quantity quantity_div(Quantity a, Quantity b)
{
    return combine(a, b, -1.0);
}

/*************************************************************
 * Function:    quantity_pow
 * Input:       base (Quantity), power (double)
 * Output:      Quantity — base raised to power
 * Description: sqrt(16[m^2]) is 4[m].  A root can leave half-powers of named
 *              units behind (the square root of J/kg); when the building blocks
 *              come out whole, those are used instead, giving m/s.
 **************************************************************/
Quantity quantity_pow(Quantity base, double power)
{
    static const char *const blocks[UNIT_DIMS] = { "m", "g", "s", "A", "K", "mol" };
    double dim[UNIT_DIMS], angle, cycles;
    int    i, ragged = 0, whole = 1;
    Unit   plainUnit;

    if (unit_is_plain(&base.unit)) { base.value = pow(base.value, power); return base; }
    if (unit_error) return base;
    if (fail_if_reading(&base, "take a power or root of")) return base;

    base.value = pow(base.value, power);
    if (near(power, 0.0)) return quantity_plain(base.value);

    for (i = 0; i < base.unit.count; i++)
    {
        base.unit.term[i].power *= power;
        if (!near(base.unit.term[i].power, round(base.unit.term[i].power))) ragged = 1;
    }
    if (!ragged) return base;

    /* Half-powers: see whether plain metric tells a tidier story. */
    unit_measure(&base.unit, dim, &angle, &cycles);
    for (i = 0; i < UNIT_DIMS; i++) if (!near(dim[i], round(dim[i]))) whole = 0;
    if (!whole || !near(angle, 0.0) || !near(cycles, 0.0)) return base;

    base.value *= unit_scale(&base.unit);
    plainUnit.count = 0;
    for (i = 0; i < UNIT_DIMS; i++)
        unit_add_term(&plainUnit, find_symbol(blocks[i]), (i == 1) ? 1 : 0, round(dim[i]));
    base.unit = plainUnit;
    return give_name(base);
}

/*************************************************************
 * Function:    quantity_need_plain
 * Input:       q (Quantity), who (const char*) — function name for the message
 * Output:      double — the number; refused if it has a unit
 * Description: The logarithm of 5 metres is not a thing.
 **************************************************************/
double quantity_need_plain(Quantity q, const char *who)
{
    char text[UNIT_TEXT_LEN];

    if (!unit_is_plain(&q.unit) && !unit_error)
        unit_fail("%s needs a plain number, but %s has a unit.", who,
                  quantity_to_text(&q, text, sizeof(text)));
    return q.value;
}

/*************************************************************
 * Function:    quantity_need_angle
 * Input:       q (Quantity), who (const char*) — function name for the message
 * Output:      double — the angle in radians
 * Description: A plain number is taken as radians, as it always has been.
 *              With a unit, sin(30[deg]) finally does what it looks like.
 **************************************************************/
double quantity_need_angle(Quantity q, const char *who)
{
    char   text[UNIT_TEXT_LEN], kind[UNIT_TEXT_LEN];
    double dim[UNIT_DIMS], angle, cycles;
    int    d;

    if (unit_is_plain(&q.unit)) return q.value;

    unit_measure(&q.unit, dim, &angle, &cycles);
    for (d = 0; d < UNIT_DIMS && near(dim[d], 0.0); d++) ;
    if (d == UNIT_DIMS && near(angle, 1.0) && near(cycles, 0.0))
        return q.value * unit_scale(&q.unit);

    unit_fail("%s needs an angle, like 30[deg], but %s is %s.", who,
              quantity_to_text(&q, text, sizeof(text)),
              unit_kind(&q.unit, kind, sizeof(kind)));
    return q.value;
}

/*************************************************************
 * Function:    contains_word
 * Input:       text (const char*), word (const char*)
 * Output:      int — 1 if word appears anywhere in text, ignoring case
 **************************************************************/
static int contains_word(const char *text, const char *word)
{
    size_t len = strlen(word), i;

    for (; *text; text++)
    {
        for (i = 0; i < len && text[i] &&
                    tolower((unsigned char)text[i]) == tolower((unsigned char)word[i]); i++) ;
        if (i == len) return 1;
    }
    return len == 0;
}

/*************************************************************
 * Function:    describe_term
 * Input:       t (const UnitTerm*), power (double) — its power, made positive
 *              out (char*), outLen (int) — text to add to
 * Output:      void
 * Description: Adds one symbol in words: "kilometer", "square meter",
 *              "second squared".  Lengths go before, everything else after,
 *              because nobody has ever said "square second" and meant it.
 **************************************************************/
static void describe_term(const UnitTerm *t, double power, char *out, int outLen)
{
    const UnitDef *def      = &unitTable[t->symbol];
    int            isLength = near(def->dim[0], 1.0) && strcmp(def->group, "Length") == 0;
    const char    *before   = "", *after = "";
    size_t         used     = strlen(out);

    if (near(power, 2.0)) { if (isLength) before = "square "; else after = " squared"; }
    if (near(power, 3.0)) { if (isLength) before = "cubic ";  else after = " cubed";   }

    /* Stop at the comma: "kilohertz", not "kilohertz, one cycle per second",
       which would be wrong by a factor of a thousand. */
    snprintf(out + used, (size_t)outLen - used, "%s%s%.*s%s", before,
             prefixTable[t->prefix].name, (int)strcspn(def->name, ","), def->name, after);
}

/*************************************************************
 * Function:    unit_describe
 * Input:       text (const char*) — a unit, e.g. "km/hr"
 *              out (char*), outLen (int)
 * Output:      char* — out, holding "kilometer per hour"
 **************************************************************/
static char *unit_describe(const char *text, char *out, int outLen)
{
    Unit u;
    int  i, above = 0;

    out[0] = '\0';
    if (!unit_parse(text, &u)) return out;

    /* Top of the fraction, joined with hyphens: newton-meter. */
    for (i = 0; i < u.count; i++)
    {
        if (u.term[i].power < 0) continue;
        if (above++) strncat(out, "-", (size_t)outLen - strlen(out) - 1);
        describe_term(&u.term[i], u.term[i].power, out, outLen);
    }

    /* Bottom of it: one "per" each. */
    for (i = 0; i < u.count; i++)
    {
        if (u.term[i].power > 0) continue;
        strncat(out, " per ", (size_t)outLen - strlen(out) - 1);
        describe_term(&u.term[i], -u.term[i].power, out, outLen);
    }
    return out;
}

/*************************************************************
 * Function:    list_each
 * Input:       symbols (const char*) — units separated by spaces
 * Output:      void — one line each: the symbol, then what it means
 **************************************************************/
static void list_each(const char *symbols)
{
    char symbol[32], meaning[UNIT_TEXT_LEN];
    int  len;

    while (*symbols)
    {
        while (*symbols == ' ') symbols++;
        for (len = 0; *symbols && *symbols != ' '; symbols++)
            if (len < 31) symbol[len++] = *symbols;
        symbol[len] = '\0';
        if (len) printf("    %-16s %s\n", symbol, unit_describe(symbol, meaning, sizeof(meaning)));
    }
}

/*************************************************************
 * Function:    units_list
 * Input:       args (const char*) — what followed "units"; may be empty
 * Output:      void — the units, spelled out and grouped by kind
 * Description: "units" shows everything.  "units speed" shows only the kinds
 *              with that word in their name.  Built from the same table the
 *              conversions use, so it cannot fall out of date.
 **************************************************************/
void units_list(const char *args)
{
    char        want[32];
    const char *group = "";
    int         i, len = 0, shown = 0, combos = 0;

    /* The kind asked for, minus the spaces around it. */
    while (isspace((unsigned char)*args)) args++;
    while (*args && *args != '\n' && len < 31) want[len++] = *args++;
    while (len > 0 && isspace((unsigned char)want[len - 1])) len--;
    want[len] = '\0';

    printf("\n  Units — put one in brackets after a number, like 10[km]\n");
    printf("  ─────────────────────────────────────────────────────\n");

    /* ── single units, each followed by its everyday prefixed forms ── */
    for (i = 0; i < UNIT_COUNT; i++)
    {
        const UnitDef *def = &unitTable[i];

        if (!contains_word(def->group, want)) continue;
        if (strcmp(group, def->group) != 0)
        {
            group = def->group;
            printf("%s  %s\n", shown ? "\n" : "", group);
        }
        printf("    %-16s %s\n", def->symbol, def->name);
        list_each(def->common);
        shown++;
    }

    /* ── common combinations ── */
    for (i = 0; i < COMBO_COUNT; i++)
    {
        if (!contains_word(comboTable[i][0], want)) continue;
        printf("%s  %s\n", (shown || combos) ? "\n" : "", comboTable[i][0]);
        list_each(comboTable[i][1]);
        combos++;
    }

    if (shown + combos == 0)
        printf("  Nothing here is called \"%s\". Type units on its own to see them all.\n", want);

    /* The rules only need saying once, on the full list. */
    if (len == 0)
    {
        printf("\n  Make your own with * / and ^ , like [kg*m/s^2] or [J/(kg*K)].\n");
        printf("  Metric prefixes:  T tera   G giga   M mega   k kilo\n"
               "                    c centi  m milli  u micro  n nano  p pico\n");
        printf("  Upper and lower case matter: mW is a milliwatt, MW a megawatt.\n");
        printf("  Convert at the end of a line:  60[mi/hr] to [km/hr]\n");
        printf("  See one kind at a time:  units speed\n");
    }
    printf("  ─────────────────────────────────────────────────────\n\n");
}
