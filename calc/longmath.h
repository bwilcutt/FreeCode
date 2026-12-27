/* =============================================================================
 * File:         longmath.h
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-26
 * Description:  The "digits" setting, and arithmetic with as many digits as it
 *               asks for.
 *
 *               Up to FPU_DIGITS nothing here is used for arithmetic: parse
 *               works in doubles exactly as it always has, and "digits" only
 *               decides how much of each answer is shown.  Above that, formulas
 *               go to the long parser in longmath.c instead.
 *
 *               Needs the MPFR library: link with -lmpfr -lgmp.
 * ============================================================================= */
#ifndef LONGMATH_H
#define LONGMATH_H

#include "units.h"

/* A double can be trusted for 15 decimal digits.  The 16th is a coin toss. */
#define FPU_DIGITS      15

/* What "digits" is before anybody touches it. */
#define DEFAULT_DIGITS  10

/* The full-length copy of a variable, kept beside its ordinary double.
   Only longmath.c looks inside. */
typedef struct LongStore LongStore;

/* The current setting.  Change it with digits_command(), not by hand. */
extern long math_digits;

/* ── the setting ── */
extern void digits_command(const char *args);
extern int  long_active(void);              /* 1 when above FPU_DIGITS          */
extern int  shown_digits(void);             /* digits to print for a double     */

/* ── running a line ── */
extern void long_line(const char *line);
extern void long_note_command(const char *line);

/* ── showing variables ── */
extern void long_list_vars(void);
extern void long_list_mats(void);
extern void value_command(const char *args);

/* ── looking after the full-length copies ── */
extern void       long_free(LongStore *store);
extern LongStore *long_take(const char *name);
extern void       long_give(const char *name, LongStore *store);

#endif /* LONGMATH_H */
