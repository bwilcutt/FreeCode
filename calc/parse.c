#define _GNU_SOURCE
#include "parse.h"
#include "matrix.h"
#include "reynolds.h"
#include "mannings.h"
#include "darcy.h"
#include "bernoulli.h"
#include "mohr.h"
#include "specheat.h"
#include "beam.h"
#include "orifice.h"
#include "stress.h"
#include "idealgas.h"
#include "heatcond.h"
#include "pid.h"
#include "bldc.h"
#include "stepper.h"
#include "bode.h"
#include "chem.h"
#include "chem_lab.h"
#include "csv.h"
#include "fft.h"
#include "asteroid.h"
#include "nbody.h"
#include "navier.h"
#include "channel.h"
#include "slittest.h"
#include "schrodinger.h"
#include "dump.h"
#include "mathfuncs.h"
#include "units.h"
#include "unitargs.h"
#include "longmath.h"

Variable   *vars = NULL;
const char *expr;
double parse_comparison();
Quantity parse_q_factor();
Quantity parse_q_expression();
Quantity parse_q_comparison();
 
/*************************************************************
 * Function:    set_var_quantity
 * Input:       name (const char*) — null-terminated variable name (max 31 chars)
 *              q    (Quantity)    — value and unit to assign to the variable
 * Output:      void
 * Description: Searches the scalar variable linked list for an existing entry
 *              matching name and updates it if found.
 *              If not found, allocates a new node and prepends it to the list.
 **************************************************************/
void set_var_quantity(const char *name, Quantity q)
{
    Variable *varNode;
    Variable *newVar;
 
    for (varNode = vars; varNode; varNode = varNode->next)
    {
        if (strcmp(varNode->name, name) == 0)
        {
            varNode->value = q.value;
            varNode->unit  = q.unit;

            /* The long copy, if any, was of the old value. */
            if (varNode->big) { long_free(varNode->big); varNode->big = NULL; }
            return;
        }
    }
    newVar           = malloc(sizeof(Variable));
    strncpy(newVar->name, name, 31);
    newVar->name[31] = '\0';
    newVar->value    = q.value;
    newVar->unit     = q.unit;
    newVar->big      = NULL;
    newVar->next     = vars;
    vars             = newVar;
}

/*************************************************************
 * Function:    set_var
 * Input:       name (const char*) — null-terminated variable name (max 31 chars)
 *              val  (double)      — value to assign to the variable
 * Output:      void
 * Description: Stores a plain number.  This is what the commands use for their
 *              results.
 **************************************************************/
void set_var(const char *name, double val)
{
    set_var_quantity(name, quantity_plain(val));
}
 
/*************************************************************
 * Function:    get_var_quantity
 * Input:       name (const char*) — null-terminated variable name to look up
 * Output:      Quantity — the stored value and unit, or 0 if not found
 * Description: Performs a linear search through the scalar variable list.
 *              Prints a warning message and returns 0 if the name is not found,
 *              allowing callers to proceed without crashing on unknown variables.
 **************************************************************/
Quantity get_var_quantity(const char *name)
{
    Variable *varNode;
 
    for (varNode = vars; varNode; varNode = varNode->next)
        if (strcmp(varNode->name, name) == 0)
            return quantity_of(varNode->value, &varNode->unit);
    printf("Unknown variable: %s\n", name);

    return quantity_plain(0);
}

/*************************************************************
 * Function:    get_var
 * Input:       name (const char*) — null-terminated variable name to look up
 * Output:      double — the stored number, or 0 if the variable is not found
 **************************************************************/
double get_var(const char *name)
{
    return get_var_quantity(name).value;
}

/*************************************************************
 * Function:    var_has_unit
 * Input:       name (const char*) — null-terminated variable name to look up
 * Output:      int — 1 if it exists and has a unit.  Silent if it does not exist.
 **************************************************************/
int var_has_unit(const char *name)
{
    Variable *varNode;

    for (varNode = vars; varNode; varNode = varNode->next)
        if (strcmp(varNode->name, name) == 0) return !unit_is_plain(&varNode->unit);
    return 0;
}
 
/*************************************************************
 * Function:    parse_q_operand
 * Input:       void — reads from the global cursor expr
 * Output:      Quantity — the value of the highest-precedence operand at expr
 * Description: Handles the highest-precedence scalar operands: parenthesised
 *              sub-expressions, variable references ($name), built-in function
 *              calls (sin, cos, tan, sqrt, abs, log, exp), unary sign operators,
 *              and numeric literals.  Advances expr past all consumed characters.
 *              A unit after the operand is left for parse_q_factor().
 **************************************************************/
