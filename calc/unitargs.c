/* =============================================================================
 * File:         unitargs.c
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-26
 * Description:  Units in command settings.
 *
 *               Every command has always expected its settings in particular
 *               units: darcy wants D in metres, bldc wants rpm in rpm.  This
 *               file knows what those are.  When a line such as
 *                 darcy f=0.018 L=30 D=50[mm] V=3
 *               comes in, the 50[mm] is converted and the command is handed
 *                 darcy f=0.018 L=30 D=0.050000000000000003 V=3
 *               so it sees the plain numbers it was written for.  It never
 *               finds out, and what it doesn't know can't hurt the plots.
 *
 *               A line with no units in it is passed through untouched.
 *
 *               A new command that takes settings needs one row per setting in
 *               settingTable[].
 * ============================================================================= */
#include "parse.h"
#include "matrix.h"
#include "scalar.h"
#include "units.h"
#include "unitargs.h"

/* ═══════════════════════════════════════════════════════════
   WHAT EACH SETTING EXPECTS
   ═══════════════════════════════════════════════════════════ */

/* Special handling, for the last column. */
#define SET_NORMAL  0
#define SET_CHANGE  1       /* a change in temperature, not a reading       */
#define SET_PAIR    2       /* all of the command's PAIR settings, or none  */
#define SET_EV      3       /* only means anything with units=ev            */

typedef struct {
    const char *command;
    const char *key;
    const char *si;         /* unit expected; NULL = a plain number */
    const char *us;         /* same with units=us; NULL = as si     */
    int         special;
} SettingDef;

