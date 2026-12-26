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

Variable   *vars = NULL;
const char *expr;
double parse_expression();
double parse_comparison();
 
/*************************************************************
 * Function:    set_var
 * Input:       name (const char*) — null-terminated variable name (max 31 chars)
 *              val  (double)      — value to assign to the variable
 * Output:      void
 * Description: Searches the scalar variable linked list for an existing entry
 *              matching name and updates its value if found.
 *              If not found, allocates a new node and prepends it to the list.
 **************************************************************/
void set_var(const char *name, double val)
{
    Variable *varNode;
    Variable *newVar;
 
    for (varNode = vars; varNode; varNode = varNode->next)
    {
        if (strcmp(varNode->name, name) == 0)
        {
            varNode->value = val;
            return;
        }
    }
    newVar           = malloc(sizeof(Variable));
    strncpy(newVar->name, name, 31);
    newVar->name[31] = '\0';
    newVar->value    = val;
    newVar->next     = vars;
    vars             = newVar;
}
 
/*************************************************************
 * Function:    get_var
 * Input:       name (const char*) — null-terminated variable name to look up
 * Output:      double — the stored value, or 0 if the variable is not found
 * Description: Performs a linear search through the scalar variable list.
 *              Prints a warning message and returns 0 if the name is not found,
 *              allowing callers to proceed without crashing on unknown variables.
 **************************************************************/
double get_var(const char *name)
{
    Variable *varNode;
 
    for (varNode = vars; varNode; varNode = varNode->next)
        if (strcmp(varNode->name, name) == 0) return varNode->value;
    printf("Unknown variable: %s\n", name);

    return 0;
}
 
/*************************************************************
 * Function:    parse_factor
 * Input:       void — reads from the global cursor expr
 * Output:      double — the value of the highest-precedence operand at expr
 * Description: Handles the highest-precedence scalar operands: parenthesised
 *              sub-expressions, variable references ($name), built-in function
 *              calls (sin, cos, tan, sqrt, abs, log, exp), unary sign operators,
 *              and numeric literals.  Advances expr past all consumed characters.
 **************************************************************/
