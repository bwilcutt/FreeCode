#define _GNU_SOURCE
/* =============================================================================
 * File:         chem.c
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-30
 * Description:  Chemistry graph algorithms for Calc.  See chem.h for the
 *               command, the stored variables and the division of work:
 *               mathematics and graph algorithms live here, drawing lives
 *               in Mathrix.
 * ============================================================================= */

#include "chem.h"
#include "parse.h"
#include "matrix.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ═══════════════════════════════════════════════════════════
   LIMITS
   ═══════════════════════════════════════════════════════════ */

#define CHEM_MAX_ATOMS      64
#define CHEM_MAX_BONDS     128
#define CHEM_MAX_RINGS      32
#define CHEM_MAX_RING_SIZE  14
#define CHEM_MAX_CYCLES   6000
#define CHEM_MAX_WORDS       2     /* 128 bond bits */
#define CHEM_MAX_MATCHES  1000
#define CHEM_MAX_MCS_NODES 2000000

/* ═══════════════════════════════════════════════════════════
   TYPES
   ═══════════════════════════════════════════════════════════ */

typedef struct
{
    int a, b;
    int order;      /* 1, 2, 3, or 4 = aromatic */
} ChemBond;

typedef struct
{
    int n_atoms;
    int n_bonds;
    int z[CHEM_MAX_ATOMS];
    int aromatic[CHEM_MAX_ATOMS];
    int charge[CHEM_MAX_ATOMS];
    int hcount[CHEM_MAX_ATOMS];
    int adj[CHEM_MAX_ATOMS][CHEM_MAX_ATOMS];  /* bond order, 0 = none */
    ChemBond bonds[CHEM_MAX_BONDS];

    int n_rings;
    int ring_len[CHEM_MAX_RINGS];
    int rings[CHEM_MAX_RINGS][CHEM_MAX_RING_SIZE];
    int ring_bond[CHEM_MAX_BONDS];
    int ring_atom[CHEM_MAX_ATOMS];
} ChemMol;

typedef struct
{
    int len;
    int v[CHEM_MAX_RING_SIZE];
} ChemCycle;

/* ═══════════════════════════════════════════════════════════
   ELEMENTS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    chem_z_from_symbol
 * Input:       sym (const char*) — element symbol, case-sensitive
 * Output:      int — atomic number, or 0 for wildcard or unknown
 **************************************************************/
static int chem_z_from_symbol(const char *sym)
{
    static const struct { const char *s; int z; } tab[] = {
        { "H", 1 }, { "B", 5 }, { "C", 6 }, { "N", 7 }, { "O", 8 },
        { "F", 9 }, { "Si", 14 }, { "P", 15 }, { "S", 16 }, { "Cl", 17 },
        { "Br", 35 }, { "I", 53 }, { NULL, 0 }
    };
    int i;
    for (i = 0; tab[i].s; i++)
        if (strcmp(tab[i].s, sym) == 0) return tab[i].z;
    return 0;
}

/*************************************************************
 * Function:    chem_symbol
 * Input:       z (int) — atomic number
 * Output:      const char* — element symbol (or "?" if unknown)
 **************************************************************/
static const char *chem_symbol(int z)
{
    switch (z)
    {
        case 1:  return "H";
        case 5:  return "B";
        case 6:  return "C";
        case 7:  return "N";
        case 8:  return "O";
        case 9:  return "F";
        case 14: return "Si";
        case 15: return "P";
        case 16: return "S";
        case 17: return "Cl";
        case 35: return "Br";
        case 53: return "I";
        default: return z == 0 ? "*" : "?";
    }
}

/* ═══════════════════════════════════════════════════════════
   GRAPH BUILDING
   ═══════════════════════════════════════════════════════════ */

static int chem_find_bond(const ChemMol *m, int a, int b)
{
    int i;
    for (i = 0; i < m->n_bonds; i++)
        if ((m->bonds[i].a == a && m->bonds[i].b == b) ||
            (m->bonds[i].a == b && m->bonds[i].b == a)) return i;
    return -1;
}

static int chem_add_atom(ChemMol *m, int z, int aromatic, int charge, int hcount)
{
    int i;
    if (m->n_atoms >= CHEM_MAX_ATOMS) return -1;
    i = m->n_atoms++;
    m->z[i]        = z;
    m->aromatic[i] = aromatic;
    m->charge[i]   = charge;
    m->hcount[i]   = hcount;
    return i;
}

/*************************************************************
 * Function:    chem_add_bond
 * Input:       m (ChemMol*), a, b (int) — atom indices
 *              order (int) — 0 = choose from aromaticity, or 1/2/3/4
 *              wanted_arom (int) — -1 = choose, 0/1 = explicit
 * Output:      int — 1 on success, 0 on failure
 **************************************************************/
static int chem_add_bond(ChemMol *m, int a, int b, int order, int wanted_arom)
{
    if (a < 0 || b < 0 || a == b || a >= m->n_atoms || b >= m->n_atoms) return 0;
    if (chem_find_bond(m, a, b) >= 0) return 1;
    if (m->n_bonds >= CHEM_MAX_BONDS) return 0;

    if (order == 0)
        order = (m->aromatic[a] && m->aromatic[b]) ? 4 : 1;
    (void)wanted_arom;

    m->bonds[m->n_bonds].a     = a;
    m->bonds[m->n_bonds].b     = b;
    m->bonds[m->n_bonds].order = order;
    m->n_bonds++;
    m->adj[a][b] = order;
    m->adj[b][a] = order;
    return 1;
}

/*************************************************************
 * Function:    chem_parse_bracket_atom
 * Input:       cur (const char**) — points at '['
 *              z, aromatic, charge, hcount (int*) — filled in
 * Output:      int — 1 on success, 0 on a bad bracket
 **************************************************************/
static int chem_parse_bracket_atom(const char **cur, int *z, int *aromatic,
                                   int *charge, int *hcount)
{
    const char *s = *cur + 1;
    char        sym[3] = { 0, 0, 0 };
    int         sign;

    *z = 0; *aromatic = 0; *charge = 0; *hcount = 0;

    while (isdigit((unsigned char)*s)) s++;     /* isotope number */

    if (*s == '*')
    {
        sym[0] = '*';
        s++;
    }
    else if (islower((unsigned char)*s))
    {
        switch (*s)
        {
            case 'b': *z = 5;  break;
            case 'c': *z = 6;  break;
            case 'n': *z = 7;  break;
            case 'o': *z = 8;  break;
            case 'p': *z = 15; break;
            case 's': *z = 16; break;
            default: return 0;
        }
        *aromatic = 1;
        s++;
    }
    else if (isupper((unsigned char)*s))
    {
        sym[0] = *s++;
        if ((sym[0] == 'C' && *s == 'l') ||
            (sym[0] == 'B' && *s == 'r') ||
            (sym[0] == 'S' && *s == 'i'))
            sym[1] = *s++;
        *z = chem_z_from_symbol(sym);
        if (*z == 0) return 0;
    }
    else return 0;

    while (*s && *s != ']')
    {
        if (*s == 'H')
        {
            s++;
            if (isdigit((unsigned char)*s))
            {
                *hcount = 0;
                while (isdigit((unsigned char)*s))
                    *hcount = *hcount * 10 + (*s++ - '0');
            }
            else *hcount = 1;
        }
        else if (*s == '+' || *s == '-')
        {
            sign = (*s == '+') ? 1 : -1;
            s++;
            if (isdigit((unsigned char)*s))
            {
                int n = 0;
                while (isdigit((unsigned char)*s))
                    n = n * 10 + (*s++ - '0');
                *charge += sign * n;
            }
            else
            {
                *charge += sign;
                while (*s == '+' || *s == '-')
                    *charge += (*(s++) == '+') ? 1 : -1;
            }
        }
        else s++;       /* stereo marks and anything else harmless */
    }
    if (*s != ']') return 0;
    *cur = s + 1;
    return 1;
}

/*************************************************************
 * Function:    chem_parse_smiles
 * Input:       smiles (const char*) — SMILES text
 *              m (ChemMol*) — zeroed and filled
 *              err (char*), errlen (int) — error text
 * Output:      int — 1 on success, 0 with err set
 * Description: Reads the common organic subset, bracket atoms, bonds,
 *              branches, ring closures and dot-separated fragments.
 **************************************************************/