Quantity parse_q_operand()
{
    char   name[32];
    char   funcName[32];   /* enlarged: longest new name is "vmedian" */
    int    charIdx;
    Quantity arg, arg2, arg3;
    double   argValue;
    Unit     unit;
    char  *parseEnd;
    Quantity result;
    Matrix *mv;
 
    while (isspace(*expr)) expr++;
 
    if (*expr == '(')
    {
        expr++;
        result = parse_q_comparison();
        if (*expr == ')') expr++;
        return result;
    }
 
    if (*expr == '$')
    {
        expr++;
        charIdx = 0;
        memset(name, 0, sizeof(name));
        while (isalnum(*expr) || *expr == '_') name[charIdx++] = *expr++;
        return get_var_quantity(name);
    }
 
    if (isalpha(*expr))
    {
        charIdx = 0;
        memset(funcName, 0, sizeof(funcName));
        /* Digits count as part of the name once it has started. Without
           them log10(100) was read as log, then 10, and cheerfully
           returned the natural log of 10. */
        while (isalnum(*expr) || *expr == '_') funcName[charIdx++] = *expr++;

        /* ── two-argument scalar functions ── */
        /* These read their own '(' arg1 , arg2 ')' to avoid parse_q_factor()
           consuming the opening paren as a sub-expression.              */
        if (strcmp(funcName, "atan2") == 0 ||
            strcmp(funcName, "pow")   == 0 ||
            strcmp(funcName, "mod")   == 0 ||
            strcmp(funcName, "min")   == 0 ||
            strcmp(funcName, "max")   == 0 ||
            strcmp(funcName, "hypot") == 0)
        {
            while (isspace(*expr)) expr++;
            if (*expr == '(') expr++;
            arg = parse_q_comparison();
            while (isspace(*expr)) expr++;
            if (*expr == ',') expr++;
            arg2 = parse_q_comparison();
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;

            /* pow is the odd one out: its second argument is a bare power. */
            if (strcmp(funcName, "pow") == 0)
                return quantity_pow(arg, quantity_need_plain(arg2, "The power in pow()"));

            /* The rest compare like with like, in the first one's unit. */
            arg2 = quantity_match(arg2, &arg, "compare");
            if (strcmp(funcName, "atan2") == 0)
                return quantity_plain(atan2(arg.value, arg2.value));
            if (strcmp(funcName, "mod")   == 0) arg.value = fmod(arg.value, arg2.value);
            if (strcmp(funcName, "min")   == 0) arg.value = (arg.value < arg2.value) ? arg.value : arg2.value;
            if (strcmp(funcName, "max")   == 0) arg.value = (arg.value > arg2.value) ? arg.value : arg2.value;
            if (strcmp(funcName, "hypot") == 0) arg.value = hypot(arg.value, arg2.value);
            return arg;
        }

        /* ── three-argument scalar functions ── */
        if (strcmp(funcName, "clamp") == 0)
        {
            while (isspace(*expr)) expr++;
            if (*expr == '(') expr++;
            arg = parse_q_comparison();
            while (isspace(*expr)) expr++;
            if (*expr == ',') expr++;
            arg2 = parse_q_comparison();
            while (isspace(*expr)) expr++;
            if (*expr == ',') expr++;
            arg3 = parse_q_comparison();
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;
            arg2 = quantity_match(arg2, &arg, "compare");
            arg3 = quantity_match(arg3, &arg, "compare");
            if (arg.value < arg2.value) return arg2;
            if (arg.value > arg3.value) return arg3;
            return arg;
        }

        /* ── vector -> scalar functions  (argument must be $varname) ── */
        if (strcmp(funcName, "vsum")    == 0 ||
            strcmp(funcName, "vmean")   == 0 ||
            strcmp(funcName, "vmedian") == 0 ||
            strcmp(funcName, "vstd")    == 0 ||
            strcmp(funcName, "vvar")    == 0 ||
            strcmp(funcName, "vmin")    == 0 ||
            strcmp(funcName, "vmax")    == 0 ||
            strcmp(funcName, "vnorm")   == 0 ||
            strcmp(funcName, "vlen")    == 0 ||
            strcmp(funcName, "entropy") == 0)
        {
            while (isspace(*expr)) expr++;
            if (*expr == '(') expr++;
            while (isspace(*expr)) expr++;
            if (*expr == '$') expr++;   /* skip leading $ */
            charIdx = 0;
            memset(name, 0, sizeof(name));
            while (isalnum(*expr) || *expr == '_') name[charIdx++] = *expr++;
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;

            mv = get_mat_var(name);
            if (!mv) { printf("%s: unknown matrix variable $%s\n", funcName, name); return quantity_plain(0.0); }

            /* Counting and proportions do not depend on the unit. */
            if (strcmp(funcName, "vlen")    == 0) return quantity_plain((double)(mv->rows * mv->cols));
            if (strcmp(funcName, "entropy") == 0) return quantity_plain(vf_entropy(mv));

            /* These answer in the same unit as the list. */
            if (strcmp(funcName, "vmean")   == 0) return quantity_of(vf_mean(mv),   &mv->unit);
            if (strcmp(funcName, "vmedian") == 0) return quantity_of(vf_median(mv), &mv->unit);
            if (strcmp(funcName, "vmin")    == 0) return quantity_of(vf_min(mv),    &mv->unit);
            if (strcmp(funcName, "vmax")    == 0) return quantity_of(vf_max(mv),    &mv->unit);

            /* Spread is a difference: for degC readings it comes out in K. */
            unit = unit_of_change(&mv->unit);
            if (strcmp(funcName, "vstd")    == 0) return quantity_of(vf_std(mv), &unit);
            if (strcmp(funcName, "vvar")    == 0)
            {
                result       = quantity_pow(quantity_of(1.0, &unit), 2.0);
                result.value = vf_var(mv);
                return result;
            }

            /* Totals.  Adding up thermometer readings means nothing. */
            if (unit_is_reading(&mv->unit))
                unit_fail("%s can't total temperature readings. Try vmean, or convert "
                          "the list to [K] first.", funcName);
            if (strcmp(funcName, "vsum")    == 0) return quantity_of(vf_sum(mv),  &mv->unit);
            if (strcmp(funcName, "vnorm")   == 0) return quantity_of(vf_norm(mv), &mv->unit);
        }

        /* ── interp($xv, $yv, x) ── */
        if (strcmp(funcName, "interp") == 0)
        {
            char name2[32];
            Matrix *xv, *yv;
            Quantity xq;
            Quantity firstX;
            int     ci;

            while (isspace(*expr)) expr++;
            if (*expr == '(') expr++;
            while (isspace(*expr)) expr++;
            if (*expr == '$') expr++;
            ci = 0; memset(name,  0, sizeof(name));
            while (isalnum(*expr) || *expr == '_') name[ci++]  = *expr++;
            while (isspace(*expr)) expr++;
            if (*expr == ',') expr++;
            while (isspace(*expr)) expr++;
            if (*expr == '$') expr++;
            ci = 0; memset(name2, 0, sizeof(name2));
            while (isalnum(*expr) || *expr == '_') name2[ci++] = *expr++;
            while (isspace(*expr)) expr++;
            if (*expr == ',') expr++;
            xq = parse_q_comparison();
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;

            xv = get_mat_var(name);
            yv = get_mat_var(name2);
            if (!xv || !yv) { printf("interp: unknown variable\n"); return quantity_plain(0.0); }

            /* Look x up in the unit of the x list; answer in that of the y list. */
            firstX = quantity_of(xv->data[0], &xv->unit);
            xq     = quantity_match(xq, &firstX, "compare");
            return quantity_of(vf_interp(xv, yv, xq.value), &yv->unit);
        }

        /* ── single-argument functions (original + new) ── */
        /* With parentheses, stop at the closing one.  Otherwise sqrt(4)[m]
           would hand the [m] to the 4 and return the square root of a metre. */
        while (isspace(*expr)) expr++;
        arg = (*expr == '(') ? parse_q_operand() : parse_q_factor();

        /* These keep the unit they were given. */
        if (strcmp(funcName, "abs")   == 0) { arg.value = fabs(arg.value);  return arg; }
        if (strcmp(funcName, "floor") == 0) { arg.value = floor(arg.value); return arg; }
        if (strcmp(funcName, "ceil")  == 0) { arg.value = ceil(arg.value);  return arg; }
        if (strcmp(funcName, "round") == 0) { arg.value = round(arg.value); return arg; }
        if (strcmp(funcName, "trunc") == 0) { arg.value = trunc(arg.value); return arg; }

        /* Roots take the root of the unit too. */
        if (strcmp(funcName, "sqrt")  == 0)
        {
            if (unit_is_plain(&arg.unit)) return quantity_plain(sqrt(arg.value));
            return quantity_pow(arg, 0.5);
        }
        if (strcmp(funcName, "cbrt")  == 0)
        {
            /* pow() will not take a cube root of a negative; cbrt() will. */
            result       = quantity_pow(quantity_of(fabs(arg.value), &arg.unit), 1.0 / 3.0);
            result.value = (arg.value < 0) ? -result.value : result.value;
            if (unit_is_plain(&arg.unit)) result.value = cbrt(arg.value);
            return result;
        }
        if (strcmp(funcName, "sign")  == 0)
            return quantity_plain((arg.value > 0.0) - (arg.value < 0.0));

        /* Trig takes radians, or anything that is an angle. */
        if (strcmp(funcName, "sin")   == 0) return quantity_plain(sin(quantity_need_angle(arg, "sin()")));
        if (strcmp(funcName, "cos")   == 0) return quantity_plain(cos(quantity_need_angle(arg, "cos()")));
        if (strcmp(funcName, "tan")   == 0) return quantity_plain(tan(quantity_need_angle(arg, "tan()")));

        /* Everything below only makes sense for a plain number. */
        argValue = quantity_need_plain(arg, funcName);

        /* original */
        if (strcmp(funcName, "log")   == 0) return quantity_plain(log(argValue));
        if (strcmp(funcName, "log10") == 0) return quantity_plain(log10(argValue));
        if (strcmp(funcName, "exp")   == 0) return quantity_plain(exp(argValue));

        /* inverse trig */
        if (strcmp(funcName, "asin")  == 0) return quantity_plain(asin(argValue));
        if (strcmp(funcName, "acos")  == 0) return quantity_plain(acos(argValue));
        if (strcmp(funcName, "atan")  == 0) return quantity_plain(atan(argValue));

        /* hyperbolic */
        if (strcmp(funcName, "sinh")  == 0) return quantity_plain(sinh(argValue));
        if (strcmp(funcName, "cosh")  == 0) return quantity_plain(cosh(argValue));
        if (strcmp(funcName, "tanh")  == 0) return quantity_plain(tanh(argValue));

        /* inverse hyperbolic */
        if (strcmp(funcName, "asinh") == 0) return quantity_plain(asinh(argValue));
        if (strcmp(funcName, "acosh") == 0) return quantity_plain(acosh(argValue));
        if (strcmp(funcName, "atanh") == 0) return quantity_plain(atanh(argValue));

        /* angle conversion */
        if (strcmp(funcName, "deg")   == 0) return quantity_plain(argValue * (180.0 / M_PI));
        if (strcmp(funcName, "rad")   == 0) return quantity_plain(argValue * (M_PI  / 180.0));

        /* logarithms */
        if (strcmp(funcName, "log2")  == 0) return quantity_plain(log2(argValue));
        if (strcmp(funcName, "log1p") == 0) return quantity_plain(log1p(argValue));
        if (strcmp(funcName, "expm1") == 0) return quantity_plain(expm1(argValue));

        /* engineering dB */
        if (strcmp(funcName, "db")    == 0) return quantity_plain(20.0 * log10(fabs(argValue)));
        if (strcmp(funcName, "dbp")   == 0) return quantity_plain(10.0 * log10(fabs(argValue)));

        printf("Unknown function: %s\n", funcName);
        return quantity_plain(0);
    }
 
    if (*expr == '-')
    {
        expr++;
        result       = parse_q_factor();
        result.value = -result.value;
        return result;
    }
    if (*expr == '+') { expr++; return parse_q_factor(); }
 
    result = quantity_plain(strtod(expr, &parseEnd));
    expr   = parseEnd;

    return result;
}
 
/*************************************************************
 * Function:    parse_q_factor
 * Input:       void — reads from the global cursor expr
 * Output:      Quantity — an operand with its unit, if one follows it
 * Description: Reads an operand, then an optional [unit].  Binding the unit
 *              this tightly is what makes 10[ft]^2 the square of ten feet.
 **************************************************************/
Quantity parse_q_factor()
{
    Quantity    result = parse_q_operand();
    const char *scan   = expr;
    char        haveText[UNIT_TEXT_LEN], wantText[UNIT_TEXT_LEN];
    Unit        unit;

    while (isspace(*scan)) scan++;
    if (*scan != '[') return result;

    expr = unit_read_bracket(scan, &unit);
    if (unit_error) return result;

    /* $d[m] when $d is already in feet: convert it, or overrule it?
       Better to ask than to be confidently wrong. */
    if (!unit_is_plain(&result.unit))
    {
        unit_fail("That already has a unit, [%s]. To convert it, end the line with: to [%s]",
                  unit_to_text(&result.unit, haveText, sizeof(haveText)),
                  unit_to_text(&unit, wantText, sizeof(wantText)));
        return result;
    }
    result.unit = unit;
    return result;
}

/*************************************************************
 * Function:    parse_q_power
 * Input:       void — reads from the global cursor expr
 * Output:      Quantity — the value of a base^exponent expression at expr
 * Description: Handles the right-associative '^' exponentiation operator at
 *              higher precedence than '*' and '/'.  Calls parse_q_factor() for
 *              the base, then recurses into itself for the exponent so that
 *              2^3^2 evaluates as 2^(3^2) = 512, matching math convention.
 *              Advances expr past all consumed characters.
 **************************************************************/
Quantity parse_q_power()
{
    Quantity base = parse_q_factor();
    while (isspace(*expr)) expr++;
    if (*expr == '^')
    {
        expr++;
        Quantity power = parse_q_power();   /* right-associative: recurse */
        return quantity_pow(base, quantity_need_plain(power, "A power"));
    }
    return base;
}

/*************************************************************
 * Function:    parse_q_term
 * Input:       void — reads from the global cursor expr
 * Output:      Quantity — the value of the multiplicative sub-expression at expr
 * Description: Handles left-associative '*' and '/' operators at medium
 *              precedence by repeatedly calling parse_q_power() for each operand.
 *              Advances expr past all consumed characters.
 **************************************************************/
Quantity parse_q_term()
{
    Quantity result;
    char     operatorChar;
    Quantity rightOperand;
 
    result = parse_q_power();
    while (isspace(*expr)) expr++;
    while (*expr == '*' || *expr == '/')
    {
        operatorChar = *expr++;
        rightOperand = parse_q_power();
        result = (operatorChar == '*') ? quantity_mul(result, rightOperand)
                                       : quantity_div(result, rightOperand);
        while (isspace(*expr)) expr++;
    }

    return result;
}
 
/*************************************************************
 * Function:    parse_q_expression
 * Input:       void — reads from the global cursor expr
 * Output:      Quantity — the value of the additive sub-expression at expr
 * Description: Handles left-associative '+' and '-' operators at the lowest
 *              arithmetic precedence by repeatedly calling parse_q_term() for
 *              each operand.  Advances expr past all consumed characters.
 **************************************************************/
