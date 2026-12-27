/* =============================================================================
 * File:         unitargs.h
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-26
 * Description:  Lets every parse command accept units in its settings, as in
 *               darcy D=50[mm], without the commands having to know.
 * ============================================================================= */
#ifndef UNITARGS_H
#define UNITARGS_H

/* Longest command line once its units have been converted. */
#define UNITARGS_LINE_LEN 65536

extern int unit_bracket_here(const char *lineStart, const char *bracket);
extern int unitargs_convert(const char *line, char *out, int outLen);

#endif /* UNITARGS_H */