static int chem_parse_smiles(const char *smiles, ChemMol *m,
                             char *err, int errlen)
{
    const char *s = smiles;
    int         current = -1;
    int         pending_order = 0, pending_arom = -1;
    int         stack[64], sp = 0;
    int         ring_atom[100], ring_order[100], ring_arom[100];
    int         i;

    memset(m, 0, sizeof(*m));
    for (i = 0; i < 100; i++) { ring_atom[i] = -1; ring_order[i] = 0; ring_arom[i] = -1; }

    while (*s)
    {
        char c = *s;

        if (isspace((unsigned char)c)) { s++; continue; }

        if (c == '-')      { pending_order = 1; pending_arom = 0;  s++; continue; }
        if (c == '=')      { pending_order = 2; pending_arom = 0;  s++; continue; }
        if (c == '#')      { pending_order = 3; pending_arom = 0;  s++; continue; }
        if (c == ':')      { pending_order = 4; pending_arom = 1;  s++; continue; }
        if (c == '/' || c == '\\') { pending_order = 1; pending_arom = 0; s++; continue; }

        if (c == '(')
        {
            if (current < 0 || sp >= 64) { snprintf(err, errlen, "branch without an atom"); return 0; }
            stack[sp++] = current;
            s++;
            continue;
        }
        if (c == ')')
        {
            if (sp <= 0) { snprintf(err, errlen, "extra closing parenthesis"); return 0; }
            current = stack[--sp];
            s++;
            continue;
        }
        if (c == '.')
        {
            current = -1;
            pending_order = 0; pending_arom = -1;
            s++;
            continue;
        }

        if (c == '%' || isdigit((unsigned char)c))
        {
            int num;
            if (c == '%')
            {
                if (!isdigit((unsigned char)s[1]) || !isdigit((unsigned char)s[2]))
                { snprintf(err, errlen, "bad ring number after %%"); return 0; }
                num = (s[1] - '0') * 10 + (s[2] - '0');
                s += 3;
            }
            else
            {
                num = c - '0';
                s++;
            }
            if (current < 0) { snprintf(err, errlen, "ring number before an atom"); return 0; }
            if (ring_atom[num] < 0)
            {
                ring_atom[num]  = current;
                ring_order[num] = pending_order;
                ring_arom[num]  = pending_arom;
            }
            else
            {
                int order = pending_order ? pending_order : ring_order[num];
                int arom  = (pending_arom >= 0) ? pending_arom : ring_arom[num];
                if (!chem_add_bond(m, ring_atom[num], current, order, arom))
                { snprintf(err, errlen, "too many bonds"); return 0; }
                ring_atom[num] = -1;
            }
            pending_order = 0; pending_arom = -1;
            continue;
        }

        /* ── atom ── */
        {
            int z = 0, arom = 0, charge = 0, hcount = 0;
            if (c == '[')
            {
                if (!chem_parse_bracket_atom(&s, &z, &arom, &charge, &hcount))
                { snprintf(err, errlen, "bad bracket atom near '%.8s'", s); return 0; }
            }
            else if (c == '*')
            {
                z = 0; s++;
            }
            else if (islower((unsigned char)c))
            {
                switch (c)
                {
                    case 'b': z = 5;  break;
                    case 'c': z = 6;  break;
                    case 'n': z = 7;  break;
                    case 'o': z = 8;  break;
                    case 'p': z = 15; break;
                    case 's': z = 16; break;
                    default:
                        snprintf(err, errlen, "unknown atom '%c'", c);
                        return 0;
                }
                arom = 1;
                s++;
            }
            else if (isupper((unsigned char)c))
            {
                char sym[3] = { 0, 0, 0 };
                sym[0] = *s++;
                if ((sym[0] == 'C' && *s == 'l') ||
                    (sym[0] == 'B' && *s == 'r') ||
                    (sym[0] == 'S' && *s == 'i'))
                    sym[1] = *s++;
                z = chem_z_from_symbol(sym);
                if (z == 0)
                {
                    snprintf(err, errlen, "unknown element '%s'", sym);
                    return 0;
                }
            }
            else
            {
                snprintf(err, errlen, "unknown character '%c' in SMILES", c);
                return 0;
            }

            {
                int a = chem_add_atom(m, z, arom, charge, hcount);
                if (a < 0) { snprintf(err, errlen, "too many atoms"); return 0; }
                if (current >= 0)
                {
                    if (!chem_add_bond(m, current, a, pending_order, pending_arom))
                    { snprintf(err, errlen, "too many bonds"); return 0; }
                }
                current = a;
                pending_order = 0; pending_arom = -1;
            }
        }
    }

    for (i = 0; i < 100; i++)
        if (ring_atom[i] >= 0)
        { snprintf(err, errlen, "ring %d opened but never closed", i); return 0; }

    if (m->n_atoms == 0)
    { snprintf(err, errlen, "no atoms in SMILES"); return 0; }
    return 1;
}

/* ═══════════════════════════════════════════════════════════
   RINGS — SSSR / minimum cycle basis
   ═══════════════════════════════════════════════════════════ */

typedef struct
{
    ChemMol *m;
    int      start;
    int      path[CHEM_MAX_RING_SIZE + 1];
    int      used[CHEM_MAX_ATOMS];
    int      max_size;
    int      depth_limit;
    ChemCycle *cyc;
    int       ncyc;
    int       cap;
} CycleSearch;

static int chem_cycle_same(const ChemCycle *a, const int *v, int len)
{
    int i;
    if (a->len != len) return 0;
    for (i = 0; i < len; i++)
        if (a->v[i] != v[i]) return 0;
    return 1;
}

static void chem_cycle_add(CycleSearch *cs, int len)
{
    ChemCycle c;
    int       i, rev_better = 0;

    if (len < 3 || len > CHEM_MAX_RING_SIZE || cs->ncyc >= cs->cap) return;

    /* path[0] is the smallest atom already; choose the smaller direction */
    for (i = 1; i < len; i++)
    {
        int f = cs->path[i];
        int r = cs->path[len - i];
        if (f < r) { rev_better = 0; break; }
        if (f > r) { rev_better = 1; break; }
    }
    c.len = len;
    for (i = 0; i < len; i++)
        c.v[i] = cs->path[rev_better ? (len - i) % len : i];

    for (i = 0; i < cs->ncyc; i++)
        if (chem_cycle_same(&cs->cyc[i], c.v, len)) return;
    cs->cyc[cs->ncyc++] = c;
}

static void chem_cycle_dfs(CycleSearch *cs, int cur, int path_len)
{
    const ChemMol *m = cs->m;
    int            nb;

    if (cs->ncyc >= cs->cap) return;

    for (nb = 0; nb < m->n_atoms; nb++)
    {
        if (m->adj[cur][nb] == 0) continue;

        if (nb == cs->start)
        {
            if (path_len >= 3) chem_cycle_add(cs, path_len);
            continue;
        }
        if (nb < cs->start || cs->used[nb]) continue;
        if (path_len >= cs->depth_limit) continue;

        cs->used[nb] = 1;
        cs->path[path_len] = nb;
        chem_cycle_dfs(cs, nb, path_len + 1);
        cs->used[nb] = 0;
    }
}

static int chem_cycle_cmp(const void *pa, const void *pb)
{
    const ChemCycle *a = (const ChemCycle *)pa;
    const ChemCycle *b = (const ChemCycle *)pb;
    int i;

    if (a->len != b->len) return a->len - b->len;
    for (i = 0; i < a->len; i++)
        if (a->v[i] != b->v[i]) return a->v[i] - b->v[i];
    return 0;
}

/*************************************************************
 * Function:    chem_cycle_vector
 * Input:       m (const ChemMol*), cyc (const ChemCycle*)
 *              vec (unsigned long long*) — zeroed by caller
 * Output:      int — 1, or 0 if an edge is missing
 **************************************************************/
static int chem_cycle_vector(const ChemMol *m, const ChemCycle *cyc,
                             unsigned long long *vec)
{
    int i, bi;
    for (i = 0; i < cyc->len; i++)
    {
        int a = cyc->v[i];
        int b = cyc->v[(i + 1) % cyc->len];
        bi = chem_find_bond(m, a, b);
        if (bi < 0) return 0;
        vec[bi / 64] |= 1ULL << (bi % 64);
    }
    return 1;
}

static int chem_vec_bit(const unsigned long long *vec, int bit)
{
    return (int)((vec[bit / 64] >> (bit % 64)) & 1ULL);
}

static void chem_vec_xor(unsigned long long *dst, const unsigned long long *src, int words)
{
    int w;
    for (w = 0; w < words; w++) dst[w] ^= src[w];
}