Quantity parse_q_expression()
{
    Quantity result;
    char     operatorChar;
    Quantity rightOperand;
 
    result = parse_q_term();
    while (isspace(*expr)) expr++;
    while (*expr == '+' || *expr == '-')
    {
        operatorChar = *expr++;
        rightOperand = parse_q_term();
        result = (operatorChar == '+') ? quantity_add(result, rightOperand)
                                       : quantity_sub(result, rightOperand);
        while (isspace(*expr)) expr++;
    }

    return result;
}
 
/* ═══════════════════════════════════════════════════════════
   MATRIX EXPRESSION PARSER
   ═══════════════════════════════════════════════════════════ */
 
Matrix *parse_mat_expr();
 
/*************************************************************
 * Function:    parse_mat_operand
 * Input:       void — reads from the global cursor expr
 * Output:      Matrix* — a newly allocated matrix, or NULL on parse error
 * Description: Handles the highest-precedence matrix operands: bracket literals
 *              ([r0c0 r0c1; r1c0 r1c1]), parenthesised sub-expressions, matrix
 *              variable references ($name), and named matrix functions
 *              (transpose, inv, scale).  Returns a caller-owned Matrix* on
 *              success or NULL on any parse or dimension error.
 **************************************************************/
Matrix *parse_mat_operand()
{
    double      literalVals[1024];
    int         totalElems;
    int         rowCount;
    int         colsPerRow;
    int         colsThisRow;
    char       *parseEnd;
    double      elemVal;
    char        varName[32];
    char        funcName[16];
    int         charIdx;
    Matrix     *parsedMatrix;
    Matrix     *argMatrix;
    Matrix     *resultMatrix;
    Quantity    scaleValue;
 
    totalElems  = 0;
    rowCount    = 0;
    colsPerRow  = -1;
    colsThisRow = 0;
    charIdx     = 0;
    scaleValue  = quantity_plain(0);
    parsedMatrix  = NULL;
    argMatrix     = NULL;
    resultMatrix  = NULL;
 
    while (isspace(*expr)) expr++;
 
    if (*expr == '[')
    {
        expr++;
        while (*expr && *expr != ']')
        {
            while (*expr == ' ' || *expr == '\t') expr++;
            if (!*expr || *expr == ']') break;
            if (*expr == ';')
            {
                if (colsPerRow < 0)
                    colsPerRow = colsThisRow;
                else if (colsThisRow != colsPerRow)
                {
                    printf("matrix literal: row widths differ\n");
                    return NULL;
                }
                rowCount++;
                colsThisRow = 0;
                expr++;
                continue;
            }
            if (*expr == ',') { expr++; continue; }
            elemVal = strtod(expr, &parseEnd);
            if (parseEnd == expr) { expr++; continue; }

            /* [1[m] 2[m]]: one unit covers the whole matrix, so it goes outside. */
            if (*parseEnd == '[')
            {
                unit_fail("Put the unit after the whole matrix, like [1 2 3][m].");
                return NULL;
            }
            if (totalElems < 1024) literalVals[totalElems++] = elemVal;
            colsThisRow++;
            expr = parseEnd;
        }
        if (*expr == ']') expr++;
        if (colsThisRow > 0)
        {
            if (colsPerRow < 0)
                colsPerRow = colsThisRow;
            else if (colsThisRow != colsPerRow)
            {
                printf("matrix literal: last row width differs\n");
                return NULL;
            }
            rowCount++;
        }
        if (rowCount == 0 || colsPerRow <= 0)
        {
            printf("matrix literal: empty matrix\n");
            return NULL;
        }
        parsedMatrix = mat_new(rowCount, colsPerRow);
        memcpy(parsedMatrix->data, literalVals, totalElems * sizeof(double));
        return parsedMatrix;
    }
 
    if (*expr == '(')
    {
        expr++;
        parsedMatrix = parse_mat_expr();
        while (isspace(*expr)) expr++;
        if (*expr == ')') expr++;
        return parsedMatrix;
    }
 
    if (*expr == '$')
    {
        expr++;
        charIdx = 0;
        memset(varName, 0, sizeof(varName));
        while (isalnum(*expr) || *expr == '_') varName[charIdx++] = *expr++;
        parsedMatrix = get_mat_var(varName);
        if (!parsedMatrix)
        {
            printf("Unknown matrix variable: $%s\n", varName);
            return NULL;
        }
        return mat_copy(parsedMatrix);
    }
 
    if (isalpha(*expr))
    {
        charIdx = 0;
        memset(funcName, 0, sizeof(funcName));
        while (isalpha(*expr)) funcName[charIdx++] = *expr++;
        while (isspace(*expr)) expr++;
        if (*expr == '(') expr++;
 
        if (strcmp(funcName, "transpose") == 0)
        {
            argMatrix = parse_mat_expr();
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;
            if (!argMatrix) return NULL;
            resultMatrix = mat_transpose(argMatrix);
            mat_free(argMatrix);
            return resultMatrix;
        }
 
        if (strcmp(funcName, "inv") == 0)
        {
            argMatrix = parse_mat_expr();
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;
            if (!argMatrix) return NULL;
            resultMatrix = mat_inv(argMatrix);
            if (resultMatrix)
                resultMatrix->unit = quantity_pow(quantity_of(1.0, &argMatrix->unit), -1.0).unit;
            mat_free(argMatrix);
            return resultMatrix;
        }
 
        if (strcmp(funcName, "scale") == 0)
        {
            argMatrix = parse_mat_expr();
            while (isspace(*expr)) expr++;
            if (*expr == ',') expr++;
            scaleValue   = parse_q_expression();
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;
            if (!argMatrix) return NULL;

            /* Multiply the units once, then scale by whatever that came to. */
            scaleValue   = quantity_mul(quantity_of(1.0, &argMatrix->unit), scaleValue);
            resultMatrix = mat_scale(argMatrix, scaleValue.value);
            resultMatrix->unit = scaleValue.unit;
            mat_free(argMatrix);
            return resultMatrix;
        }
 
        /* ── vtop($v, n): the n largest values and their positions ── */
        if (strcmp(funcName, "vtop") == 0)
        {
            double topCount;

            /* Read the list, the comma, the count and the closing paren. */
            argMatrix = parse_mat_expr();
            while (isspace(*expr)) expr++;
            if (*expr == ',') expr++;
            topCount = quantity_need_plain(parse_q_expression(), "The count in vtop()");
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;
            if (!argMatrix) return NULL;

            /* Values in one column and positions in the other: one unit cannot
               honestly describe both. */
            if (!unit_is_plain(&argMatrix->unit))
            {
                unit_fail("vtop() lists values beside their positions, so it can't keep a unit. "
                          "Give it a plain list.");
                mat_free(argMatrix);
                return NULL;
            }

            /* vf_top prints its own error and returns NULL if unhappy. */
            resultMatrix = vf_top(argMatrix, topCount);
            mat_free(argMatrix);
            return resultMatrix;
        }

        /* ── vector generators ── */
        if (strcmp(funcName, "linspace") == 0)
        {
            Quantity lsA, lsB;
            int      lsN;
            lsA = parse_q_expression();
            while (isspace(*expr)) expr++;
            if (*expr == ',') expr++;
            lsB = parse_q_expression();
            while (isspace(*expr)) expr++;
            if (*expr == ',') expr++;
            lsN = (int)quantity_need_plain(parse_q_expression(), "The count in linspace()");
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;

            /* Both ends in the first one's unit, which the list then keeps. */
            lsB          = quantity_match(lsB, &lsA, "compare");
            resultMatrix = vf_linspace(lsA.value, lsB.value, lsN);
            if (resultMatrix) resultMatrix->unit = lsA.unit;
            return resultMatrix;
        }

        if (strcmp(funcName, "zeros") == 0)
        {
            int zN = (int)quantity_need_plain(parse_q_expression(), "The count in zeros()");
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;
            return vf_zeros(zN);
        }

        if (strcmp(funcName, "ones") == 0)
        {
            int oN = (int)quantity_need_plain(parse_q_expression(), "The count in ones()");
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;
            return vf_ones(oN);
        }

        /* ── eigen decomposition (real symmetric matrices) ──
           eig($A)    -> column of eigenvalues, smallest first
           eigvec($A) -> matrix whose column k is the eigenvector for
                         eigenvalue k of eig($A)
           Two functions rather than one, because a matrix expression
           returns exactly one matrix and C has no multiple return values
           (MATLAB users will have to cope). */
        if (strcmp(funcName, "eig") == 0 || strcmp(funcName, "eigvec") == 0)
        {
            Matrix *eigValues   = NULL;
            Matrix *eigVectors  = NULL;
            int     wantVectors = (strcmp(funcName, "eigvec") == 0);

            /* Read the argument and the closing paren. */
            argMatrix = parse_mat_expr();
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;
            if (!argMatrix) return NULL;

            /* Only compute eigenvectors when they were asked for — they are
               the expensive part. mat_eig_sym prints its own error. */
            if (mat_eig_sym(argMatrix, &eigValues,
                            wantVectors ? &eigVectors : NULL) != 0)
            {
                mat_free(argMatrix);
                return NULL;
            }

            /* Eigenvalues are in the matrix's unit; eigenvectors are pure
               directions and have none. */
            eigValues->unit = argMatrix->unit;
            mat_free(argMatrix);

            /* Hand back the one the caller wanted; discard the other. */
            if (wantVectors)
            {
                mat_free(eigValues);
                return eigVectors;
            }
            return eigValues;
        }

        printf("Unknown matrix function: %s\n", funcName);
        while (*expr && *expr != ')') expr++;
        if (*expr == ')') expr++;
        return NULL;
    }
 
    printf("Matrix parse error near: %.12s\n", expr);

    return NULL;
}
 
/*************************************************************
 * Function:    parse_mat_primary
 * Input:       void — reads from the global cursor expr
 * Output:      Matrix* — an operand with its unit, or NULL on error
 * Description: Reads a matrix operand, then an optional [unit] that covers
 *              every element, as in [1 2; 3 4][m].
 **************************************************************/