static const SettingDef settingTable[] = {
    { "manning",   "R",      "m",             "ft",     SET_NORMAL },
    { "manning",   "S",      "m/m",           NULL,     SET_NORMAL },
    { "manning",   "A",      "m^2",           "ft^2",   SET_NORMAL },
    { "manning",   "D",      "m",             "ft",     SET_NORMAL },

    { "reynolds",  "V",      "m/s",           NULL,     SET_NORMAL },
    { "reynolds",  "D",      "m",             NULL,     SET_NORMAL },
    { "reynolds",  "nu",     "m^2/s",         NULL,     SET_NORMAL },
    { "reynolds",  "rho",    "kg/m^3",        NULL,     SET_NORMAL },
    { "reynolds",  "mu",     "Pa*s",          NULL,     SET_NORMAL },

    { "navier",    "V",      "m/s",           NULL,     SET_NORMAL },
    { "navier",    "D",      "m",             NULL,     SET_NORMAL },
    { "navier",    "nu",     "m^2/s",         NULL,     SET_NORMAL },
    { "navier",    "rho",    "kg/m^3",        NULL,     SET_NORMAL },
    { "navier",    "mu",     "Pa*s",          NULL,     SET_NORMAL },

    { "channel",   "U",      "m/s",           NULL,     SET_NORMAL },
    { "channel",   "nu",     "m^2/s",         NULL,     SET_NORMAL },
    { "channel",   "rho",    "kg/m^3",        NULL,     SET_NORMAL },
    { "channel",   "L",      "m",             NULL,     SET_NORMAL },
    { "channel",   "H",      "m",             NULL,     SET_NORMAL },
    { "channel",   "cx",     "m",             NULL,     SET_NORMAL },
    { "channel",   "cy",     "m",             NULL,     SET_NORMAL },
    { "channel",   "D",      "m",             NULL,     SET_NORMAL },
    { "channel",   "t",      "s",             NULL,     SET_NORMAL },

    { "slittest",  "a",      "m",             NULL,     SET_NORMAL },
    { "slittest",  "d",      "m",             NULL,     SET_NORMAL },
    { "slittest",  "w",      "m",             NULL,     SET_NORMAL },
    { "slittest",  "H",      "m",             NULL,     SET_NORMAL },
    { "slittest",  "Ls",     "m",             NULL,     SET_NORMAL },

    { "darcy",     "L",      "m",             "ft",     SET_NORMAL },
    { "darcy",     "D",      "m",             "ft",     SET_NORMAL },
    { "darcy",     "V",      "m/s",           "ft/s",   SET_NORMAL },

    { "bernoulli", "P1",     "Pa",            NULL,     SET_NORMAL },
    { "bernoulli", "V1",     "m/s",           NULL,     SET_NORMAL },
    { "bernoulli", "z1",     "m",             NULL,     SET_NORMAL },
    { "bernoulli", "P2",     "Pa",            NULL,     SET_NORMAL },
    { "bernoulli", "V2",     "m/s",           NULL,     SET_NORMAL },
    { "bernoulli", "z2",     "m",             NULL,     SET_NORMAL },
    { "bernoulli", "rho",    "kg/m^3",        NULL,     SET_NORMAL },

    { "orifice",   "A",      "m^2",           "ft^2",   SET_NORMAL },
    { "orifice",   "h",      "m",             "ft",     SET_NORMAL },

    { "beam",      "P",      "N",             NULL,     SET_NORMAL },
    { "beam",      "w",      "N/m",           NULL,     SET_NORMAL },
    { "beam",      "L",      "m",             NULL,     SET_NORMAL },
    { "beam",      "E",      "Pa",            NULL,     SET_NORMAL },
    { "beam",      "I",      "m^4",           NULL,     SET_NORMAL },

    { "stress",    "F",      "N",             NULL,     SET_NORMAL },
    { "stress",    "A",      "m^2",           NULL,     SET_NORMAL },
    { "stress",    "E",      "Pa",            NULL,     SET_NORMAL },
    { "stress",    "L",      "m",             NULL,     SET_NORMAL },

    { "mohrs",     "sx",     "Pa",            NULL,     SET_NORMAL },
    { "mohrs",     "sy",     "Pa",            NULL,     SET_NORMAL },
    { "mohrs",     "txy",    "Pa",            NULL,     SET_NORMAL },

    { "idealgas",  "P",      "Pa",            "psi",    SET_NORMAL },
    { "idealgas",  "V",      "m^3",           "ft^3",   SET_NORMAL },
    { "idealgas",  "n",      "mol",           "lbmol",  SET_NORMAL },
    { "idealgas",  "T",      "K",             "degR",   SET_NORMAL },

    { "heatcond",  "k",      "W/(m*K)",       "BTU*in/(hr*ft^2*degF)", SET_NORMAL },
    { "heatcond",  "A",      "m^2",           "ft^2",   SET_NORMAL },
    { "heatcond",  "L",      "m",             "in",     SET_NORMAL },
    /* T1=100[degC] T2=20 would quietly mix Celsius with Kelvin and conduct
       heat uphill, so these two have to agree. */
    { "heatcond",  "T1",     "K",             "degF",   SET_PAIR   },
    { "heatcond",  "T2",     "K",             "degF",   SET_PAIR   },
    { "heatcond",  "Q",      "W",             "BTU/hr", SET_NORMAL },

    { "specheat",  "Q",      "J",             NULL,     SET_NORMAL },
    { "specheat",  "m",      "kg",            NULL,     SET_NORMAL },
    { "specheat",  "c",      "J/(kg*K)",      NULL,     SET_NORMAL },
    { "specheat",  "dT",     "K",             NULL,     SET_CHANGE },

    { "pid",       "dt",     "s",             NULL,     SET_NORMAL },
    { "pid",       "tau",    "s",             NULL,     SET_NORMAL },
    { "pid",       "Tu",     "s",             NULL,     SET_NORMAL },
    { "pid",       "L",      "s",             NULL,     SET_NORMAL },

    { "bldc",      "R",      "ohm",           NULL,     SET_NORMAL },
    { "bldc",      "L",      "H",             NULL,     SET_NORMAL },
    { "bldc",      "Kt",     "N*m/A",         NULL,     SET_NORMAL },
    { "bldc",      "J",      "kg*m^2",        NULL,     SET_NORMAL },
    { "bldc",      "B",      "N*m*s/rad",     NULL,     SET_NORMAL },
    { "bldc",      "Vdc",    "V",             NULL,     SET_NORMAL },
    { "bldc",      "Imax",   "A",             NULL,     SET_NORMAL },
    { "bldc",      "rpm",    "rpm",           NULL,     SET_NORMAL },
    { "bldc",      "load",   "N*m",           NULL,     SET_NORMAL },
    { "bldc",      "tload",  "s",             NULL,     SET_NORMAL },
    { "bldc",      "t",      "s",             NULL,     SET_NORMAL },
    { "bldc",      "bwi",    "Hz",            NULL,     SET_NORMAL },
    { "bldc",      "bws",    "Hz",            NULL,     SET_NORMAL },

    { "stepper",   "R",      "ohm",           NULL,     SET_NORMAL },
    { "stepper",   "L",      "H",             NULL,     SET_NORMAL },
    { "stepper",   "hold",   "N*m",           NULL,     SET_NORMAL },
    { "stepper",   "Irated", "A",             NULL,     SET_NORMAL },
    { "stepper",   "I",      "A",             NULL,     SET_NORMAL },
    { "stepper",   "J",      "kg*m^2",        NULL,     SET_NORMAL },
    { "stepper",   "B",      "N*m*s/rad",     NULL,     SET_NORMAL },
    { "stepper",   "Vs",     "V",             NULL,     SET_NORMAL },
    { "stepper",   "move",   "rev",           NULL,     SET_NORMAL },
    { "stepper",   "rpm",    "rpm",           NULL,     SET_NORMAL },
    { "stepper",   "accel",  "rpm/s",         NULL,     SET_NORMAL },
    { "stepper",   "load",   "N*m",           NULL,     SET_NORMAL },
    { "stepper",   "bwi",    "Hz",            NULL,     SET_NORMAL },

    { "bode",      "tau",    "s",             NULL,     SET_NORMAL },
    { "bode",      "delay",  "s",             NULL,     SET_NORMAL },
    { "bode",      "Kt",     "N*m/A",         NULL,     SET_NORMAL },
    { "bode",      "J",      "kg*m^2",        NULL,     SET_NORMAL },
    { "bode",      "B",      "N*m*s/rad",     NULL,     SET_NORMAL },
    { "bode",      "bwi",    "Hz",            NULL,     SET_NORMAL },
    { "bode",      "bws",    "Hz",            NULL,     SET_NORMAL },
    { "bode",      "fmin",   "Hz",            NULL,     SET_NORMAL },
    { "bode",      "fmax",   "Hz",            NULL,     SET_NORMAL },

    { "asteroid",  "a",      "AU",            NULL,     SET_NORMAL },
    { "asteroid",  "i",      "deg",           NULL,     SET_NORMAL },
    { "asteroid",  "om",     "deg",           NULL,     SET_NORMAL },
    { "asteroid",  "w",      "deg",           NULL,     SET_NORMAL },
    { "asteroid",  "M",      "deg",           NULL,     SET_NORMAL },
    { "asteroid",  "span",   "day",           NULL,     SET_NORMAL },
    { "asteroid",  "step",   "day",           NULL,     SET_NORMAL },
    { "asteroid",  "sa",     "AU",            NULL,     SET_NORMAL },
    { "asteroid",  "si",     "deg",           NULL,     SET_NORMAL },
    { "asteroid",  "som",    "deg",           NULL,     SET_NORMAL },
    { "asteroid",  "sw",     "deg",           NULL,     SET_NORMAL },
    { "asteroid",  "sM",     "deg",           NULL,     SET_NORMAL },

    { "nbody",     "years",  "yr",            NULL,     SET_NORMAL },
    { "nbody",     "a",      "AU",            NULL,     SET_NORMAL },
    { "nbody",     "i",      "deg",           NULL,     SET_NORMAL },
    { "nbody",     "om",     "deg",           NULL,     SET_NORMAL },
    { "nbody",     "w",      "deg",           NULL,     SET_NORMAL },
    { "nbody",     "M",      "deg",           NULL,     SET_NORMAL },

    { "schrodinger", "xmin", "nm",            NULL,     SET_EV     },
    { "schrodinger", "xmax", "nm",            NULL,     SET_EV     },
    { "schrodinger", "a",    "nm",            NULL,     SET_EV     },
    { "schrodinger", "V0",   "eV",            NULL,     SET_EV     },
    { "schrodinger", "k",    "eV/nm^2",       NULL,     SET_EV     },
};
#define SETTING_COUNT ((int)(sizeof(settingTable) / sizeof(settingTable[0])))