static int chem_components(const ChemMol *m)
{
    int seen[CHEM_MAX_ATOMS] = { 0 };
    int queue[CHEM_MAX_ATOMS];
    int i, comps = 0;

    for (i = 0; i < m->n_atoms; i++)
    {
        int head = 0, tail = 0;
        if (seen[i]) continue;
        comps++;
        seen[i] = 1;
        queue[tail++] = i;
        while (head < tail)
        {
            int u = queue[head++], v;
            for (v = 0; v < m->n_atoms; v++)
                if (m->adj[u][v] && !seen[v]) { seen[v] = 1; queue[tail++] = v; }
        }
    }
    return comps;
}

static int chem_ring_select(ChemCycle *cyc, int ncyc, ChemMol *m, int rank,
                            unsigned long long basis[][CHEM_MAX_WORDS], int *has)
{
    int words = (m->n_bonds + 63) / 64;
    int chosen = 0, i, bit;

    for (i = 0; i < ncyc && chosen < rank; i++)
    {
        unsigned long long vec[CHEM_MAX_WORDS] = { 0, 0 };
        if (!chem_cycle_vector(m, &cyc[i], vec)) continue;
        for (bit = m->n_bonds - 1; bit >= 0; bit--)
        {
            if (!chem_vec_bit(vec, bit)) continue;
            if (has[bit]) chem_vec_xor(vec, basis[bit], words);
            else
            {
                int k;
                has[bit] = 1;
                for (k = 0; k < words; k++) basis[bit][k] = vec[k];
                if (m->n_rings < CHEM_MAX_RINGS && cyc[i].len <= CHEM_MAX_RING_SIZE)
                {
                    m->ring_len[m->n_rings] = cyc[i].len;
                    memcpy(m->rings[m->n_rings], cyc[i].v,
                           (size_t)cyc[i].len * sizeof(int));
                    m->n_rings++;
                    chosen++;
                }
                break;
            }
        }
    }
    return chosen;
}

/*************************************************************
 * Function:    chem_fundamental_cycles
 * Input:       m (ChemMol*), out (ChemCycle*), cap (int)
 * Output:      int — number of cycles written
 * Description: Fallback when simple-cycle enumeration hits its cap.
 *              Every non-tree bond gives one fundamental cycle.
 **************************************************************/
static int chem_fundamental_cycles(const ChemMol *m, ChemCycle *out, int cap)
{
    int parent[CHEM_MAX_ATOMS], depth[CHEM_MAX_ATOMS], seen[CHEM_MAX_ATOMS] = { 0 };
    int tree_edge[CHEM_MAX_ATOMS][CHEM_MAX_ATOMS] = { { 0 } };
    int queue[CHEM_MAX_ATOMS];
    int i, nout = 0;

    for (i = 0; i < m->n_atoms; i++) { parent[i] = -1; depth[i] = 0; }

    for (i = 0; i < m->n_atoms; i++)
    {
        int head, tail;
        if (seen[i]) continue;
        head = tail = 0;
        seen[i] = 1;
        queue[tail++] = i;
        while (head < tail)
        {
            int u = queue[head++], v;
            for (v = 0; v < m->n_atoms; v++)
            {
                if (!m->adj[u][v] || seen[v]) continue;
                seen[v] = 1;
                parent[v] = u;
                depth[v] = depth[u] + 1;
                tree_edge[u][v] = tree_edge[v][u] = 1;
                queue[tail++] = v;
            }
        }
    }

    for (i = 0; i < m->n_bonds && nout < cap; i++)
    {
        int a = m->bonds[i].a, b = m->bonds[i].b;
        int pa[CHEM_MAX_ATOMS], pb[CHEM_MAX_ATOMS];
        int na = 0, nb = 0, x = a, y = b, k;
        ChemCycle c;

        if (tree_edge[a][b]) continue;
        while (x >= 0) { pa[na++] = x; x = parent[x]; }
        while (y >= 0) { pb[nb++] = y; y = parent[y]; }
        while (na > 0 && nb > 0 && pa[na - 1] == pb[nb - 1]) { na--; nb--; }

        c.len = 0;
        for (k = 0; k < na && c.len < CHEM_MAX_RING_SIZE; k++) c.v[c.len++] = pa[k];
        for (k = nb - 1; k >= 0 && c.len < CHEM_MAX_RING_SIZE; k--) c.v[c.len++] = pb[k];
        if (c.len >= 3) out[nout++] = c;
    }
    return nout;
}

/*************************************************************
 * Function:    chem_perceive_rings
 * Input:       m (ChemMol*) — graph built, rings filled
 * Output:      void
 * Description: Finds a minimum cycle basis (SSSR for ordinary drug-like
 *              molecules) by enumerating small simple cycles and selecting
 *              a smallest independent set over GF(2).
 **************************************************************/
static void chem_perceive_rings(ChemMol *m)
{
    int        words;
    int        rank, chosen = 0, i;
    unsigned long long basis[CHEM_MAX_BONDS][CHEM_MAX_WORDS];
    int        has[CHEM_MAX_BONDS];
    ChemCycle *cyc = NULL;
    int        ncyc = 0;
    CycleSearch cs;

    memset(basis, 0, sizeof(basis));
    memset(has, 0, sizeof(has));
    memset(m->ring_bond, 0, sizeof(m->ring_bond));
    memset(m->ring_atom, 0, sizeof(m->ring_atom));
    m->n_rings = 0;

    rank = m->n_bonds - m->n_atoms + chem_components(m);
    if (rank <= 0) return;

    words = (m->n_bonds + 63) / 64;
    (void)words;

    cyc = malloc((size_t)CHEM_MAX_CYCLES * sizeof(ChemCycle));
    if (!cyc) return;

    memset(&cs, 0, sizeof(cs));
    cs.m = m;
    cs.cyc = cyc;
    cs.cap = CHEM_MAX_CYCLES;
    cs.depth_limit = CHEM_MAX_RING_SIZE;

    for (cs.start = 0; cs.start < m->n_atoms && cs.ncyc < cs.cap; cs.start++)
    {
        memset(cs.used, 0, sizeof(cs.used));
        cs.used[cs.start] = 1;
        cs.path[0] = cs.start;
        chem_cycle_dfs(&cs, cs.start, 1);
    }
    ncyc = cs.ncyc;

    if (ncyc > 1) qsort(cyc, (size_t)ncyc, sizeof(ChemCycle), chem_cycle_cmp);
    chosen = chem_ring_select(cyc, ncyc, m, rank, basis, has);

    if (chosen < rank)
    {
        ChemCycle *fund = malloc((size_t)CHEM_MAX_BONDS * sizeof(ChemCycle));
        if (fund)
        {
            int nf = chem_fundamental_cycles(m, fund, CHEM_MAX_BONDS);
            chem_ring_select(fund, nf, m, rank, basis, has);
            free(fund);
        }
    }

    free(cyc);

    for (i = 0; i < m->n_rings; i++)
    {
        int k;
        for (k = 0; k < m->ring_len[i]; k++)
        {
            int a = m->rings[i][k];
            int b = m->rings[i][(k + 1) % m->ring_len[i]];
            int bi = chem_find_bond(m, a, b);
            if (bi >= 0 && m->ring_bond[bi] == 0) m->ring_bond[bi] = i + 1;
            if (m->ring_atom[a] == 0) m->ring_atom[a] = i + 1;
            if (m->ring_atom[b] == 0) m->ring_atom[b] = i + 1;
        }
    }
}

/* ═══════════════════════════════════════════════════════════
   SHORTEST PATH — BFS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    chem_shortest_path
 * Input:       m (const ChemMol*), src, dst (int)
 *              path (int*) — receives atoms from src to dst
 * Output:      int — number of atoms on the path, 0 if none
 **************************************************************/
static int chem_shortest_path(const ChemMol *m, int src, int dst, int *path)
{
    int prev[CHEM_MAX_ATOMS];
    int queue[CHEM_MAX_ATOMS];
    int head = 0, tail = 0, i, n = 0, cur;

    if (src < 0 || dst < 0 || src >= m->n_atoms || dst >= m->n_atoms) return 0;
    for (i = 0; i < m->n_atoms; i++) prev[i] = -2;
    prev[src] = -1;
    queue[tail++] = src;

    while (head < tail && prev[dst] == -2)
    {
        int u = queue[head++], v;
        for (v = 0; v < m->n_atoms; v++)
        {
            if (!m->adj[u][v] || prev[v] != -2) continue;
            prev[v] = u;
            queue[tail++] = v;
            if (v == dst) break;
        }
    }
    if (prev[dst] == -2) return 0;

    cur = dst;
    while (cur >= 0) { path[n++] = cur; cur = prev[cur]; }
    for (i = 0; i < n / 2; i++)
    {
        int t = path[i]; path[i] = path[n - 1 - i]; path[n - 1 - i] = t;
    }
    return n;
}