double parse_factor()
{
    char   name[32];
    char   funcName[32];   /* enlarged: longest new name is "vmedian" */
    int    charIdx;
    double argValue;
    double arg2, arg3;
    char  *parseEnd;
    double result;
    Matrix *mv;
 
    while (isspace(*expr)) expr++;
 
    if (*expr == '(')
    {
        expr++;
        result = parse_comparison();
        if (*expr == ')') expr++;
        return result;
    }
 
    if (*expr == '$')
    {
        expr++;
        charIdx = 0;
        memset(name, 0, sizeof(name));
        while (isalnum(*expr) || *expr == '_') name[charIdx++] = *expr++;
        return get_var(name);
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
        /* These read their own '(' arg1 , arg2 ')' to avoid parse_factor()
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
            argValue = parse_comparison();
            while (isspace(*expr)) expr++;
            if (*expr == ',') expr++;
            arg2 = parse_comparison();
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;

            if (strcmp(funcName, "atan2") == 0) return atan2(argValue, arg2);
            if (strcmp(funcName, "pow")   == 0) return pow(argValue, arg2);
            if (strcmp(funcName, "mod")   == 0) return fmod(argValue, arg2);
            if (strcmp(funcName, "min")   == 0) return (argValue < arg2) ? argValue : arg2;
            if (strcmp(funcName, "max")   == 0) return (argValue > arg2) ? argValue : arg2;
            if (strcmp(funcName, "hypot") == 0) return hypot(argValue, arg2);
        }

        /* ── three-argument scalar functions ── */
        if (strcmp(funcName, "clamp") == 0)
        {
            while (isspace(*expr)) expr++;
            if (*expr == '(') expr++;
            argValue = parse_comparison();
            while (isspace(*expr)) expr++;
            if (*expr == ',') expr++;
            arg2 = parse_comparison();
            while (isspace(*expr)) expr++;
            if (*expr == ',') expr++;
            arg3 = parse_comparison();
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;
            if (argValue < arg2) return arg2;
            if (argValue > arg3) return arg3;
            return argValue;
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
            if (!mv) { printf("%s: unknown matrix variable $%s\n", funcName, name); return 0.0; }

            if (strcmp(funcName, "vsum")    == 0) return vf_sum(mv);
            if (strcmp(funcName, "vmean")   == 0) return vf_mean(mv);
            if (strcmp(funcName, "vmedian") == 0) return vf_median(mv);
            if (strcmp(funcName, "vstd")    == 0) return vf_std(mv);
            if (strcmp(funcName, "vvar")    == 0) return vf_var(mv);
            if (strcmp(funcName, "vmin")    == 0) return vf_min(mv);
            if (strcmp(funcName, "vmax")    == 0) return vf_max(mv);
            if (strcmp(funcName, "vnorm")   == 0) return vf_norm(mv);
            if (strcmp(funcName, "vlen")    == 0) return (double)(mv->rows * mv->cols);
            if (strcmp(funcName, "entropy") == 0) return vf_entropy(mv);
        }

        /* ── interp($xv, $yv, x) ── */
        if (strcmp(funcName, "interp") == 0)
        {
            char name2[32];
            Matrix *xv, *yv;
            double  xq;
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
            xq = parse_comparison();
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;

            xv = get_mat_var(name);
            yv = get_mat_var(name2);
            if (!xv || !yv) { printf("interp: unknown variable\n"); return 0.0; }
            return vf_interp(xv, yv, xq);
        }

        /* ── single-argument functions (original + new) ── */
        /* parse_factor() naturally consumes the parenthesised argument */
        argValue = parse_factor();

        /* original */
        if (strcmp(funcName, "sin")   == 0) return sin(argValue);
        if (strcmp(funcName, "cos")   == 0) return cos(argValue);
        if (strcmp(funcName, "tan")   == 0) return tan(argValue);
        if (strcmp(funcName, "sqrt")  == 0) return sqrt(argValue);
        if (strcmp(funcName, "abs")   == 0) return fabs(argValue);
        if (strcmp(funcName, "log")   == 0) return log(argValue);
        if (strcmp(funcName, "log10") == 0) return log10(argValue);
        if (strcmp(funcName, "exp")   == 0) return exp(argValue);
        if (strcmp(funcName, "floor") == 0) return floor(argValue);
        if (strcmp(funcName, "ceil")  == 0) return ceil(argValue);

        /* inverse trig */
        if (strcmp(funcName, "asin")  == 0) return asin(argValue);
        if (strcmp(funcName, "acos")  == 0) return acos(argValue);
        if (strcmp(funcName, "atan")  == 0) return atan(argValue);

        /* hyperbolic */
        if (strcmp(funcName, "sinh")  == 0) return sinh(argValue);
        if (strcmp(funcName, "cosh")  == 0) return cosh(argValue);
        if (strcmp(funcName, "tanh")  == 0) return tanh(argValue);

        /* inverse hyperbolic */
        if (strcmp(funcName, "asinh") == 0) return asinh(argValue);
        if (strcmp(funcName, "acosh") == 0) return acosh(argValue);
        if (strcmp(funcName, "atanh") == 0) return atanh(argValue);

        /* angle conversion */
        if (strcmp(funcName, "deg")   == 0) return argValue * (180.0 / M_PI);
        if (strcmp(funcName, "rad")   == 0) return argValue * (M_PI  / 180.0);

        /* rounding */
        if (strcmp(funcName, "round") == 0) return round(argValue);
        if (strcmp(funcName, "trunc") == 0) return trunc(argValue);

        /* sign / roots */
        if (strcmp(funcName, "sign")  == 0) return (argValue > 0.0) - (argValue < 0.0);
        if (strcmp(funcName, "cbrt")  == 0) return cbrt(argValue);

        /* logarithms */
        if (strcmp(funcName, "log2")  == 0) return log2(argValue);
        if (strcmp(funcName, "log1p") == 0) return log1p(argValue);
        if (strcmp(funcName, "expm1") == 0) return expm1(argValue);

        /* engineering dB */
        if (strcmp(funcName, "db")    == 0) return 20.0 * log10(fabs(argValue));
        if (strcmp(funcName, "dbp")   == 0) return 10.0 * log10(fabs(argValue));

        printf("Unknown function: %s\n", funcName);
        return 0;
    }
 
    if (*expr == '-') { expr++; return -parse_factor(); }
    if (*expr == '+') { expr++; return  parse_factor(); }
 
    result = strtod(expr, &parseEnd);
    expr   = parseEnd;

    return result;
}
 
/*************************************************************
 * Function:    parse_power
 * Input:       void — reads from the global cursor expr
 * Output:      double — the value of a base^exponent expression at expr
 * Description: Handles the right-associative '^' exponentiation operator at
 *              higher precedence than '*' and '/'.  Calls parse_factor() for
 *              the base, then recurses into itself for the exponent so that
 *              2^3^2 evaluates as 2^(3^2) = 512, matching math convention.
 *              Advances expr past all consumed characters.
 **************************************************************/
double parse_power()
{
    double base = parse_factor();
    while (isspace(*expr)) expr++;
    if (*expr == '^')
    {
        expr++;
        double exp = parse_power();   /* right-associative: recurse */
        return pow(base, exp);
    }
    return base;
}