/* ═══════════════════════════════════════════════════════════
   FINDING UNITS IN A LINE
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    unit_bracket_here
 * Input:       lineStart (const char*) — start of the text
 *              bracket   (const char*) — a '[' somewhere inside it
 * Output:      int — 1 if it opens a unit, 0 if it opens a matrix
 * Description: The whole trick to sharing brackets: a unit follows a value,
 *              a matrix stands where a value should be.  So 10[ft], $d[ft],
 *              (2+3)[ft] and [1 2][ft] are units, and =[1 2] or ([1 2] is not.
 **************************************************************/
int unit_bracket_here(const char *lineStart, const char *bracket)
{
    const char *before = bracket;

    while (before > lineStart && isspace((unsigned char)before[-1])) before--;
    if (before == lineStart) return 0;
    before--;
    return isalnum((unsigned char)*before) || *before == '_' || *before == '.' ||
           *before == ')' || *before == ']';
}

/*************************************************************
 * Function:    text_has_unit
 * Input:       lineStart (const char*) — start of the line, for context
 *              text      (const char*) — first character to look at
 *              end       (const char*) — one past the last
 * Output:      int — 1 if it holds a unit bracket, or a $name whose value
 *              has a unit
 **************************************************************/
static int text_has_unit(const char *lineStart, const char *text, const char *end)
{
    char   name[32];
    int    len;
    Matrix *m;

    while (text < end)
    {
        if (*text == '[' && unit_bracket_here(lineStart, text)) return 1;
        if (*text != '$') { text++; continue; }

        /* A variable carries its unit with it: D=$d counts too. */
        text++;
        len = 0;
        while (text < end && (isalnum((unsigned char)*text) || *text == '_'))
        {
            if (len < 31) name[len++] = *text;
            text++;
        }
        name[len] = '\0';
        if (var_has_unit(name)) return 1;
        m = get_mat_var(name);
        if (m && !unit_is_plain(&m->unit)) return 1;
    }
    return 0;
}