Matrix *parse_mat_primary()
{
    Matrix     *result = parse_mat_operand();
    const char *scan   = expr;
    char        haveText[UNIT_TEXT_LEN], wantText[UNIT_TEXT_LEN];
    Unit        unit;

    while (isspace(*scan)) scan++;
    if (!result || *scan != '[') return result;

    expr = unit_read_bracket(scan, &unit);
    if (!unit_error && !unit_is_plain(&result->unit))
        unit_fail("That already has a unit, [%s]. To convert it, end the line with: to [%s]",
                  unit_to_text(&result->unit, haveText, sizeof(haveText)),
                  unit_to_text(&unit, wantText, sizeof(wantText)));
    if (unit_error) { mat_free(result); return NULL; }

    result->unit = unit;
    return result;
}

/*************************************************************
 * Function:    mat_mul_units
 * Input:       left, right (const Matrix*) — operands, in that order
 * Output:      Matrix* — caller-owned product with its unit, or NULL on error
 * Description: mat_mul() does the numbers.  The units multiply once for the
 *              whole matrix, along with any conversion between them.
 **************************************************************/
static Matrix *mat_mul_units(const Matrix *left, const Matrix *right)
{
    Matrix  *result = mat_mul(left, right);
    Quantity unit;
    int      elemIdx;

    if (!result || (unit_is_plain(&left->unit) && unit_is_plain(&right->unit))) return result;

    unit = quantity_mul(quantity_of(1.0, &left->unit), quantity_of(1.0, &right->unit));
    for (elemIdx = 0; elemIdx < result->rows * result->cols; elemIdx++)
        result->data[elemIdx] *= unit.value;
    result->unit = unit.unit;
    return result;
}

/*************************************************************
 * Function:    mat_sum_units
 * Input:       left, right  (const Matrix*) — operands, in that order
 *              operatorChar (char)          — '+' or '-'
 * Output:      Matrix* — caller-owned result with its unit, or NULL on error
 * Description: mat_add() and mat_sub() check the shapes and do plain numbers.
 *              With units, each pair goes through the same rules as scalars.
 **************************************************************/
static Matrix *mat_sum_units(const Matrix *left, const Matrix *right, char operatorChar)
{
    Matrix  *result = (operatorChar == '+') ? mat_add(left, right) : mat_sub(left, right);
    Quantity a, b;
    int      elemIdx;

    if (!result || (unit_is_plain(&left->unit) && unit_is_plain(&right->unit))) return result;

    for (elemIdx = 0; elemIdx < result->rows * result->cols && !unit_error; elemIdx++)
    {
        a = quantity_of(left->data[elemIdx],  &left->unit);
        b = quantity_of(right->data[elemIdx], &right->unit);
        a = (operatorChar == '+') ? quantity_add(a, b) : quantity_sub(a, b);
        result->data[elemIdx] = a.value;
        result->unit          = a.unit;
    }
    return result;
}

/*************************************************************
 * Function:    parse_mat_term
 * Input:       void — reads from the global cursor expr
 * Output:      Matrix* — result of matrix multiplication chain, or NULL on error
 * Description: Handles left-associative matrix '*' (multiplication) by
 *              repeatedly calling parse_mat_primary() and mat_mul().
 *              Frees intermediate matrices and returns NULL if any operand
 *              or multiplication fails.
 **************************************************************/
Matrix *parse_mat_term()
{
    Matrix *resultMatrix;
    Matrix *rightMatrix;
    Matrix *tempMatrix;
 
    resultMatrix = parse_mat_primary();
    rightMatrix  = NULL;
    tempMatrix   = NULL;
 
    while (isspace(*expr)) expr++;

    while (*expr == '*')
    {
        expr++;
        rightMatrix  = parse_mat_primary();
        tempMatrix   = (resultMatrix && rightMatrix) ? mat_mul_units(resultMatrix, rightMatrix) : NULL;
        mat_free(resultMatrix);
        mat_free(rightMatrix);
        resultMatrix = tempMatrix;
        while (isspace(*expr)) expr++;
    }

    return resultMatrix;
}
 
/*************************************************************
 * Function:    parse_mat_expr
 * Input:       void — reads from the global cursor expr
 * Output:      Matrix* — result of matrix addition/subtraction chain, or NULL on error
 * Description: Handles left-associative matrix '+' and '-' operators at the
 *              lowest matrix precedence by repeatedly calling parse_mat_term().
 *              Frees intermediate matrices and returns NULL if any operand
 *              or operation fails.
 **************************************************************/
Matrix *parse_mat_expr()
{
    Matrix *resultMatrix;
    Matrix *rightMatrix;
    Matrix *tempMatrix;
    char    operatorChar;
 
    resultMatrix = parse_mat_term();
    rightMatrix  = NULL;
    tempMatrix   = NULL;
    operatorChar = 0;
 
    while (isspace(*expr)) expr++;

    while (*expr == '+' || *expr == '-')
    {
        operatorChar = *expr++;
        rightMatrix  = parse_mat_term();
        tempMatrix   = NULL;
        if (resultMatrix && rightMatrix)
            tempMatrix = mat_sum_units(resultMatrix, rightMatrix, operatorChar);
        mat_free(resultMatrix);
        mat_free(rightMatrix);
        resultMatrix = tempMatrix;
        while (isspace(*expr)) expr++;
    }

    return resultMatrix;
}
 
/*************************************************************
 * Function:    is_vector_to_scalar
 * Input:       name (const char*) — function name to look up
 * Output:      int — 1 if the function takes a $matrix variable but
 *              returns a single number, 0 otherwise
 * Description: Used by is_matrix_context to tell apart functions that
 *              merely read a matrix from those that produce one.
 **************************************************************/
static int is_vector_to_scalar(const char *name)
{
    static const char *const names[] = {
        "vsum", "vmean", "vmedian", "vstd", "vvar", "vmin", "vmax",
        "vnorm", "vlen", "interp", "entropy"
    };
    size_t nameIdx;

    for (nameIdx = 0; nameIdx < sizeof(names) / sizeof(names[0]); nameIdx++)
        if (strcmp(name, names[nameIdx]) == 0) return 1;
    return 0;
}

/*************************************************************
 * Function:    is_matrix_context
 * Input:       s (const char*) — the expression string to scan
 * Output:      int — 1 if the expression involves matrix operands, 0 otherwise
 * Description: Scans the expression string for indicators that the expression
 *              involves matrices: a '[' literal (but not a [unit]), a $name that resolves to a
 *              known matrix variable, or a matrix function keyword
 *              (transpose, inv, scale).
 *              Arguments of vector -> scalar functions are skipped, because
 *              vsum($v) mentions a matrix but its answer is a plain number.
 *              Used by the REPL to decide whether to invoke the matrix or scalar
 *              parser.
 **************************************************************/
int is_matrix_context(const char *s)
{
    char varName[32] = {};
    char keyword[16] = {};
    int  charIdx = 0;
    const char *lineStart = s;
 
    while (*s)
    {
        if (*s == '[')
        {
            if (!unit_bracket_here(lineStart, s)) return 1;

            /* A unit: step over it, so its letters are not read as names. */
            while (*s && *s != ']') s++;
            if (*s) s++;
            continue;
        }
        if (*s == '$')
        {
            s++;
            charIdx = 0;
            memset(varName, 0, sizeof(varName));
            while (isalnum(*s) || *s == '_') varName[charIdx++] = *s++;
            if (is_mat_var(varName)) return 1;
            continue;
        }
        if (isalpha(*s))
        {
            charIdx = 0;
            memset(keyword, 0, sizeof(keyword));
            while (isalpha(*s) && charIdx < 15) keyword[charIdx++] = *s++;
            if (strcmp(keyword, "transpose") == 0) return 1;
            if (strcmp(keyword, "inv")       == 0) return 1;
            if (strcmp(keyword, "scale")     == 0) return 1;
            if (strcmp(keyword, "linspace")  == 0) return 1;
            if (strcmp(keyword, "zeros")     == 0) return 1;
            if (strcmp(keyword, "ones")      == 0) return 1;
            if (strcmp(keyword, "eig")       == 0) return 1;
            if (strcmp(keyword, "eigvec")    == 0) return 1;
            if (strcmp(keyword, "vtop")      == 0) return 1;

            /* vsum($v) and friends: step over the whole argument list, or
               the $v inside sends the line to the matrix parser, which has
               never heard of vsum and says so. */
            if (is_vector_to_scalar(keyword))
            {
                int depth = 0;

                while (isspace(*s)) s++;
                if (*s != '(') continue;
                do
                {
                    if (*s == '(') depth++;
                    if (*s == ')') depth--;
                    s++;
                } while (*s && depth > 0);
            }
            continue;
        }
        s++;
    }

    return 0;
}
 
/*************************************************************
 * Function:    parse_q_comparison
 * Input:       void — reads from the global cursor expr
 * Output:      Quantity — 1.0 if the comparison is true, 0.0 if false,
 *              or the numeric result if no comparison operator is present
 * Description: Handles all six comparison operators (==, !=, <, >, <=, >=)
 *              at the lowest precedence level, above parse_expression.
 *              Two-character operators are checked before single-character ones
 *              to prevent '<' consuming the first character of '<='.
 *              Floating-point equality uses an epsilon of 1e-9; with units
 *              that is relative, so 1[nm] and 2[nm] stay different.
 *              This is the top-level entry point for all scalar parsing.
 **************************************************************/
