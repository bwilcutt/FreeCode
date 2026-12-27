#ifndef scalar_h
#define scalar_h

#include "units.h"
#include "longmath.h"

/* ═══════════════════════════════════════════════════════════
   SCALAR VARIABLE STORE
   A singly-linked list of name/value pairs on the heap.
   unit is empty for a plain number.
   ═══════════════════════════════════════════════════════════ */
typedef struct Variable {
    char name[32];
    double value;
    Unit unit;
    LongStore *big;         /* all of its digits, or NULL: see longmath.h */
    struct Variable *next;
} Variable;

#endif