/*************************************************************
 * Function:    setting_at
 * Input:       lineStart (const char*), text (const char*)
 *              key (char*), keyLen (int) — receives the name before the '='
 * Output:      const char* — first character of the value, or NULL if no
 *              setting starts here
 * Description: A setting is a name at the start of a word, followed directly
 *              by a single '='.
 **************************************************************/
static const char *setting_at(const char *lineStart, const char *text,
                              char *key, int keyLen)
{
    int len = 0;

    if (text > lineStart && !isspace((unsigned char)text[-1]) && text[-1] != ',') return NULL;
    if (!isalpha((unsigned char)*text)) return NULL;

    while (isalnum((unsigned char)*text) || *text == '_')
    {
        if (len < keyLen - 1) key[len++] = *text;
        text++;
    }
    key[len] = '\0';
    return (text[0] == '=' && text[1] != '=') ? text + 1 : NULL;
}

/*************************************************************
 * Function:    find_setting
 * Input:       command (const char*), key (const char*)
 * Output:      const SettingDef* — its row, or NULL if it takes no unit
 **************************************************************/
static const SettingDef *find_setting(const char *command, const char *key)
{
    int i;

    for (i = 0; i < SETTING_COUNT; i++)
        if (strcmp(settingTable[i].command, command) == 0 &&
            strcmp(settingTable[i].key, key) == 0) return &settingTable[i];
    return NULL;
}

/*************************************************************
 * Function:    command_takes_units
 * Input:       command (const char*)
 * Output:      int — 1 if any of its settings are in the table
 **************************************************************/
static int command_takes_units(const char *command)
{
    int i;

    for (i = 0; i < SETTING_COUNT; i++)
        if (strcmp(settingTable[i].command, command) == 0) return 1;
    return 0;
}

/* ═══════════════════════════════════════════════════════════
   CONVERTING A LINE
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    convert_value
 * Input:       command (const char*), key (const char*) — which setting
 *              value   (Quantity)    — what the user gave it
 *              us, ev  (int)         — units=us / units=ev is on the line
 *              out     (double*)     — receives the number the command expects
 * Output:      int — 1 on success, 0 if refused (already reported)
 **************************************************************/
static int convert_value(const char *command, const char *key, Quantity value,
                         int us, int ev, double *out)
{
    const SettingDef *def = find_setting(command, key);
    const char       *wantText;
    char              text[UNIT_TEXT_LEN], kindA[UNIT_TEXT_LEN], kindB[UNIT_TEXT_LEN];
    Unit              want;

    /* The units cancelled out, as in S=2[m]/1[km]: nothing left to convert. */
    *out = value.value;
    if (unit_is_plain(&value.unit)) return 1;

    if (!def)
    {
        unit_fail("%s: %s is a plain number, so it can't take %s.", command, key,
                  quantity_to_text(&value, text, sizeof(text)));
        return 0;
    }
    if (def->special == SET_EV && !ev)
    {
        unit_fail("%s: add units=ev to the line to give %s a unit.", command, key);
        return 0;
    }

    wantText = (us && def->us) ? def->us : def->si;
    if (!unit_parse(wantText, &want)) return 0;
    if (!quantity_convert(&value, &want, def->special == SET_CHANGE, out))
    {
        unit_fail("%s: %s should be %s, like [%s], but %s is %s.", command, key,
                  unit_kind(&want, kindA, sizeof(kindA)), wantText,
                  quantity_to_text(&value, text, sizeof(text)),
                  unit_kind(&value.unit, kindB, sizeof(kindB)));
        return 0;
    }
    return 1;
}