Quantity parse_q_comparison()
{
    Quantity left = parse_q_expression();
    Quantity right;
    double   result;
    double   rightOperand;
    double   epsilon;
    int      operatorCode = 0;
 
    while (isspace(*expr)) expr++;

    while (1)
    {
        operatorCode = 0;
        if      (expr[0] == '=' && expr[1] == '=') { operatorCode = 1; expr += 2; }
        else if (expr[0] == '!' && expr[1] == '=') { operatorCode = 2; expr += 2; }
        else if (expr[0] == '<' && expr[1] == '=') { operatorCode = 3; expr += 2; }
        else if (expr[0] == '>' && expr[1] == '=') { operatorCode = 4; expr += 2; }
        else if (expr[0] == '<')                   { operatorCode = 5; expr += 1; }
        else if (expr[0] == '>')                   { operatorCode = 6; expr += 1; }
        else break;
 
        /* Put both sides in the same unit, or refuse to compare them. */
        right        = quantity_match(parse_q_expression(), &left, "compare");
        result       = left.value;
        rightOperand = right.value;
        epsilon      = unit_is_plain(&left.unit) ? 1e-9
                     : 1e-9 * fmax(fabs(result), fabs(rightOperand)) + 1e-300;

        switch (operatorCode)
        {
            case 1: result = (fabs(result - rightOperand) <  epsilon)                        ? 1.0 : 0.0; break; /* == */
            case 2: result = (fabs(result - rightOperand) >= epsilon)                        ? 1.0 : 0.0; break; /* != */
            case 3: result = (result < rightOperand || fabs(result - rightOperand) < epsilon) ? 1.0 : 0.0; break; /* <= */
            case 4: result = (result > rightOperand || fabs(result - rightOperand) < epsilon) ? 1.0 : 0.0; break; /* >= */
            case 5: result = (result < rightOperand)                                       ? 1.0 : 0.0; break; /* <  */
            case 6: result = (result > rightOperand)                                       ? 1.0 : 0.0; break; /* >  */
        }

        /* True and false have no unit. */
        left = quantity_plain(result);
        while (isspace(*expr)) expr++;
    }

    return left;
}

/*************************************************************
 * Function:    parse_comparison
 * Input:       void — reads from the global cursor expr
 * Output:      double — the value of the expression at expr
 * Description: For the commands, which work in plain numbers.  Settings with
 *              units have been converted long before they get here, so a unit
 *              turning up now is refused rather than quietly dropped.
 **************************************************************/
double parse_comparison()
{
    return quantity_need_plain(parse_q_comparison(), "This setting");
}

/*************************************************************
 * Function:    parse_quantity
 * Input:       cursor (const char**) — text to read; moved past what was used
 * Output:      Quantity — its value and unit.  Check unit_error.
 * Description: The scalar parser for code that has its own place in the text.
 **************************************************************/
Quantity parse_quantity(const char **cursor)
{
    Quantity result;

    expr    = *cursor;
    result  = parse_q_comparison();
    *cursor = expr;
    return result;
}

/*************************************************************
 * Function:    parse_to_unit
 * Input:       target (Unit*) — receives the unit wanted
 * Output:      int — 1 if the line ends in "to [unit]", 0 if it does not.
 *              Check unit_error.
 **************************************************************/
int parse_to_unit(Unit *target)
{
    while (isspace(*expr)) expr++;
    if (strncmp(expr, "to", 2) != 0 || isalnum(expr[2]) || expr[2] == '_') return 0;

    expr += 2;
    while (isspace(*expr)) expr++;
    if (*expr != '[')
    {
        unit_fail("What should I convert it to? Put the unit in brackets, like: to [m]");
        return 0;
    }
    expr = unit_read_bracket(expr, target);
    if (unit_error) return 0;

    /* It converts the whole line, so nothing may come after it. */
    while (isspace(*expr)) expr++;
    if (*expr) unit_fail("\"to\" has to come last on the line. Put the rest of the sum before it.");
    return !unit_error;
}

/*************************************************************
 * Function:    parse_scalar_line
 * Input:       text (const char*) — a scalar expression, perhaps with "to [unit]"
 * Output:      Quantity — the answer.  Check unit_error before using it.
 **************************************************************/
static Quantity parse_scalar_line(const char *text)
{
    Quantity result;
    Unit     target;

    expr   = text;
    result = parse_q_comparison();
    if (!unit_error && parse_to_unit(&target)) result = quantity_to(result, &target);
    return result;
}

/*************************************************************
 * Function:    parse_matrix_line
 * Input:       text (const char*) — a matrix expression, perhaps with "to [unit]"
 * Output:      Matrix* — caller-owned answer, or NULL if it failed or was refused
 **************************************************************/
static Matrix *parse_matrix_line(const char *text)
{
    Matrix  *result;
    Quantity element;
    Unit     target;
    int      elemIdx;

    expr   = text;
    result = parse_mat_expr();

    /* Convert element by element; the first refusal stops the lot. */
    if (result && !unit_error && parse_to_unit(&target))
    {
        for (elemIdx = 0; elemIdx < result->rows * result->cols && !unit_error; elemIdx++)
        {
            element = quantity_to(quantity_of(result->data[elemIdx], &result->unit), &target);
            result->data[elemIdx] = element.value;
        }
        result->unit = target;
    }
    if (unit_error) { mat_free(result); return NULL; }
    return result;
}
 
/*************************************************************
 * Function:    parse_named_param
 * Input:       inputStr (const char*) — the full args string to search
 *              key      (const char*) — the parameter name to find (e.g. "f")
 *              outValue (double*)     — receives the parsed numeric value
 *              found    (int*)        — set to 1 if the key was found
 * Output:      const char* — pointer past the consumed value, or inputStr if not found
 * Description: Scans inputStr token by token for a match of the form KEY=<expr>.
 *              When found, the scalar expression following '=' is evaluated via
 *              parse_comparison() and the result written to *outValue.
 *              Parameter values may be any valid scalar expression.
 **************************************************************/
const char *parse_named_param(const char *inputStr, const char *key,
                               double *outValue, int *found)
{
    size_t      keyLen = strlen(key);
    const char *scanPtr = inputStr;;
 
    while (*scanPtr)
    {
        while (*scanPtr && isspace(*scanPtr)) scanPtr++;

        if (strncmp(scanPtr, key, keyLen) == 0 && scanPtr[keyLen] == '=')
        {
            expr     = scanPtr + keyLen + 1;
            *outValue = parse_comparison();
            *found   = 1;
            return expr;
        }

        while (*scanPtr && !isspace(*scanPtr)) scanPtr++;
    }

    return inputStr;
}
 
/*************************************************************
 * Function:    parse_named_string_param
 * Input:       inputStr  (const char*) — the full args string to search
 *              key       (const char*) — the parameter name to find (e.g. "solve")
 *              outBuffer (char*)       — receives the parsed string value
 *              bufferLen (int)         — maximum characters to write including '\0'
 * Output:      int — 1 if the key was found and outBuffer was filled, 0 otherwise
 * Description: Scans inputStr token by token for a match of the form KEY=<word>.
 *              When found, copies the word following '=' into outBuffer up to
 *              bufferLen-1 characters and null-terminates it.
 *              Used for non-numeric parameters such as solve=, type=, and units=.
 **************************************************************/
int parse_named_string_param(const char *inputStr, const char *key,
                              char *outBuffer, int bufferLen)
{
    size_t      keyLen = strlen(key);
    const char *scanPtr = inputStr;
    int         charIdx = 0;
 
    while (*scanPtr)
    {
        while (*scanPtr && isspace(*scanPtr)) scanPtr++;
        if (strncmp(scanPtr, key, keyLen) == 0 && scanPtr[keyLen] == '=')
        {
            scanPtr += keyLen + 1;
            charIdx  = 0;
            while (*scanPtr && !isspace(*scanPtr) && charIdx < bufferLen - 1)
                outBuffer[charIdx++] = *scanPtr++;
            outBuffer[charIdx] = '\0';
            return 1;
        }
        while (*scanPtr && !isspace(*scanPtr)) scanPtr++;
    }

    return 0;
}
 
/*************************************************************
 * Function:    args_have_us_units
 * Input:       args (const char*) — the full args string to search
 * Output:      int — 1 if the token "units=us" is present, 0 otherwise
 * Description: Scans args token by token for the literal string "units=us".
 *              Used by physics command handlers to select US customary unit
 *              constants and labels instead of SI defaults.
 **************************************************************/
int args_have_us_units(const char *args)
{
    const char *scanPtr = args;
 
    while (*scanPtr)
    {
        while (*scanPtr && isspace(*scanPtr)) scanPtr++;
        if (strncmp(scanPtr, "units=us", 8) == 0) return 1;
        while (*scanPtr && !isspace(*scanPtr)) scanPtr++;
    }

    return 0;
}
    
/*************************************************************
 * Function:    print_help
 * Input:       void
 * Output:      void — help text is printed to stdout
 * Description: Prints the complete command reference for the math shell,
 *              covering scalar and matrix operators, all physics commands,
 *              and shell meta-commands.  Called when the user types '?'.
 **************************************************************/