/* ═══════════════════════════════════════════════════════════
   SUBSTRUCTURE SEARCH — backtracking
   ═══════════════════════════════════════════════════════════ */

typedef struct
{
    const ChemMol *target;
    const ChemMol *query;
    int            order[CHEM_MAX_ATOMS];
    int            map[CHEM_MAX_ATOMS];     /* query atom -> target atom */
    int            used[CHEM_MAX_ATOMS];    /* target atom already used */
    int            first_map[CHEM_MAX_ATOMS];
    int            have_first;
    int            count;
} ChemSub;

static int chem_atom_matches(const ChemMol *q, int qa, const ChemMol *t, int ta)
{
    if (q->z[qa] != 0 && q->z[qa] != t->z[ta]) return 0;
    if (q->z[qa] != 0 && q->aromatic[qa] != t->aromatic[ta]) return 0;
    if (q->charge[qa] != 0 && q->charge[qa] != t->charge[ta]) return 0;
    return 1;
}

static int chem_bond_matches(int qord, int tord)
{
    if (qord == 4) return tord == 4;
    return qord == tord;
}

static void chem_sub_search(ChemSub *cs, int depth)
{
    const ChemMol *q = cs->query, *t = cs->target;
    int            qa, ta, j;

    if (cs->count >= CHEM_MAX_MATCHES) return;
    if (depth == q->n_atoms)
    {
        if (!cs->have_first)
        {
            memcpy(cs->first_map, cs->map, sizeof(cs->map));
            cs->have_first = 1;
        }
        cs->count++;
        return;
    }

    qa = cs->order[depth];
    for (ta = 0; ta < t->n_atoms; ta++)
    {
        int ok = 1;
        if (cs->used[ta]) continue;
        if (!chem_atom_matches(q, qa, t, ta)) continue;
        for (j = 0; j < depth; j++)
        {
            int qp = cs->order[j];
            int tp = cs->map[qp];
            int qb = q->adj[qa][qp];
            int tb = t->adj[ta][tp];
            if (qb)
            {
                if (!tb || !chem_bond_matches(qb, tb)) { ok = 0; break; }
            }
        }
        if (!ok) continue;
        cs->map[qa] = ta;
        cs->used[ta] = 1;
        chem_sub_search(cs, depth + 1);
        cs->used[ta] = 0;
        cs->map[qa] = -1;
        if (cs->count >= CHEM_MAX_MATCHES) return;
    }
}