/*************************************************************
 * Function:    parse_term
 * Input:       void — reads from the global cursor expr
 * Output:      double — the value of the multiplicative sub-expression at expr
 * Description: Handles left-associative '*' and '/' operators at medium
 *              precedence by repeatedly calling parse_power() for each operand.
 *              Advances expr past all consumed characters.
 **************************************************************/
double parse_term()
{
    double result;
    char   operatorChar;
    double rightOperand;
 
    result = parse_power();
    while (isspace(*expr)) expr++;
    while (*expr == '*' || *expr == '/')
    {
        operatorChar = *expr++;
        rightOperand = parse_power();
        result = (operatorChar == '*') ? result * rightOperand
                                       : result / rightOperand;
        while (isspace(*expr)) expr++;
    }

    return result;
}
 
/*************************************************************
 * Function:    parse_expression
 * Input:       void — reads from the global cursor expr
 * Output:      double — the value of the additive sub-expression at expr
 * Description: Handles left-associative '+' and '-' operators at the lowest
 *              arithmetic precedence by repeatedly calling parse_term() for
 *              each operand.  Advances expr past all consumed characters.
 **************************************************************/
double parse_expression()
{
    double result;
    char   operatorChar;
    double rightOperand;
 
    result = parse_term();
    while (isspace(*expr)) expr++;
    while (*expr == '+' || *expr == '-')
    {
        operatorChar = *expr++;
        rightOperand = parse_term();
        result = (operatorChar == '+') ? result + rightOperand
                                       : result - rightOperand;
        while (isspace(*expr)) expr++;
    }

    return result;
}
 
/* ═══════════════════════════════════════════════════════════
   MATRIX EXPRESSION PARSER
   ═══════════════════════════════════════════════════════════ */
 
Matrix *parse_mat_expr();
 
/*************************************************************
 * Function:    parse_mat_primary
 * Input:       void — reads from the global cursor expr
 * Output:      Matrix* — a newly allocated matrix, or NULL on parse error
 * Description: Handles the highest-precedence matrix operands: bracket literals
 *              ([r0c0 r0c1; r1c0 r1c1]), parenthesised sub-expressions, matrix
 *              variable references ($name), and named matrix functions
 *              (transpose, inv, scale).  Returns a caller-owned Matrix* on
 *              success or NULL on any parse or dimension error.
 **************************************************************/