void print_help()
{
    printf(
        "\n"
        "  Math Shell — command reference\n"
        "  ─────────────────────────────────────────────────────\n"
        "  Scalar operators\n"
        "    +  -  *  /           arithmetic\n"
        "    ( )                  grouping\n"
        "    -x                   unary negation\n"
        "\n"
        "  Scalar functions\n"
        "    sin(x)  cos(x)  tan(x)              trig\n"
        "    asin(x) acos(x) atan(x)             inverse trig\n"
        "    atan2(y,x)                          4-quadrant arctangent\n"
        "    sinh(x) cosh(x) tanh(x)             hyperbolic\n"
        "    asinh(x) acosh(x) atanh(x)          inverse hyperbolic\n"
        "    deg(x)  rad(x)                      radians<->degrees\n"
        "    sqrt(x) cbrt(x) abs(x)              roots / absolute value\n"
        "    pow(x,y) hypot(x,y)                 power / hypotenuse\n"
        "    log(x)  log10(x) log2(x)            logarithms\n"
        "    log1p(x) expm1(x)                   accurate near zero\n"
        "    exp(x)                              exponential\n"
        "    floor(x) ceil(x) round(x) trunc(x)  rounding\n"
        "    mod(x,y)                            remainder (fmod)\n"
        "    sign(x)                             -1 / 0 / +1\n"
        "    min(x,y) max(x,y)                   smaller / larger\n"
        "    clamp(x,lo,hi)                      constrain to range\n"
        "    db(x)   dbp(x)                      amplitude / power dB\n"
        "\n"
        "  Vector -> scalar functions  (argument must be a $matrix var)\n"
        "    vsum($v)   vmean($v)   vmedian($v)  stats\n"
        "    vstd($v)   vvar($v)                 std dev / variance\n"
        "    vmin($v)   vmax($v)   vnorm($v)     min / max / L2 norm\n"
        "    vlen($v)                            element count\n"
        "    entropy($v)                         spread of the total, in nats\n"
        "                                        exp(entropy($v)) = effective count\n"
        "    interp($xv,$yv,x)                   linear interpolation\n"
        "\n"
        "  Vector -> matrix functions\n"
        "    vtop($v, n)       n largest values, biggest first\n"
        "                      column 1 = value, column 2 = position (from 1)\n"
        "\n"
        "  Vector generators  (produce a column-vector matrix variable)\n"
        "    linspace(a,b,n)   n values from a to b  (use with $v=...)\n"
        "    zeros(n)          n zeros\n"
        "    ones(n)           n ones\n"
        "\n"
        "  Scalar variables\n"
        "    $name = expr         assign\n"
        "    $name                use in an expression\n"
        "\n"
        "  Units\n"
        "    10[ft] + 2[m]        a unit goes in brackets after a number\n"
        "    $d = 50[mm]          variables keep theirs\n"
        "    $d to [in]           convert the answer (always last on the line)\n"
        "    sin(30[deg])         angles can have one too\n"
        "    [1 2; 3 4][m]        one unit for a whole matrix\n"
        "    darcy D=50[mm] ...   settings are converted for you\n"
        "    units                list every unit, with examples such as km/hr\n"
        "    units speed          list one kind (length, force, speed ...)\n"
        "\n"
        "  Digits\n"
        "    digits 10            how many digits to show (10 to start with)\n"
        "    digits 50            above 15, work every formula out that far;\n"
        "                         any size will do, but more digits take longer\n"
        "    digits               show the setting\n"
        "                         Commands such as darcy always work to 15.\n"
        "\n"
        "  Matrix literals\n"
        "    [1 2 3; 4 5 6]       2x3 matrix  (';' separates rows)\n"
        "    [1, 2; 3, 4]         commas optional\n"
        "\n"
        "  Matrix operators\n"
        "    $A + $B              element-wise addition\n"
        "    $A - $B              element-wise subtraction\n"
        "    $A * $B              matrix multiplication\n"
        "\n"
        "  Matrix functions\n"
        "    transpose($A)        transpose\n"
        "    inv($A)              inverse  (square only)\n"
        "    scale($A, k)         multiply every element by k\n"
        "    det($A)              determinant  (printed as scalar)\n"
        "    eig($A)              eigenvalues, smallest first  (symmetric only)\n"
        "    eigvec($A)           eigenvectors, column k goes with eig row k\n"
        "\n"
        "  ── Hydraulics ────────────────────────────────────────\n"
        "  Manning's Equation\n"
        "    manning n=<> R=<> S=<> [A=<>] [D=<>] [units=si|us]\n"
        "    manning ?            roughness coefficient table\n"
        "    -> stores $manning_V, $manning_Q, $manning_Fr\n"
        "\n"
        "  ── Fluid Mechanics ───────────────────────────────────\n"
        "  Reynolds Number\n"
        "    reynolds V=<> D=<> nu=<>\n"
        "    reynolds V=<> D=<> rho=<> mu=<>\n"
        "    -> stores $Re\n"
        "\n"
        "  Darcy-Weisbach (pipe head loss)\n"
        "    darcy f=<> L=<> D=<> V=<> [units=si|us]\n"
        "    -> stores $darcy_hf, $darcy_dP_rho\n"
        "\n"
        "  Navier-Stokes (lid-driven cavity, 2D, steady)\n"
        "    navier Re=<> [N=<grid>] [tol=<>] [maxit=<>]\n"
        "    navier V=<> D=<> nu=<>   (Re from reynolds; or no args to use $Re)\n"
        "    navier ?             full usage\n"
        "    -> stores $navier_psimin, $navier_xc, $navier_yc, $navier_err\n"
        "    -> centrelines $navier_y/$navier_u, $navier_x/$navier_v\n"
        "    -> fields $navier_psi, $navier_w, $navier_ufield, $navier_vfield\n"
        "\n"
        "  Channel flow past a cylinder (2D, DFG benchmark defaults)\n"
        "    channel [Re=<>] [U=<>] [nu=<>] [rho=<>] [L=<> H=<>]\n"
        "            [cx=<> cy=<> D=<>] [res=<>] [t=<>] [tol=<>]\n"
        "    channel ?            full usage\n"
        "    -> stores $channel_cd, $channel_cl, $channel_dp, $channel_st\n"
        "    -> history $channel_tv/$channel_cdv/$channel_clv\n"
        "    -> fields $channel_ufield, $channel_vfield, $channel_pfield, $channel_wfield\n"
        "\n"
        "  Two slits against one  (fluid particles vs wave optics; commas between settings)\n"
        "    slittest [Re_min=<>], [Re_max=<>], [Re_steps=<>],\n"
        "             [a=<>], [d=<>], [w=<>], [H=<>], [Ls=<>], [res=<>]\n"
        "    slittest ?           full usage\n"
        "    -> stores $slit_best, $slit_bestRe\n"
        "    -> per Re $slit_re, $slit_match2, $slit_match1, $slit_lambda\n"
        "    -> patterns $slit_ns2, $slit_ns1, $slit_wave2, $slit_wave1, $slit_y\n"
        "\n"
        "  Bernoulli's Equation\n"
        "    bernoulli P1=<> V1=<> z1=<> P2=<> V2=<> z2=<> [rho=<>] solve=<P1|V1|z1|P2|V2|z2>\n"
        "    -> stores $bern_P1/V1/z1/P2/V2/z2\n"
        "\n"
        "  Orifice Flow\n"
        "    orifice Cd=<> A=<> h=<> [units=si|us]\n"
        "    -> stores $orifice_Q, $orifice_V\n"
        "\n"
        "  ── Structural Mechanics ──────────────────────────────\n"
        "  Beam Deflection\n"
        "    beam type=ss|cant load=point|udl P=<>|w=<> L=<> E=<> I=<>\n"
        "    -> stores $beam_delta, $beam_Mmax, $beam_R\n"
        "\n"
        "  Axial Stress / Strain\n"
        "    stress F=<> A=<> [E=<>] [L=<>]\n"
        "    -> stores $stress_sigma, $stress_eps, $stress_delta\n"
        "\n"
        "  Mohr's Circle\n"
        "    mohrs sx=<> sy=<> txy=<>\n"
        "    -> stores $mohrs_s1, $mohrs_s2, $mohrs_tmax, $mohrs_theta\n"
        "\n"
        "  ── Thermodynamics ────────────────────────────────────\n"
        "  Ideal Gas Law  (PV = nRT)\n"
        "    idealgas P=<> V=<> n=<> T=<> [units=si|us] solve=<P|V|n|T>\n"
        "    -> stores $gas_P, $gas_V, $gas_n, $gas_T\n"
        "\n"
        "  Heat Conduction  (Fourier's Law)\n"
        "    heatcond k=<> A=<> L=<> T1=<> T2=<> [units=si|us]\n"
        "    heatcond solve=<k|A|L|T1|T2> Q=<> ...  (solve for any variable)\n"
        "    -> stores $heatcond_Q, $heatcond_q (flux), $heatcond_Rth\n"
        "\n"
        "  Specific Heat  (Q = mc * dT)\n"
        "    specheat m=<> c=<> dT=<>             (solves Q)\n"
        "    specheat solve=<Q|m|c|dT> ...        (solve for any variable)\n"
        "    -> stores $heat_Q, $heat_m, $heat_c, $heat_dT\n"
        "\n"
        "  ── Control Systems ───────────────────────────────────\n"
        "  PID Controller\n"
        "    pid step  Kp=<> Ki=<> Kd=<> sp=<> pv=<> dt=<>\n"
        "              [imin=<> imax=<>]  [omin=<> omax=<>]\n"
        "    -> stores $pid_out, $pid_error, $pid_integral, $pid_prev_err\n"
        "    Note: $pid_integral and $pid_prev_err persist across calls.\n"
        "\n"
        "    pid sim   Kp=<> Ki=<> Kd=<> sp=<> pv0=<> dt=<> n=<>\n"
        "              gain=<> tau=<>  [imin=<> imax=<>]  [omin=<> omax=<>]\n"
        "    -> simulates n steps; prints table; stores $pid_pv, $pid_out\n"
        "    Plant model: tau*dpv/dt = gain*u - pv  (Euler discretised)\n"
        "\n"
        "    pid tune  method=zn   Ku=<> Tu=<>         [type=P|PI|PID]\n"
        "    pid tune  method=znol K=<> L=<> tau=<>    [type=P|PI|PID]\n"
        "    pid tune  method=cc   K=<> L=<> tau=<>    [type=P|PI|PID]\n"
        "    -> stores $pid_Kp, $pid_Ki, $pid_Kd, $pid_Ti, $pid_Td\n"
        "    Methods: zn=Ziegler-Nichols ultimate-gain\n"
        "             znol=Ziegler-Nichols open-loop (reaction curve)\n"
        "             cc=Cohen-Coon\n"
        "\n"
        "    pid reset            zero $pid_integral and $pid_prev_err\n"
        "\n"
        "  Brushless DC Motor  (field-oriented control, speed + dq current loops)\n"
        "    bldc [R=<>] [L=<>] [Kt=<>] [P=<>] [J=<>] [B=<>] [Vdc=<>] [Imax=<>]\n"
        "         [rpm=<>] [load=<>] [tload=<>] [t=<>] [bwi=<>] [bws=<>]\n"
        "         [Kps=<>] [Kis=<>]\n"
        "    bldc ?               full usage\n"
        "    -> stores $bldc_rise, $bldc_over, $bldc_settle, $bldc_dip,\n"
        "              $bldc_recover, $bldc_ipeak, $bldc_eff, $bldc_rpm_max\n"
        "    -> traces $bldc_t, $bldc_speed, $bldc_id, $bldc_iq, $bldc_ia/ib/ic\n"
        "\n"
        "  Stepping Motor  (two-phase hybrid, open loop, full/half/micro steps)\n"
        "    stepper [R=<>] [L=<>] [hold=<>] [Irated=<>] [I=<>] [steps=<>] [J=<>]\n"
        "            [B=<>] [Vs=<>] [ms=<>] [move=<>] [rpm=<>] [accel=<>]\n"
        "            [profile=trap|scurve] [load=<>] [bwi=<>]\n"
        "    stepper ?            full usage\n"
        "    -> stores $step_ok, $step_missed, $step_err, $step_tsync, $step_angle,\n"
        "              $step_time, $step_ipeak, $step_tneed, $step_tavail, $step_res\n"
        "    -> traces $step_t, $step_cmd, $step_pos, $step_spd, $step_ia, $step_ib\n"
        "\n"
        "  Frequency Response  (Bode plot, stability margins; delay is exact)\n"
        "    bode system=pid    [gain=<>] [tau=<>] [delay=<>] [Kp=<>] [Ki=<>] [Kd=<>]\n"
        "    bode system=motor  [Kt=<>] [J=<>] [B=<>] [bwi=<>] [bws=<>] [Kp= Ki= Kd= delay=]\n"
        "    bode system=custom num=[..] den=[..]  [Kp= Ki= Kd= delay=]\n"
        "                       (highest power of s first: [1, 2, 3] = s^2 + 2s + 3)\n"
        "    bode ?               full usage\n"
        "    -> stores $bode_stable, $bode_gm, $bode_pm, $bode_fc, $bode_fpc,\n"
        "              $bode_dm, $bode_ms, $bode_bw, $bode_peak\n"
        "    -> traces $bode_f, $bode_mag, $bode_phase, $bode_re, $bode_im, $bode_cl\n"
        "\n"
        "  ── Chemistry ─────────────────────────────────────────\n"
        "  Chemistry graph tools  (math here, drawing in Mathrix)\n"
        "    chem smiles=<SMILES> [action=draw|rings|path|substructure|canonical|map]\n"
        "         [query=<SMILES>] [from=<atom>] [to=<atom>]\n"
        "    chem ?               full usage\n"
        "    -> stores $chem_natoms, $chem_nbonds, $chem_nrings, $chem_mode\n"
        "    -> drawing data $chem_info, $chem_bonds, $chem_xy, $chem_ring_bond\n"
        "    -> results $chem_path, $chem_match, $chem_rank, $chem_map\n"
        "\n"
        "  Chemistry lab graphics\n"
        "    titration [acid=strong|weak] [base=strong|weak] [Ca= Cb= Va= Ka= Kb= Vmax=]\n"
        "    kinetics  [order=0|1|2] [k= C0= tmax=]\n"
        "    reaction  [Ea= dH= catalyst=no|yes]\n"
        "    maxwell   [T= M=]\n"
        "    phase     [substance=water|co2]\n"
        "    electrochem [E0= n= T= logQmin= logQmax=]\n"
        "    spectrum  [kind=mass|ir|nmr] [peaks=1,2,3] [heights=10,20,30]\n"
        "    atomic    [Z=<>]\n"
        "    periodic  [property=electronegativity|atomic_number]\n"
        "\n"
        "  ── Quantum Mechanics ─────────────────────────────────\n"
        "  Schrodinger Equation  (1D bound states; settings separated by commas)\n"
        "    schrodinger V=<preset|formula in $x>, [xmin=<>], [xmax=<>], [n=<>]\n"
        "                [N=<grid>], [m=<>], [units=au|ev], [V0=<>], [a=<>], [k=<>]\n"
        "    presets: well harmonic finite barrier double\n"
        "    schrodinger ?        full usage\n"
        "    -> stores $schrod_E0, $schrod_n, $schrod_nbound, $schrod_err\n"
        "    -> $schrod_E (energies), $schrod_x/$schrod_V (grid, potential)\n"
        "    -> $schrod_psi, $schrod_prob (wavefunctions, psi^2)\n"
        "\n"
        "  ── Astrodynamics ─────────────────────────────────────\n"
        "  Asteroid Impact Screening  (two-body, Earth + Moon offset)\n"
        "    asteroid a=<AU> e=<> i=<deg> om=<deg> w=<deg> M=<deg> epoch=<JD>\n"
        "             [start=<JD>] [span=<days>] [step=<days>]\n"
        "             [sa= se= si= som= sw= sM=]  1-sigma of each element\n"
        "    -> elements as listed by JPL's Small-Body Database\n"
        "    -> stores $asteroid_dmin, $asteroid_tca, $asteroid_vrel,\n"
        "              $asteroid_bcap, $asteroid_hit (1 = impact),\n"
        "              $asteroid_prob (impact probability, 0..1)\n"
        "    -> distance curve in $asteroid_d (lunar distances), $asteroid_t (days)\n"
        "\n"
        "  N-Body Simulator  (Sun, planets, Moon, Pluto and an optional asteroid)\n"
        "    nbody [start=<date>] [years=<>]\n"
        "          [a=<AU> e=<> i=<deg> om=<deg> w=<deg> M=<deg> epoch=<JD>]\n"
        "          [body=<name>] [mass=<times>] [speed=<times>]   what-if change\n"
        "    nbody ?              full usage\n"
        "    -> stores $nbody_dmin, $nbody_dmin_ld, $nbody_tca_d, $nbody_vrel,\n"
        "              $nbody_hit, $nbody_crash, $nbody_shift_e, $nbody_err\n"
        "    -> orbits in $nbody_t (days), $nbody_x, $nbody_y, $nbody_z (AU)\n"
        "\n"
        "  ── Signal Processing ─────────────────────────────────\n"
        "  Load CSV data\n"
        "    load <file.csv> [col=<N>] [var=<name>]\n"
        "    -> reads column N (default 1) into $<name> (default $signal)\n"
        "    -> auto-detects comma/tab/space delimiter; skips header row\n"
        "\n"
        "  Fast Fourier Transform  (Cooley-Tukey radix-2)\n"
        "    fft  $vec  [var=<prefix>]\n"
        "    -> zero-pads to next power of two if needed\n"
        "    -> stores $<prefix>_re  $<prefix>_im\n"
        "               $<prefix>_mag  $<prefix>_phase\n"
        "    -> prefix defaults to \"fft\"\n"
        "\n"
        "  Inverse FFT\n"
        "    ifft $re_var $im_var  [var=<prefix>]\n"
        "    -> stores $<prefix>_out  (real part only)\n"
        "    -> prefix defaults to \"ifft\"\n"
        "\n"
        "  Typical workflow:\n"
        "    load samples.csv col=2\n"
        "    fft $signal\n"
        "    $peak = $fft_mag\n"
        "\n"        
        "  ── Shell Commands ────────────────────────────────────\n"
        "    ?                    show this help\n"
        "    units                list the units\n"
        "    vars                 list scalar variables\n"
        "    mats                 list matrix variables\n"
        "    exit                 quit\n"
        "\n"
        "  All parameter values accept full scalar expressions:\n"
        "    manning R=$r S=1/500 A=$w*$d\n"
        "    beam    L=6 E=200e9 I=8.33e-6 P=$load\n"
        "    pid sim Kp=$pid_Kp Ki=$pid_Ki Kd=$pid_Kd sp=100 pv0=0 dt=0.05 n=200 gain=1 tau=2\n"
        "  ─────────────────────────────────────────────────────\n"
        "\n"
    );
}
 