static void chem_query_order(const ChemMol *q, int *order)
{
    int i, j;
    for (i = 0; i < q->n_atoms; i++) order[i] = i;
    for (i = 1; i < q->n_atoms; i++)
    {
        int key = order[i], deg = 0, k;
        for (k = 0; k < q->n_atoms; k++) if (q->adj[key][k]) deg++;
        j = i - 1;
        while (j >= 0)
        {
            int oc = order[j], odeg = 0;
            for (k = 0; k < q->n_atoms; k++) if (q->adj[oc][k]) odeg++;
            if (odeg > deg || (odeg == deg && oc < key)) break;
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = key;
    }
}

/* ═══════════════════════════════════════════════════════════
   CANONICAL LABELS — equitable refinement + individualization
   ═══════════════════════════════════════════════════════════ */

typedef struct
{
    int n;
    int nc;
    int len[CHEM_MAX_ATOMS];
    int v[CHEM_MAX_ATOMS][CHEM_MAX_ATOMS];
    int cellOf[CHEM_MAX_ATOMS];
} ChemPart;

static int cs_sig[CHEM_MAX_ATOMS][2 * CHEM_MAX_ATOMS + 1];
static int cs_slen[CHEM_MAX_ATOMS];

static long long chem_atom_key(const ChemMol *m, int v)
{
    long long key = m->z[v];
    key = key * 2 + (m->aromatic[v] ? 1 : 0);
    key = key * 64 + (m->charge[v] + 16);
    key = key * 4 + (m->hcount[v] > 3 ? 3 : m->hcount[v]);
    return key;
}

/*************************************************************
 * Function:    chem_part_reindex
 * Input:       p (ChemPart*)
 * Output:      void — fills cellOf from cells
 **************************************************************/
static void chem_part_reindex(ChemPart *p)
{
    int c, k;
    for (c = 0; c < p->nc; c++)
        for (k = 0; k < p->len[c]; k++)
            p->cellOf[p->v[c][k]] = c;
}

/*************************************************************
 * Function:    chem_part_initial
 * Input:       m (const ChemMol*), p (ChemPart*)
 * Output:      void — one cell per distinct atom invariant
 **************************************************************/
static void chem_part_initial(const ChemMol *m, ChemPart *p)
{
    long long key[CHEM_MAX_ATOMS], kt;
    int       order[CHEM_MAX_ATOMS], i, j;

    p->n = m->n_atoms;
    p->nc = 0;
    for (i = 0; i < m->n_atoms; i++) order[i] = i;

    for (i = 0; i < m->n_atoms; i++) key[i] = chem_atom_key(m, i);
    for (i = 1; i < m->n_atoms; i++)
    {
        int       v = order[i];
        long long kv = key[v];
        j = i - 1;
        while (j >= 0 && (key[order[j]] > kv || (key[order[j]] == kv && order[j] > v)))
        { order[j + 1] = order[j]; j--; }
        order[j + 1] = v;
    }

    for (i = 0; i < m->n_atoms; i++)
    {
        int v = order[i];
        if (i == 0 || key[v] != key[order[i - 1]])
        {
            p->len[p->nc] = 0;
            p->nc++;
        }
        p->v[p->nc - 1][p->len[p->nc - 1]++] = v;
    }
    kt = 0; (void)kt;
    chem_part_reindex(p);
}

static int chem_sig_cmp(int a, int b)
{
    int i;
    if (cs_slen[a] != cs_slen[b]) return cs_slen[a] - cs_slen[b];
    for (i = 0; i < cs_slen[a]; i++)
        if (cs_sig[a][i] != cs_sig[b][i]) return cs_sig[a][i] - cs_sig[b][i];
    return 0;
}

/*************************************************************
 * Function:    chem_part_refine
 * Input:       m (const ChemMol*), p (ChemPart*) — refined in place
 * Output:      void
 * Description: Repeatedly splits cells by the sorted multiset of
 *              (neighbour cell, bond order) until equitable.
 **************************************************************/
static void chem_part_refine(const ChemMol *m, ChemPart *p)
{
    int changed = 1;

    while (changed)
    {
        ChemPart np;
        int      c, k;

        for (k = 0; k < m->n_atoms; k++)
        {
            int pairs[CHEM_MAX_ATOMS][2];
            int d = 0, u, i, j, w = 0;

            for (u = 0; u < m->n_atoms; u++)
            {
                if (!m->adj[k][u]) continue;
                pairs[d][0] = p->cellOf[u];
                pairs[d][1] = m->adj[k][u];
                d++;
            }
            for (i = 1; i < d; i++)
            {
                int a = pairs[i][0], b = pairs[i][1];
                j = i - 1;
                while (j >= 0 && (pairs[j][0] > a || (pairs[j][0] == a && pairs[j][1] > b)))
                { pairs[j + 1][0] = pairs[j][0]; pairs[j + 1][1] = pairs[j][1]; j--; }
                pairs[j + 1][0] = a; pairs[j + 1][1] = b;
            }
            cs_sig[k][w++] = d;
            for (i = 0; i < d; i++)
            {
                cs_sig[k][w++] = pairs[i][0];
                cs_sig[k][w++] = pairs[i][1];
            }
            cs_slen[k] = w;
        }

        np.n = p->n;
        np.nc = 0;
        for (c = 0; c < p->nc; c++)
        {
            int ord[CHEM_MAX_ATOMS];
            int len = p->len[c];
            for (k = 0; k < len; k++) ord[k] = p->v[c][k];
            for (k = 1; k < len; k++)
            {
                int v = ord[k], j = k - 1;
                while (j >= 0 && chem_sig_cmp(ord[j], v) > 0) { ord[j + 1] = ord[j]; j--; }
                ord[j + 1] = v;
            }
            for (k = 0; k < len; k++)
            {
                if (k == 0 || chem_sig_cmp(ord[k - 1], ord[k]) != 0)
                {
                    np.len[np.nc] = 0;
                    np.nc++;
                }
                np.v[np.nc - 1][np.len[np.nc - 1]++] = ord[k];
            }
        }
        chem_part_reindex(&np);
        changed = (np.nc != p->nc);
        *p = np;
    }
}

typedef struct
{
    const ChemMol *m;
    int            best_order[CHEM_MAX_ATOMS];
    int            best_cert[CHEM_MAX_ATOMS * (CHEM_MAX_ATOMS + 1)];
    int            have_best;
    long           nodes;
    int            aborted;
} ChemCanon;

static void chem_canon_cert(ChemCanon *cc, const int *order, int *cert, int *clen)
{
    const ChemMol *m = cc->m;
    int i, j, w = 0;
    for (i = 0; i < m->n_atoms; i++)
    {
        cert[w++] = (int)chem_atom_key(m, order[i]);
        for (j = 0; j < m->n_atoms; j++)
            cert[w++] = m->adj[order[i]][order[j]];
    }
    *clen = w;
}

static void chem_canon_rec(ChemCanon *cc, const ChemPart *p)
{
    int n = cc->m->n_atoms;
    int c, pick = -1, pick_len = CHEM_MAX_ATOMS + 1;

    if (cc->aborted) return;
    if (++cc->nodes > 200000) { cc->aborted = 1; return; }

    if (p->nc == n)
    {
        int order[CHEM_MAX_ATOMS];
        int cert[CHEM_MAX_ATOMS * (CHEM_MAX_ATOMS + 1)];
        int clen;
        for (c = 0; c < p->nc; c++) order[c] = p->v[c][0];
        chem_canon_cert(cc, order, cert, &clen);
        if (!cc->have_best ||
            memcmp(cert, cc->best_cert, (size_t)clen * sizeof(int)) < 0)
        {
            cc->have_best = 1;
            memcpy(cc->best_cert, cert, (size_t)clen * sizeof(int));
            memcpy(cc->best_order, order, (size_t)n * sizeof(int));
        }
        return;
    }

    for (c = 0; c < p->nc; c++)
        if (p->len[c] > 1 && p->len[c] < pick_len)
        { pick = c; pick_len = p->len[c]; }
    if (pick < 0) return;

    for (c = 0; c < p->len[pick]; c++)
    {
        ChemPart np = *p;
        int      v = p->v[pick][c];
        int      rest[CHEM_MAX_ATOMS];
        int      nr = 0, k;

        for (k = 0; k < p->len[pick]; k++)
            if (k != c) rest[nr++] = p->v[pick][k];

        for (k = np.nc; k > pick + 1; k--)
        {
            memcpy(np.v[k], np.v[k - 1], sizeof(np.v[k]));
            np.len[k] = np.len[k - 1];
        }
        np.len[pick] = 1;
        np.v[pick][0] = v;
        np.len[pick + 1] = nr;
        for (k = 0; k < nr; k++) np.v[pick + 1][k] = rest[k];
        np.nc++;
        chem_part_reindex(&np);
        chem_part_refine(cc->m, &np);
        chem_canon_rec(cc, &np);
        if (cc->aborted) return;
    }
}

/*************************************************************
 * Function:    chem_canonical_labels
 * Input:       m (const ChemMol*), rank (int*) — receives 1..N
 * Output:      int — 1 if fully individualized, 0 if symmetry kept
 **************************************************************/
static int chem_canonical_labels(const ChemMol *m, int *rank)
{
    ChemPart  p;
    ChemCanon cc;
    int       i;

    memset(&cc, 0, sizeof(cc));
    cc.m = m;
    chem_part_initial(m, &p);
    chem_part_refine(m, &p);

    if (m->n_atoms <= 24)
    {
        chem_canon_rec(&cc, &p);
        if (cc.have_best && !cc.aborted)
        {
            for (i = 0; i < m->n_atoms; i++)
                rank[cc.best_order[i]] = i + 1;
            return 1;
        }
    }

    /* Large or extremely symmetric graph: equivalence-class ranks */
    for (i = 0; i < m->n_atoms; i++) rank[i] = p.cellOf[i] + 1;
    return 0;
}

/* ═══════════════════════════════════════════════════════════
   ATOM MAPPING — maximum common induced subgraph
   ═══════════════════════════════════════════════════════════ */

typedef struct
{
    const ChemMol *a, *b;
    int            order[CHEM_MAX_ATOMS];
    int            map[CHEM_MAX_ATOMS];
    int            used[CHEM_MAX_ATOMS];
    int            cur;
    int            best_size;
    int            best_map[CHEM_MAX_ATOMS];
    long           nodes;
    int            aborted;
} ChemMcs;

static int chem_mcs_atom_ok(const ChemMol *a, int ia, const ChemMol *b, int ib)
{
    if (a->z[ia] != 0 && b->z[ib] != 0 && a->z[ia] != b->z[ib]) return 0;
    if (a->aromatic[ia] != b->aromatic[ib]) return 0;
    if (a->charge[ia] != b->charge[ib]) return 0;
    return 1;
}

static void chem_mcs_rec(ChemMcs *mc, int d)
{
    const ChemMol *a = mc->a, *b = mc->b;
    int            ia, ib, j;

    if (mc->aborted) return;
    if (++mc->nodes > CHEM_MAX_MCS_NODES) { mc->aborted = 1; return; }
    if (mc->cur + (a->n_atoms - d) <= mc->best_size) return;

    if (d == a->n_atoms)
    {
        if (mc->cur > mc->best_size)
        {
            mc->best_size = mc->cur;
            memcpy(mc->best_map, mc->map, sizeof(mc->map));
        }
        return;
    }

    ia = mc->order[d];

    /* leave this atom unmatched */
    mc->map[ia] = -1;
    chem_mcs_rec(mc, d + 1);
    if (mc->aborted) return;

    for (ib = 0; ib < b->n_atoms; ib++)
    {
        int ok = 1;
        if (mc->used[ib]) continue;
        if (!chem_mcs_atom_ok(a, ia, b, ib)) continue;
        for (j = 0; j < d; j++)
        {
            int ja = mc->order[j], jb = mc->map[ja];
            int ab, bb;
            if (jb < 0) continue;
            ab = a->adj[ia][ja];
            bb = b->adj[ib][jb];
            if ((ab == 0) != (bb == 0) || (ab != 0 && ab != bb)) { ok = 0; break; }
        }
        if (!ok) continue;

        mc->map[ia] = ib;
        mc->used[ib] = 1;
        mc->cur++;
        chem_mcs_rec(mc, d + 1);
        mc->cur--;
        mc->used[ib] = 0;
        mc->map[ia] = -1;
        if (mc->aborted) return;
    }
}

static void chem_mcs_order(const ChemMol *m, int *order)
{
    int i, j, k;
    for (i = 0; i < m->n_atoms; i++) order[i] = i;
    for (i = 1; i < m->n_atoms; i++)
    {
        int key = order[i], deg = 0;
        for (k = 0; k < m->n_atoms; k++) if (m->adj[key][k]) deg++;
        j = i - 1;
        while (j >= 0)
        {
            int oc = order[j], odeg = 0;
            for (k = 0; k < m->n_atoms; k++) if (m->adj[oc][k]) odeg++;
            if (odeg > deg || (odeg == deg && oc < key)) break;
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = key;
    }
}

/*************************************************************
 * Function:    chem_atom_map
 * Input:       a, b (const ChemMol*)
 *              pairs (int*) — receives [a atom, b atom] pairs
 * Output:      int — number of pairs (0 if none)
 **************************************************************/
static int chem_atom_map(const ChemMol *a, const ChemMol *b, int *pairs)
{
    ChemMcs mc;
    int     i, k = 0;

    memset(&mc, 0, sizeof(mc));
    mc.a = a;
    mc.b = b;
    for (i = 0; i < a->n_atoms; i++) mc.map[i] = -1;
    chem_mcs_order(a, mc.order);
    chem_mcs_rec(&mc, 0);

    for (i = 0; i < a->n_atoms; i++)
    {
        if (mc.best_map[i] >= 0)
        {
            pairs[k * 2]     = i;
            pairs[k * 2 + 1] = mc.best_map[i];
            k++;
        }
    }
    return k;
}

/* ═══════════════════════════════════════════════════════════
   RING-AWARE 2D LAYOUT
   ═══════════════════════════════════════════════════════════ */

#define CHEM_BOND_LEN 1.7
#define CHEM_TWO_PI   (2.0 * M_PI)

static double chem_dist(double ax, double ay, double bx, double by)
{
    double dx = ax - bx, dy = ay - by;
    return sqrt(dx * dx + dy * dy);
}

static int chem_ring_contains(const ChemMol *m, int r, int atom)
{
    int k;
    for (k = 0; k < m->ring_len[r]; k++)
        if (m->rings[r][k] == atom) return 1;
    return 0;
}

/*************************************************************
 * Function:    chem_place_ring
 * Input:       m (ChemMol*), x, y (double*), placed (int*)
 *              r (int) — ring index, offset (double) — x for new parts
 * Output:      void
 **Description:  Places a ring as a regular polygon.  A fused ring is
 *              built on the shared edge; a spiro ring is built round
 *              its shared atom; a new ring system is offset clear.
 **************************************************************/
static void chem_place_ring(ChemMol *m, double *x, double *y, int *placed,
                            int r, double offset)
{
    int    n = m->ring_len[r];
    int   *seq = m->rings[r];
    int    placed_count = 0, i, k;
    int    anchor = -1;
    double R = (CHEM_BOND_LEN / 2.0) / sin(M_PI / n);

    for (k = 0; k < n; k++) if (placed[seq[k]]) placed_count++;

    if (placed_count == 0)
    {
        double cx = offset, cy = 0.0;
        for (k = 0; k < n; k++)
        {
            int a = seq[k];
            double ang = -M_PI / 2.0 + CHEM_TWO_PI * k / n;
            x[a] = cx + R * cos(ang);
            y[a] = cy + R * sin(ang);
            placed[a] = 1;
        }
        return;
    }

    if (placed_count >= 2)
    {
        /* Find an edge of this ring whose two atoms are already placed. */
        int edge_k = -1;
        for (k = 0; k < n; k++)
            if (placed[seq[k]] && placed[seq[(k + 1) % n]]) { edge_k = k; break; }

        if (edge_k >= 0)
        {
            int    a = seq[edge_k], b = seq[(edge_k + 1) % n];
            double ax = x[a], ay = y[a], bx = x[b], by = y[b];
            double L = chem_dist(ax, ay, bx, by);
            double mx = (ax + bx) / 2.0, my = (ay + by) / 2.0;
            double ux = -(by - ay) / L, uy = (bx - ax) / L;
            double Re = (L > 1e-6) ? (L / 2.0) / sin(M_PI / n) : R;
            double h = sqrt(fmax(0.0, Re * Re - L * L / 4.0));
            double best_score = -1e9;
            double best_x[CHEM_MAX_ATOMS], best_y[CHEM_MAX_ATOMS];
            int    side;

            for (side = -1; side <= 1; side += 2)
            {
                double cx = mx + side * ux * h, cy = my + side * uy * h;
                double angA = atan2(ay - cy, ax - cx);
                double angB = atan2(by - cy, bx - cx);
                double delta = remainder(angB - angA, CHEM_TWO_PI);
                double dir = (delta >= 0.0) ? 1.0 : -1.0;
                double tx[CHEM_MAX_ATOMS], ty[CHEM_MAX_ATOMS];
                double score = 1e9;

                for (k = 0; k < n; k++)
                {
                    int a2 = seq[(edge_k + k) % n];
                    double ang = angA + dir * CHEM_TWO_PI * k / n;
                    tx[a2] = cx + Re * cos(ang);
                    ty[a2] = cy + Re * sin(ang);
                }
                for (k = 0; k < n; k++)
                {
                    int a2 = seq[k];
                    if (placed[a2] && a2 != a && a2 != b) continue;
                    for (i = 0; i < m->n_atoms; i++)
                    {
                        if (!placed[i] || chem_ring_contains(m, r, i)) continue;
                        score = fmin(score, chem_dist(tx[a2], ty[a2], x[i], y[i]));
                    }
                }
                if (score == 1e9) score = 0.0;
                if (score > best_score)
                {
                    best_score = score;
                    memcpy(best_x, tx, sizeof(tx));
                    memcpy(best_y, ty, sizeof(ty));
                }
            }
            for (k = 0; k < n; k++)
            {
                int a2 = seq[k];
                if (!placed[a2]) { x[a2] = best_x[a2]; y[a2] = best_y[a2]; placed[a2] = 1; }
            }
            return;
        }
    }

    /* One shared atom (spiro or one-point attachment). */
    for (k = 0; k < n; k++) if (placed[seq[k]]) { anchor = k; break; }
    if (anchor >= 0)
    {
        int    aa = seq[anchor];
        double best_score = -1e9;
        double best_x[CHEM_MAX_ATOMS], best_y[CHEM_MAX_ATOMS];
        int    orient, step;

        for (orient = -1; orient <= 1; orient += 2)
        {
            for (step = 0; step < 32; step++)
            {
                double ang = CHEM_TWO_PI * step / 32.0;
                double cx = x[aa] + R * cos(ang), cy = y[aa] + R * sin(ang);
                double ang0 = atan2(y[aa] - cy, x[aa] - cx);
                double tx[CHEM_MAX_ATOMS], ty[CHEM_MAX_ATOMS];
                double score = 1e9;

                for (k = 0; k < n; k++)
                {
                    int a2 = seq[(anchor + k) % n];
                    double a = ang0 + orient * CHEM_TWO_PI * k / n;
                    tx[a2] = cx + R * cos(a);
                    ty[a2] = cy + R * sin(a);
                }
                for (k = 1; k < n; k++)
                {
                    int a2 = seq[(anchor + k) % n];
                    for (i = 0; i < m->n_atoms; i++)
                        if (placed[i] && i != aa)
                            score = fmin(score, chem_dist(tx[a2], ty[a2], x[i], y[i]));
                }
                if (score == 1e9) score = 0.0;
                if (score > best_score)
                {
                    best_score = score;
                    memcpy(best_x, tx, sizeof(tx));
                    memcpy(best_y, ty, sizeof(ty));
                }
            }
        }
        for (k = 0; k < n; k++)
        {
            int a2 = seq[k];
            if (!placed[a2]) { x[a2] = best_x[a2]; y[a2] = best_y[a2]; placed[a2] = 1; }
        }
        return;
    }
}

/*************************************************************
 * Function:    chem_layout
 * Input:       m (const ChemMol*), x, y (double*) — receive coordinates
 * Output:      void
 * Description: Ring-aware 2D layout, stored as coordinates in the
 *              molecule's own units (bond length 1.7).  Mathrix only
 *              scales and draws these.
 **************************************************************/
static void chem_layout(const ChemMol *m, double *x, double *y)
{
    int    placed[CHEM_MAX_ATOMS] = { 0 };
    int    count = 0, i, j, r;
    double max_x = -1e9, cx = 0.0, cy = 0.0;

    for (i = 0; i < m->n_atoms; i++) { x[i] = 0.0; y[i] = 0.0; }

    for (r = 0; r < m->n_rings; r++)
    {
        double offset = 0.0;
        if (r > 0)
        {
            int has_placed = 0, k;
            for (k = 0; k < m->ring_len[r]; k++)
                if (placed[m->rings[r][k]]) { has_placed = 1; break; }
            if (!has_placed) offset = max_x + 3.0;
        }
        chem_place_ring((ChemMol *)m, x, y, placed, r, offset);
        for (i = 0; i < m->n_atoms; i++)
            if (placed[i]) { count++; if (x[i] > max_x) max_x = x[i]; }
    }
    count = 0;
    for (i = 0; i < m->n_atoms; i++) if (placed[i]) count++;
    if (count == 0)
    {
        /* No rings: seed one atom and grow the skeleton from it. */
        x[0] = 0.0; y[0] = 0.0; placed[0] = 1; count = 1;
    }
    if (count > 0)
    {
        max_x = x[0];
        for (i = 0; i < m->n_atoms; i++) if (placed[i] && x[i] > max_x) max_x = x[i];
    }

    /* Place remaining atoms outward from placed atoms. */
    while (count < m->n_atoms)
    {
        int progress = 0;
        for (i = 0; i < m->n_atoms; i++)
        {
            if (!placed[i]) continue;
            for (j = 0; j < m->n_atoms; j++)
            {
                int     existing = 0, c, best_c = 0, sp2 = 0;
                double  dirs[CHEM_MAX_ATOMS], target, best_score = 1e18;
                double  bx = x[i] + CHEM_BOND_LEN, by = y[i];

                if (placed[j] || !m->adj[i][j]) continue;

                for (c = 0; c < m->n_atoms; c++)
                {
                    if (m->adj[i][c] && placed[c])
                        dirs[existing++] = atan2(y[c] - y[i], x[c] - x[i]);
                    if (m->adj[i][c] > 1) sp2 = 1;
                }

                if (existing == 0) target = 0.0;
                else if (existing == 1) target = (sp2 ? 120.0 : 109.5) * M_PI / 180.0;
                else target = (CHEM_TWO_PI / (existing + 1));

                for (c = 0; c < 48; c++)
                {
                    double ang = CHEM_TWO_PI * c / 48.0;
                    double px = x[i] + CHEM_BOND_LEN * cos(ang);
                    double py = y[i] + CHEM_BOND_LEN * sin(ang);
                    double min_d = 1e9, min_ang = M_PI, ang_pen, coll = 0.0, score;
                    int    k;

                    for (k = 0; k < m->n_atoms; k++)
                    {
                        if (!placed[k] || k == i) continue;
                        min_d = fmin(min_d, chem_dist(px, py, x[k], y[k]));
                    }
                    if (min_d < 1.25) coll = 100.0 * (1.25 - min_d) * (1.25 - min_d);

                    for (k = 0; k < existing; k++)
                    {
                        double diff = fabs(remainder(ang - dirs[k], CHEM_TWO_PI));
                        min_ang = fmin(min_ang, diff);
                    }
                    ang_pen = (existing > 0) ? (min_ang - target) * (min_ang - target) : 0.0;
                    score = coll + 2.0 * ang_pen;
                    if (min_d < 0.75) score += 1000.0;
                    if (score < best_score)
                    {
                        best_score = score;
                        best_c = c;
                        bx = px; by = py;
                    }
                }
                x[j] = bx;
                y[j] = by;
                placed[j] = 1;
                count++;
                progress = 1;
                (void)best_c;
            }
        }

        if (!progress)
        {
            /* Isolated atom or disconnected fragment: put it in a row. */
            double px = 0.0;
            for (i = 0; i < m->n_atoms; i++)
                if (placed[i] && x[i] > px) px = x[i];
            for (i = 0; i < m->n_atoms; i++)
            {
                if (placed[i]) continue;
                px += 2.4;
                x[i] = px;
                y[i] = 0.0;
                placed[i] = 1;
                count++;
            }
        }
    }

    /* Centre the whole picture on zero. */
    cx = cy = 0.0;
    for (i = 0; i < m->n_atoms; i++) { cx += x[i]; cy += y[i]; }
    cx /= m->n_atoms; cy /= m->n_atoms;
    for (i = 0; i < m->n_atoms; i++) { x[i] -= cx; y[i] -= cy; }
}

/* ═══════════════════════════════════════════════════════════
   STORE RESULTS
   ═══════════════════════════════════════════════════════════ */

static Matrix *chem_vec_mat(const double *v, int n)
{
    Matrix *mat;
    int     i;
    if (n <= 0) n = 1;
    mat = mat_new(n, 1);
    if (!mat) return NULL;
    for (i = 0; i < n; i++) mat->data[i] = v ? v[i] : 0.0;
    return mat;
}

static void chem_store_mol(const ChemMol *m, const char *prefix,
                           const double *x, const double *y)
{
    char    name[64];
    Matrix *info, *bonds, *xy, *rb, *ra;
    int     i;

    info = mat_new(m->n_atoms, 3);
    for (i = 0; i < m->n_atoms; i++)
    {
        info->data[i * 3 + 0] = m->z[i];
        info->data[i * 3 + 1] = m->aromatic[i];
        info->data[i * 3 + 2] = m->charge[i];
    }
    snprintf(name, sizeof(name), "%s_info", prefix);
    set_mat_var(name, info);

    bonds = mat_new(m->n_bonds > 0 ? m->n_bonds : 1, 3);
    for (i = 0; i < m->n_bonds; i++)
    {
        bonds->data[i * 3 + 0] = m->bonds[i].a;
        bonds->data[i * 3 + 1] = m->bonds[i].b;
        bonds->data[i * 3 + 2] = m->bonds[i].order;
    }
    snprintf(name, sizeof(name), "%s_bonds", prefix);
    set_mat_var(name, bonds);

    xy = mat_new(m->n_atoms, 2);
    for (i = 0; i < m->n_atoms; i++)
    {
        xy->data[i * 2 + 0] = x[i];
        xy->data[i * 2 + 1] = y[i];
    }
    snprintf(name, sizeof(name), "%s_xy", prefix);
    set_mat_var(name, xy);

    if (strcmp(prefix, "chem") == 0)
    {
        rb = mat_new(m->n_bonds > 0 ? m->n_bonds : 1, 1);
        for (i = 0; i < m->n_bonds; i++) rb->data[i] = m->ring_bond[i];
        set_mat_var("chem_ring_bond", rb);

        ra = mat_new(m->n_atoms, 1);
        for (i = 0; i < m->n_atoms; i++) ra->data[i] = m->ring_atom[i];
        set_mat_var("chem_ring_atom", ra);
    }
}

static void chem_clear_query_mats(void)
{
    /* no delete helper exists in the matrix store; just leave old values.
       Mathrix only reads query matrices in the modes that write them. */
}

/* ═══════════════════════════════════════════════════════════
   USAGE AND REPORT HELPERS
   ═══════════════════════════════════════════════════════════ */

static void chem_usage(void)
{
    printf(
        "\n  Chemistry graph tools\n"
        "  ──────────────────────────────────────────────────────────\n"
        "  chem smiles=<SMILES> [action=draw|rings|path|substructure|canonical|map]\n"
        "       [query=<SMILES>] [from=<atom>] [to=<atom>]\n"
        "\n"
        "  draw         Show the molecule with a ring-aware 2D layout\n"
        "  rings        Smallest set of smallest rings (SSSR)\n"
        "  path         Shortest path by BFS, default from atom 0 to the last atom\n"
        "  substructure Find query inside smiles (query= required)\n"
        "  canonical    Canonical labels by equitable refinement\n"
        "  map          Maximum common atom mapping (query= required)\n"
        "\n"
        "  Atoms count from 0 in from= and to=.  Reports count from 1.\n"
        "  -> $chem_natoms $chem_nbonds $chem_nrings $chem_mode\n"
        "  -> $chem_info $chem_bonds $chem_xy $chem_ring_bond $chem_ring_atom\n"
        "  -> action results: $chem_path $chem_match $chem_rank $chem_map\n"
        "  ──────────────────────────────────────────────────────────\n\n");
}

static void chem_print_path(const ChemMol *m, const int *path, int len)
{
    int i;
    printf("  Shortest path (%d bonds): ", len > 0 ? len - 1 : 0);
    for (i = 0; i < len; i++)
    {
        if (i) printf(" -> ");
        printf("%s%d", chem_symbol(m->z[path[i]]), path[i] + 1);
        if (m->aromatic[path[i]]) printf("(ar)");
    }
    printf("\n");
}

/* ═══════════════════════════════════════════════════════════
   PUBLIC — run_chem
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    run_chem
 * Input:       args (const char*) — everything after "chem"
 * Output:      void — prints report, stores variables
 **************************************************************/
void run_chem(const char *args)
{
    ChemMol target, query;
    int     have_query = 0;
    char    smiles[512] = { 0 }, query_smiles[512] = { 0 }, action[32] = "draw";
    char    err[160] = { 0 };
    char    name[64];
    int     mode = 0, from = -1, to = -1, found = 0;
    double  from_d = 0.0, to_d = 0.0;
    double  x[CHEM_MAX_ATOMS], y[CHEM_MAX_ATOMS];
    double  qx[CHEM_MAX_ATOMS], qy[CHEM_MAX_ATOMS];
    int     path[CHEM_MAX_ATOMS], path_len = 0;
    int     rank[CHEM_MAX_ATOMS];
    int     match_count = 0, map_size = 0, canon_full = 0;
    int     pairs[CHEM_MAX_ATOMS * 2];
    int     i;
    Matrix *mat;

    while (*args && isspace((unsigned char)*args)) args++;
    if (*args == '?') { chem_usage(); return; }

    /* ── settings ── */
    if (!parse_named_string_param(args, "smiles", smiles, sizeof(smiles)))
    {
        printf("  chem: Give a molecule, for example  chem smiles=c1ccccc1\n");
        printf("  chem ?  for the full command\n");
        return;
    }
    parse_named_string_param(args, "query",  query_smiles, sizeof(query_smiles));
    parse_named_string_param(args, "action", action, sizeof(action));

    if (strcmp(action, "rings") == 0)             mode = 1;
    else if (strcmp(action, "path") == 0)         mode = 2;
    else if (strcmp(action, "substructure") == 0) mode = 3;
    else if (strcmp(action, "canonical") == 0)    mode = 4;
    else if (strcmp(action, "map") == 0)          mode = 5;
    else if (strcmp(action, "draw") == 0)         mode = 0;
    else
    {
        printf("  chem: action must be draw, rings, path, substructure, canonical or map\n");
        return;
    }

    /* ── target molecule ── */
    if (!chem_parse_smiles(smiles, &target, err, sizeof(err)))
    {
        printf("  chem: I could not read the SMILES: %s\n", err);
        return;
    }

    chem_perceive_rings(&target);
    chem_layout(&target, x, y);
    chem_store_mol(&target, "chem", x, y);

    /* ── query molecule, if given ── */
    if (query_smiles[0])
    {
        if (!chem_parse_smiles(query_smiles, &query, err, sizeof(err)))
        {
            printf("  chem: I could not read query=: %s\n", err);
            return;
        }
        have_query = 1;
        chem_perceive_rings(&query);
        chem_layout(&query, qx, qy);
        chem_store_mol(&query, "chem_q", qx, qy);
    }

    /* ── action ── */
    if (mode == 2)
    {
        found = 0;
        parse_named_param(args, "from", &from_d, &found);
        from = found ? (int)from_d : 0;
        found = 0;
        parse_named_param(args, "to", &to_d, &found);
        to = found ? (int)to_d : target.n_atoms - 1;
        if (from < 0 || to < 0 || from >= target.n_atoms || to >= target.n_atoms)
        {
            printf("  chem: from and to must be atom numbers 0 to %d\n",
                   target.n_atoms - 1);
            from = 0;
            to = target.n_atoms - 1;
        }
        path_len = chem_shortest_path(&target, from, to, path);
    }
    else if (mode == 3)
    {
        if (!have_query)
        {
            printf("  chem: substructure needs query=<SMILES>\n");
        }
        else
        {
            ChemSub cs;
            memset(&cs, 0, sizeof(cs));
            cs.target = &target;
            cs.query  = &query;
            for (i = 0; i < CHEM_MAX_ATOMS; i++) cs.map[i] = -1;
            chem_query_order(&query, cs.order);
            chem_sub_search(&cs, 0);
            match_count = cs.count;
            if (cs.have_first)
            {
                mat = mat_new(query.n_atoms, 1);
                for (i = 0; i < query.n_atoms; i++)
                    mat->data[i] = cs.first_map[i];
                set_mat_var("chem_match", mat);
            }
            else
            {
                mat = mat_new(1, 1);
                mat->data[0] = -1.0;
                set_mat_var("chem_match", mat);
            }
        }
    }
    else if (mode == 4)
    {
        canon_full = chem_canonical_labels(&target, rank);
    }
    else if (mode == 5)
    {
        if (!have_query)
        {
            printf("  chem: atom mapping needs query=<SMILES>\n");
        }
        else
        {
            map_size = chem_atom_map(&target, &query, pairs);
            if (map_size > 0)
            {
                mat = mat_new(map_size, 2);
                for (i = 0; i < map_size; i++)
                {
                    mat->data[i * 2 + 0] = pairs[i * 2];
                    mat->data[i * 2 + 1] = pairs[i * 2 + 1];
                }
            }
            else
            {
                mat = mat_new(1, 2);
                mat->data[0] = -1.0;
                mat->data[1] = -1.0;
            }
            set_mat_var("chem_map", mat);
        }
    }

    /* ── store action results ── */
    if (mode == 2)
    {
        if (path_len > 0)
        {
            double pv[CHEM_MAX_ATOMS];
            for (i = 0; i < path_len; i++) pv[i] = path[i];
            mat = chem_vec_mat(pv, path_len);
        }
        else
        {
            mat = mat_new(1, 1);
            mat->data[0] = -1.0;
        }
        set_mat_var("chem_path", mat);
    }
    if (mode == 4)
    {
        double rv[CHEM_MAX_ATOMS];
        for (i = 0; i < target.n_atoms; i++) rv[i] = rank[i];
        mat = chem_vec_mat(rv, target.n_atoms);
        set_mat_var("chem_rank", mat);
    }

    set_var("chem_natoms", target.n_atoms);
    set_var("chem_nbonds", target.n_bonds);
    set_var("chem_nrings", target.n_rings);
    if (have_query)
    {
        set_var("chem_q_natoms", query.n_atoms);
        set_var("chem_q_nbonds", query.n_bonds);
    }
    set_var("chem_mode", mode);
    set_var("chem_path_len", path_len);
    set_var("chem_match_count", match_count);
    set_var("chem_map_size", map_size);

    /* ── report ── */
    printf("\n  Chemistry — %s\n", smiles);
    printf("  ──────────────────────────────────────────────────────────\n");
    printf("  Atoms: %d   Bonds: %d   Rings (SSSR): %d\n",
           target.n_atoms, target.n_bonds, target.n_rings);

    if (mode == 1)
    {
        int r;
        if (target.n_rings == 0) printf("  This molecule has no rings.\n");
        for (r = 0; r < target.n_rings; r++)
        {
            int k;
            printf("  Ring %d (%d atoms): ", r + 1, target.ring_len[r]);
            for (k = 0; k < target.ring_len[r]; k++)
            {
                int a = target.rings[r][k];
                if (k) printf(" - ");
                printf("%s%d", chem_symbol(target.z[a]), a + 1);
            }
            printf("\n");
        }
    }
    else if (mode == 2)
    {
        if (path_len > 0) chem_print_path(&target, path, path_len);
        else printf("  No path between atom %d and atom %d.\n", from + 1, to + 1);
    }
    else if (mode == 3)
    {
        if (!have_query)
            printf("  Add query=<SMILES> to search for a substructure.\n");
        else if (match_count == 0)
            printf("  No substructure match found for %s.\n", query_smiles);
        else
        {
            printf("  Substructure matches: %d%s\n",
                   match_count, match_count >= CHEM_MAX_MATCHES ? " or more" : "");
            printf("  First match (query atom -> target atom): ");
            mat = get_mat_var("chem_match");
            if (mat)
                for (i = 0; i < query.n_atoms; i++)
                {
                    int ta = (int)mat->data[i];
                    if (i) printf(", ");
                    printf("%s%d -> %s%d", chem_symbol(query.z[i]), i + 1,
                           ta >= 0 ? chem_symbol(target.z[ta]) : "?",
                           ta >= 0 ? ta + 1 : 0);
                }
            printf("\n");
        }
    }
    else if (mode == 4)
    {
        printf("  Canonical labels%s:\n", canon_full ? "" : " (symmetry classes; very symmetric or large molecule)");
        for (i = 0; i < target.n_atoms; i++)
        {
            if (i && i % 8 == 0) printf("\n");
            else if (i) printf("   ");
            printf("%s%d=%d", chem_symbol(target.z[i]), i + 1, rank[i]);
        }
        printf("\n");
    }
    else if (mode == 5)
    {
        if (!have_query)
            printf("  Add query=<SMILES> to map atoms between two molecules.\n");
        else if (map_size == 0)
            printf("  No common atom mapping found between %s and %s.\n",
                   smiles, query_smiles);
        else
        {
            printf("  Common atoms mapped: %d\n", map_size);
            for (i = 0; i < map_size; i++)
            {
                int a = pairs[i * 2], b = pairs[i * 2 + 1];
                printf("    smiles %s%d <-> query %s%d\n",
                       chem_symbol(target.z[a]), a + 1,
                       chem_symbol(query.z[b]), b + 1);
            }
        }
    }
    else
    {
        printf("  Coordinates ready.  Open the Plot window in Mathrix to draw it.\n");
    }

    printf("  ──────────────────────────────────────────────────────────\n");
    printf("  Stored: $chem_natoms $chem_nbonds $chem_nrings $chem_info $chem_bonds $chem_xy\n");
    printf("  Mathrix draw data: $chem_ring_bond $chem_ring_atom\n");
    (void)name; (void)chem_clear_query_mats;
}