Matrix *parse_mat_primary()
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
    double      scaleValue;
 
    totalElems  = 0;
    rowCount    = 0;
    colsPerRow  = -1;
    colsThisRow = 0;
    charIdx     = 0;
    scaleValue  = 0;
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
            mat_free(argMatrix);
            return resultMatrix;
        }
 
        if (strcmp(funcName, "scale") == 0)
        {
            argMatrix = parse_mat_expr();
            while (isspace(*expr)) expr++;
            if (*expr == ',') expr++;
            scaleValue   = parse_expression();
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;
            if (!argMatrix) return NULL;
            resultMatrix = mat_scale(argMatrix, scaleValue);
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
            topCount = parse_expression();
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;
            if (!argMatrix) return NULL;

            /* vf_top prints its own error and returns NULL if unhappy. */
            resultMatrix = vf_top(argMatrix, topCount);
            mat_free(argMatrix);
            return resultMatrix;
        }

        /* ── vector generators ── */
        if (strcmp(funcName, "linspace") == 0)
        {
            double lsA, lsB;
            int    lsN;
            lsA = parse_expression();
            while (isspace(*expr)) expr++;
            if (*expr == ',') expr++;
            lsB = parse_expression();
            while (isspace(*expr)) expr++;
            if (*expr == ',') expr++;
            lsN = (int)parse_expression();
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;
            return vf_linspace(lsA, lsB, lsN);
        }

        if (strcmp(funcName, "zeros") == 0)
        {
            int zN = (int)parse_expression();
            while (isspace(*expr)) expr++;
            if (*expr == ')') expr++;
            return vf_zeros(zN);
        }

        if (strcmp(funcName, "ones") == 0)
        {
            int oN = (int)parse_expression();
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
        tempMatrix   = (resultMatrix && rightMatrix) ? mat_mul(resultMatrix, rightMatrix) : NULL;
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
            tempMatrix = (operatorChar == '+') ? mat_add(resultMatrix, rightMatrix)
                                               : mat_sub(resultMatrix, rightMatrix);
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
 *              involves matrices: a '[' literal, a $name that resolves to a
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
 
    while (*s)
    {
        if (*s == '[') return 1;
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
 * Function:    parse_comparison
 * Input:       void — reads from the global cursor expr
 * Output:      double — 1.0 if the comparison is true, 0.0 if false,
 *              or the numeric result if no comparison operator is present
 * Description: Handles all six comparison operators (==, !=, <, >, <=, >=)
 *              at the lowest precedence level, above parse_expression.
 *              Two-character operators are checked before single-character ones
 *              to prevent '<' consuming the first character of '<='.
 *              Floating-point equality uses an epsilon of 1e-9.
 *              This is the top-level entry point for all scalar parsing.
 **************************************************************/
double parse_comparison()
{
    double result = parse_expression();
    double rightOperand = 0;
    int    operatorCode = 0;
 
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
 
        rightOperand = parse_expression();

        switch (operatorCode)
        {
            case 1: result = (fabs(result - rightOperand) <  1e-9)                        ? 1.0 : 0.0; break; /* == */
            case 2: result = (fabs(result - rightOperand) >= 1e-9)                        ? 1.0 : 0.0; break; /* != */
            case 3: result = (result < rightOperand || fabs(result - rightOperand) < 1e-9) ? 1.0 : 0.0; break; /* <= */
            case 4: result = (result > rightOperand || fabs(result - rightOperand) < 1e-9) ? 1.0 : 0.0; break; /* >= */
            case 5: result = (result < rightOperand)                                       ? 1.0 : 0.0; break; /* <  */
            case 6: result = (result > rightOperand)                                       ? 1.0 : 0.0; break; /* >  */
        }

        while (isspace(*expr)) expr++;
    }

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
        "    heatcond k=<> A=<> dT=<> L=<> [units=si|us]\n"
        "    -> stores $cond_Q, $cond_flux, $cond_Rth\n"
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
    } else {
        printf("\n  Scalar variables:\n");

        for (varNode = vars; varNode; varNode = varNode->next)
            printf("    $%-20s = %g\n", varNode->name, varNode->value);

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
    char        inputLine[512] = {};
    const char *trimmedLine = NULL;
    const char *equalSign = NULL;
    char        varName[32] = {};
    char       *nameEnd = NULL;
    const char *rhsStart = NULL;
    Matrix     *parsedMatrix = NULL;
    double      scalarVal = 0;
    const char *detStart = NULL;

    memset(varName, 0, sizeof(varName));
 
    printf("Math Shell (type '?' for help, 'exit' to quit)\n");
 
    while (printf("\x01< ") && fflush(stdout) == 0 &&
           fgets(inputLine, sizeof(inputLine), stdin) &&
           strncmp(inputLine, "exit", 4) != 0)
    {
        /* ── Comments ── */
        trimmedLine = inputLine;
        while (isspace(*trimmedLine)) trimmedLine++;
        if (*trimmedLine == '#') continue;
 
        /* ── Built-in commands ── */
        if (inputLine[0] == '?')                           { print_help();                 continue; }
        if (strncmp(inputLine, "version",     7) == 0)     { printf("parse %s\n", PARSE_VERSION);
    continue;
}
        if (strncmp(inputLine, "vars",        4)  == 0)    { list_vars();                  continue; }
        if (strncmp(inputLine, "mats",        4)  == 0)    { list_mat_vars();              continue; }
 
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

        /* ── Quantum mechanics ── */
        if (strncmp(inputLine, "schrodinger", 11) == 0)    { run_schrodinger(inputLine + 11); continue; }

        /* ── Astrodynamics ── */
        if (strncmp(inputLine, "asteroid",    8)  == 0)    { run_asteroid(inputLine + 8);  continue; }
        if (strncmp(inputLine, "nbody",       5)  == 0)    { run_nbody(inputLine + 5);     continue; }
 
        /* ── Signal / FFT ── */
        if (strncmp(inputLine, "load",        4)  == 0)    { run_load(inputLine + 4);      continue; }
        if (strncmp(inputLine, "ifft",        4)  == 0)    { run_ifft(inputLine + 4);      continue; }
        if (strncmp(inputLine, "fft",         3)  == 0)    { run_fft (inputLine + 3);      continue; } 
        if (strncmp(inputLine, "dump",        4)  == 0)    { run_dump(inputLine + 4);      continue; } 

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
                expr = rhsStart;
                parsedMatrix = parse_mat_expr();
                if (parsedMatrix)
                {
                    set_mat_var(varName, parsedMatrix);
                    mat_print(parsedMatrix, varName);
                }
            }
            else
            {
                expr      = rhsStart;
                scalarVal = parse_comparison();
                set_var(varName, scalarVal);
                printf("$%s = %g\n", varName, scalarVal);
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
            if (parsedMatrix) { printf("%g\n", mat_det(parsedMatrix)); mat_free(parsedMatrix); }
            continue;
        }
 
        /* ── Matrix or scalar expression ── */
        if (is_matrix_context(inputLine))
        {
            expr = inputLine;
            parsedMatrix = parse_mat_expr();
            if (parsedMatrix) { mat_print(parsedMatrix, NULL); mat_free(parsedMatrix); }
        } else {
            expr = inputLine;
            printf("%g\n", parse_comparison());
        }
    }

    return 0;
}