/*************************************************************
 * Function:    list_vars
 * Input:       void
 * Output:      void — variable listing is printed to stdout
 * Description: Iterates the scalar variable linked list and prints each
 *              variable name and value in a formatted table.
 *              Prints a message if no scalar variables have been defined.
 **************************************************************/
void list_vars()
{
    Variable *varNode = NULL;
 
    if (!vars) { 
        printf("  (no scalar variables defined)\n"); 
    } else if (long_active()) {
        long_list_vars();
    } else {
        printf("\n  Scalar variables:\n");

        for (varNode = vars; varNode; varNode = varNode->next)
        {
            char     text[UNIT_TEXT_LEN];
            Quantity q = quantity_of(varNode->value, &varNode->unit);

            printf("    $%-20s = %s\n", varNode->name, quantity_to_text(&q, text, sizeof(text)));
        }

        printf("\n");
    }
}
 
/*************************************************************
 * Function:    list_mat_vars
 * Input:       void
 * Output:      void — matrix variable listing is printed to stdout
 * Description: Iterates the matrix variable linked list and prints each
 *              variable name, dimensions, and contents using mat_print().
 *              Prints a message if no matrix variables have been defined.
 **************************************************************/
void list_mat_vars()
{
    MatVar *varNode;
 
    if (!mat_vars) {
        printf("  (no matrix variables defined)\n"); 
    } else if (long_active()) {
        long_list_mats();
    } else {
        printf("\n  Matrix variables:\n");
        for (varNode = mat_vars; varNode; varNode = varNode->next)
        {
            printf("    $%s  [%dx%d]\n", varNode->name,
                varNode->mat->rows, varNode->mat->cols);
            mat_print(varNode->mat, NULL);
        }

        printf("\n");
    }
}
 
/* ═══════════════════════════════════════════════════════════
   MAIN REPL
   ═══════════════════════════════════════════════════════════ */
 
/*************************************************************
 * Function:    main
 * Input:       void — commands are read from stdin
 * Output:      int  — returns 0 on normal exit
 * Description: Runs the read-eval-print loop for the math shell.
 *              Each input line is classified and dispatched to the appropriate
 *              handler: built-in commands, physics solvers, variable assignment,
 *              matrix expressions, or scalar expressions.
 *              Lines beginning with '#' are treated as comments and ignored.
 *              The loop exits when the user types "exit".
 **************************************************************/