/*************************************************************
 * Function:    unitargs_convert
 * Input:       line   (const char*) — a line as typed
 *              out    (char*)       — receives the line to run
 *              outLen (int)
 * Output:      int — 1 to go ahead, 0 if refused (already reported)
 * Description: Copies the line, replacing each setting that has a unit with
 *              the plain number its command expects.  Anything that is not a
 *              known command, or has no units in it, is copied unchanged.
 **************************************************************/
int unitargs_convert(const char *line, char *out, int outLen)
{
    char        command[32], key[32], next[32], number[40];
    const char *cursor, *value, *end, *lineEnd = line + strlen(line);
    int         len = 0, used = 0, us, ev, withUnit = 0, without = 0;
    double      result;
    Quantity    q;

    snprintf(out, (size_t)outLen, "%s", line);

    /* Which command is this, and is there anything to do? */
    while (isalpha((unsigned char)line[len]) && len < 31) { command[len] = line[len]; len++; }
    command[len] = '\0';
    if (!command_takes_units(command) || !text_has_unit(line, line + len, lineEnd)) return 1;

    us = args_have_us_units(line + len);
    ev = strstr(line, "units=ev") != NULL || strstr(line, "units=eV") != NULL;

    for (cursor = line; cursor < lineEnd; )
    {
        value = setting_at(line, cursor, key, sizeof(key));
        if (!value)
        {
            /* Not a setting: copy a character and move along. */
            if (used < outLen - 1) out[used++] = *cursor;
            cursor++;
            continue;
        }

        /* The value runs until the next setting, or the end of the line. */
        for (end = value; end < lineEnd; end++)
            if (end > value && setting_at(line, end, next, sizeof(next))) break;

        /* Copy "key=" across. */
        used += snprintf(out + used, (size_t)(outLen - used), "%s=", key);
        cursor = value;
        while (value < end && isspace((unsigned char)*value)) value++;

        /* Lists, such as bode's num=[1 2], are always plain. */
        if ((*value == '[' || (*value == '$' && is_matrix_context(value))) &&
            text_has_unit(line, value, end))
        {
            unit_fail("%s: %s is a list of plain numbers, so it can't take a unit.", command, key);
            return 0;
        }

        /* No unit in this one: the loop above copies it as it is. */
        if (!text_has_unit(line, value, end))
        {
            const SettingDef *def = find_setting(command, key);

            if (def && def->special == SET_PAIR) without++;
            continue;
        }

        /* A potential like V=0.5*$x^2 is worked out thousands of times by the
           command itself, long after this function has gone home. */
        if (strcmp(command, "schrodinger") == 0 && strcmp(key, "V") == 0)
        {
            char        copy[UNITARGS_LINE_LEN];
            const char *scan;
            int         n = 0;

            /* $x is about to be replaced by the grid, so a unit on the user's
               own $x is nothing to object to.  Any other unit is. */
            for (scan = value; scan < end; scan++)
            {
                if (scan[0] == '$' && scan[1] == 'x' &&
                    !isalnum((unsigned char)scan[2]) && scan[2] != '_') continue;
                if (n < (int)sizeof(copy) - 1) copy[n++] = *scan;
            }
            copy[n] = '\0';
            if (!text_has_unit(copy, copy, copy + n)) continue;

            unit_fail("schrodinger: the formula for V can't use units. "
                      "Write it in eV and nm, with units=ev.");
            return 0;
        }

        q = parse_quantity(&value);
        if (unit_error || !convert_value(command, key, q, us, ev, &result)) return 0;

        /* The parser also eats the space after a value.  Give it back, or the
           next setting ends up glued to this one and quietly ignored. */
        while (value > cursor && isspace((unsigned char)value[-1])) value--;

        if (find_setting(command, key) && find_setting(command, key)->special == SET_PAIR)
            withUnit++;

        /* 17 digits, so that nothing is lost on the way through text. */
        snprintf(number, sizeof(number), "%.17g", result);
        used += snprintf(out + used, (size_t)(outLen - used), "%s", number);
        cursor = value;
    }
    out[used < outLen ? used : outLen - 1] = '\0';

    if (withUnit && without)
    {
        unit_fail("%s: one temperature has a unit and the other doesn't. "
                  "Give both a unit, or neither.", command);
        return 0;
    }
    return 1;
}