int main()
{
    static char typedLine[UNITARGS_LINE_LEN];   /* room for a number with */
    static char inputLine[UNITARGS_LINE_LEN];   /* thousands of digits    */
    LongStore  *savedLong = NULL;
    const char *trimmedLine = NULL;
    const char *equalSign = NULL;
    char        varName[32] = {};
    char       *nameEnd = NULL;
    const char *rhsStart = NULL;
    Matrix     *parsedMatrix = NULL;
    Quantity    scalarVal;
    Quantity    savedX;
    char        answerText[UNIT_TEXT_LEN];
    const char *detStart = NULL;

    memset(varName, 0, sizeof(varName));
 
    printf("Math Shell (type '?' for help, 'exit' to quit)\n");
 
    while (printf("\x01< ") && fflush(stdout) == 0 &&
           fgets(typedLine, sizeof(typedLine), stdin) &&
           strncmp(typedLine, "exit", 4) != 0)
    {
        /* ── Units in a command's settings become the plain numbers it
              expects.  A refusal has already explained itself. ── */
        unit_error = 0;
        if (!unitargs_convert(typedLine, inputLine, sizeof(inputLine))) continue;

        /* ── Comments ── */
        trimmedLine = inputLine;
        while (isspace(*trimmedLine)) trimmedLine++;
        if (*trimmedLine == '#') continue;
 
        /* ── Built-in commands ── */
        if (inputLine[0] == '?')                           { print_help();                 continue; }
        if (strncmp(inputLine, "version",     7) == 0)     { printf("parse %s\n", PARSE_VERSION);
    continue;
}
        if (strncmp(inputLine, "units",       5)  == 0)    { units_list(inputLine + 5);    continue; }
        if (strncmp(inputLine, "vars",        4)  == 0)    { list_vars();                  continue; }
        if (strncmp(inputLine, "mats",        4)  == 0)    { list_mat_vars();              continue; }
 
        if (strncmp(inputLine, "digits",      6)  == 0)    { digits_command(inputLine + 6); continue; }
        if (strncmp(inputLine, "value",       5)  == 0)    { value_command(inputLine + 5); continue; }

        /* Above 15 digits, the commands below need a word of warning. */
        long_note_command(inputLine);
 
        /* ── Hydraulics ── */
        if (strncmp(inputLine, "manning",     7)  == 0)    { run_manning(inputLine + 7);   continue; }
 
        /* ── Fluid mechanics ── */
        if (strncmp(inputLine, "reynolds",    8)  == 0)    { run_reynolds(inputLine + 8);  continue; }
        if (strncmp(inputLine, "bernoulli",   9)  == 0)    { run_bernoulli(inputLine + 9); continue; }
        if (strncmp(inputLine, "orifice",     7)  == 0)    { run_orifice(inputLine + 7);   continue; }
        if (strncmp(inputLine, "darcy",       5)  == 0)    { run_darcy(inputLine + 5);     continue; }
        if (strncmp(inputLine, "navier",      6)  == 0)    { run_navier(inputLine + 6);    continue; }
        if (strncmp(inputLine, "channel",     7)  == 0)    { run_channel(inputLine + 7);   continue; }
        if (strncmp(inputLine, "slittest",    8)  == 0)    { run_slittest(inputLine + 8);  continue; }
 
        /* ── Structural mechanics ── */
        if (strncmp(inputLine, "stress",      6)  == 0)    { run_stress(inputLine + 6);    continue; }
        if (strncmp(inputLine, "mohrs",       5)  == 0)    { run_mohrs(inputLine + 5);     continue; }
        if (strncmp(inputLine, "beam",        4)  == 0)    { run_beam(inputLine + 4);      continue; }
 
        /* ── Thermodynamics ── */
        if (strncmp(inputLine, "specheat",    8)  == 0)     { run_specheat(inputLine + 8); continue; }
        if (strncmp(inputLine, "idealgas",    8)  == 0)    { run_idealgas(inputLine + 8);  continue; }
        if (strncmp(inputLine, "heatcond",    8)  == 0)     { run_heatcond(inputLine + 8); continue; }

        /* ── Control systems ── */
        if (strncmp(inputLine, "pid",         3)  == 0)    { run_pid(inputLine + 3);       continue; }
        if (strncmp(inputLine, "bldc",        4)  == 0)    { run_bldc(inputLine + 4);      continue; }
        if (strncmp(inputLine, "stepper",     7)  == 0)    { run_stepper(inputLine + 7);   continue; }
        if (strncmp(inputLine, "bode",        4)  == 0)    { run_bode(inputLine + 4);      continue; }

        /* ── Chemistry graph tools ── */
        if (strncmp(inputLine, "chem",        4)  == 0)    { run_chem(inputLine + 4);        continue; }
        if (strncmp(inputLine, "titration",   9)  == 0)    { run_titration(inputLine + 9);   continue; }
        if (strncmp(inputLine, "kinetics",    8)  == 0)    { run_kinetics(inputLine + 8);    continue; }
        if (strncmp(inputLine, "reaction",    8)  == 0)    { run_reaction(inputLine + 8);    continue; }
        if (strncmp(inputLine, "maxwell",     7)  == 0)    { run_maxwell(inputLine + 7);     continue; }
        if (strncmp(inputLine, "phase",       5)  == 0)    { run_phase(inputLine + 5);       continue; }
        if (strncmp(inputLine, "electrochem", 11) == 0)    { run_electrochem(inputLine + 11);continue; }
        if (strncmp(inputLine, "spectrum",    8)  == 0)    { run_spectrum(inputLine + 8);    continue; }
        if (strncmp(inputLine, "atomic",      6)  == 0)    { run_atomic(inputLine + 6);      continue; }
        if (strncmp(inputLine, "periodic",    8)  == 0)    { run_periodic(inputLine + 8);    continue; }

        /* ── Quantum mechanics ── */
        if (strncmp(inputLine, "schrodinger", 11) == 0)
        {
            /* It borrows $x and puts the number back; the unit, and any
               digits past a double, are on us. */
            savedLong = long_take("x");
            if (var_has_unit("x"))
            {
                savedX = get_var_quantity("x");
                run_schrodinger(inputLine + 11);
                set_var_quantity("x", savedX);
            }
            else run_schrodinger(inputLine + 11);
            long_give("x", savedLong);
            continue;
        }

        /* ── Astrodynamics ── */
        if (strncmp(inputLine, "asteroid",    8)  == 0)    { run_asteroid(inputLine + 8);  continue; }
        if (strncmp(inputLine, "nbody",       5)  == 0)    { run_nbody(inputLine + 5);     continue; }
 
        /* ── Signal / FFT ── */
        if (strncmp(inputLine, "load",        4)  == 0)    { run_load(inputLine + 4);      continue; }
        if (strncmp(inputLine, "ifft",        4)  == 0)    { run_ifft(inputLine + 4);      continue; }
        if (strncmp(inputLine, "fft",         3)  == 0)    { run_fft (inputLine + 3);      continue; } 
        if (strncmp(inputLine, "dump",        4)  == 0)    { run_dump(inputLine + 4);      continue; } 

        /* ── Everything from here on is a formula.  Above 15 digits the long
              parser takes it; otherwise the FPU does, at full speed. ── */
        if (long_active())                                 { long_line(inputLine);         continue; }

        /* ── Variable assignment: $name = rhs (but not $name == expr) ── */

        equalSign = strchr(inputLine, '=');

        if (inputLine[0] == '$' && equalSign &&
            equalSign[1] != '=' && equalSign[-1] != '!' &&
            equalSign[-1] != '<' && equalSign[-1] != '>')
        {
            memset(varName, 0, sizeof(varName));
            sscanf(inputLine + 1, "%31[^=]", varName);
            nameEnd = varName + strlen(varName) - 1;

            while (nameEnd >= varName && isspace(*nameEnd)) *nameEnd-- = '\0';
            rhsStart = equalSign + 1;

            if (is_matrix_context(rhsStart))
            {
                parsedMatrix = parse_matrix_line(rhsStart);
                if (parsedMatrix)
                {
                    set_mat_var(varName, parsedMatrix);
                    mat_print(parsedMatrix, varName);
                }
            }
            else
            {
                /* A refused calculation leaves the variable as it was. */
                scalarVal = parse_scalar_line(rhsStart);
                if (unit_error) continue;
                set_var_quantity(varName, scalarVal);
                printf("$%s = %s\n", varName,
                       quantity_to_text(&scalarVal, answerText, sizeof(answerText)));
            }
            continue;
        }
 
        /* ── det($A) — result is a scalar ── */
        detStart = inputLine;
        while (isspace(*detStart)) detStart++;
        if (strncmp(detStart, "det(", 4) == 0)
        {
            expr = detStart + 4;
            parsedMatrix = parse_mat_expr();
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;
            if (parsedMatrix)
            {
                Unit target;

                /* An n x n determinant is a sum of products of n elements. */
                scalarVal = quantity_pow(quantity_of(1.0, &parsedMatrix->unit), parsedMatrix->rows);
                if (!unit_error) scalarVal.value = mat_det(parsedMatrix);
                if (!unit_error && parse_to_unit(&target)) scalarVal = quantity_to(scalarVal, &target);
                if (!unit_error)
                    printf("%s\n", quantity_to_text(&scalarVal, answerText, sizeof(answerText)));
                mat_free(parsedMatrix);
            }
            continue;
        }
 
        /* ── Matrix or scalar expression ── */
        if (is_matrix_context(inputLine))
        {
            parsedMatrix = parse_matrix_line(inputLine);
            if (parsedMatrix) { mat_print(parsedMatrix, NULL); mat_free(parsedMatrix); }
        } else {
            scalarVal = parse_scalar_line(inputLine);
            if (!unit_error)
                printf("%s\n", quantity_to_text(&scalarVal, answerText, sizeof(answerText)));
        }
    }

    return 0;
}
