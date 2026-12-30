/* =============================================================================
 * File:         chem_lab.c
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-30
 * Description:  Chemistry lab graphics calculations for Calc.
 *               No drawing here — Mathrix reads the stored $* variables.
 * ============================================================================= */

#include "chem_lab.h"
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

#define LAB_R      8.314462618
#define LAB_F      96485.33212
#define LAB_KW     1.0e-14

/* ═══════════════════════════════════════════════════════════
   HELPERS
   ═══════════════════════════════════════════════════════════ */

static void lab_store_vec(const char *name, const double *v, int n)
{
    Matrix *m = mat_new(n > 0 ? n : 1, 1);
    int     i;
    if (!m) return;
    for (i = 0; i < n; i++) m->data[i] = v[i];
    set_mat_var(name, m);
}

static int lab_param(const char *args, const char *key, double *out,
                     double def, int *found)
{
    int got = 0;
    parse_named_param(args, key, out, &got);
    if (!got) *out = def;
    if (found) *found = got;
    return got;
}

static double lab_pow10(double x) { return pow(10.0, x); }

/* ═══════════════════════════════════════════════════════════
   TITRATION — monoprotic acid against monoprotic base
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    lab_titration_pH
 * Input:       ca, cb (double) — mixed analytical concentrations, mol/L
 *              ka, kb (double) — acid Ka and base Kb; huge = strong
 * Output:      double — pH from charge balance
 **************************************************************/
static double lab_titration_pH(double ca, double cb, double ka, double kb)
{
    double lo = 0.0, hi = 14.0;
    int    it;

    for (it = 0; it < 90; it++)
    {
        double pH = (lo + hi) / 2.0;
        double H = pow(10.0, -pH);
        double OH = LAB_KW / H;
        double alpha_a = ka / (ka + H);
        double alpha_b = H / (H + LAB_KW / kb);
        double f = H + alpha_b * cb - OH - alpha_a * ca;
        if (f > 0.0) lo = pH; else hi = pH;
    }
    return (lo + hi) / 2.0;
}

void run_titration(const char *args)
{
    char   acid[16] = "weak", base[16] = "strong";
    double Ca = 0.1, Cb = 0.1, Va = 25.0, Ka = 1.8e-5, Kb = 1.8e-5, Vmax = 50.0;
    double V[161], pH[161];
    double equiv;
    int    i, n = 0;
    double step;

    parse_named_string_param(args, "acid", acid, sizeof(acid));
    parse_named_string_param(args, "base", base, sizeof(base));
    lab_param(args, "Ca", &Ca, 0.1, NULL);
    lab_param(args, "Cb", &Cb, 0.1, NULL);
    lab_param(args, "Va", &Va, 25.0, NULL);
    lab_param(args, "Ka", &Ka, 1.8e-5, NULL);
    lab_param(args, "Kb", &Kb, 1.8e-5, NULL);
    lab_param(args, "Vmax", &Vmax, 50.0, NULL);

    if (Ca <= 0.0 || Cb <= 0.0 || Va <= 0.0 || Vmax <= 0.0 || Ka <= 0.0 || Kb <= 0.0)
    {
        printf("  titration: Ca, Cb, Va, Vmax, Ka and Kb must be above zero\n");
        return;
    }

    equiv = Ca * Va / Cb;
    step = Vmax / 160.0;
    for (i = 0; i < 161; i++)
    {
        double vb = i * step;
        double total = Va + vb;
        double ca = Ca * Va / total;
        double cb = Cb * vb / total;
        double ka = (strcmp(acid, "strong") == 0) ? 1.0e6 : Ka;
        double kb = (strcmp(base, "strong") == 0) ? 1.0e6 : Kb;
        V[i]  = vb;
        pH[i] = lab_titration_pH(ca, cb, ka, kb);
        n = i + 1;
    }

    lab_store_vec("tit_V", V, n);
    lab_store_vec("tit_pH", pH, n);
    set_var("tit_n", n);
    set_var("tit_equiv", equiv);
    set_var("tit_start_pH", pH[0]);
    set_var("tit_end_pH", pH[n - 1]);

    printf("\n  Titration — %s acid against %s base\n", acid, base);
    printf("  Acid: Ca=%g M, Va=%g mL   Base: Cb=%g M\n", Ca, Va, Cb);
    printf("  Equivalence volume: %.3g mL\n", equiv);
    printf("  Start pH: %.2f   End pH: %.2f\n", pH[0], pH[n - 1]);
    printf("  Curve stored in $tit_V and $tit_pH\n\n");
}

/* ═══════════════════════════════════════════════════════════
   KINETICS — order 0, 1, or 2
   ═══════════════════════════════════════════════════════════ */

void run_kinetics(const char *args)
{
    double order_d = 1.0, k = 0.1, C0 = 1.0, tmax = 10.0;
    double t[161], C[161], rate[161], half = -1.0;
    int    i, order, n = 161;

    lab_param(args, "order", &order_d, 1.0, NULL);
    lab_param(args, "k", &k, 0.1, NULL);
    lab_param(args, "C0", &C0, 1.0, NULL);
    lab_param(args, "tmax", &tmax, 10.0, NULL);
    order = (int)(order_d + 0.5);
    if (order < 0 || order > 2 || k < 0.0 || C0 <= 0.0 || tmax <= 0.0)
    {
        printf("  kinetics: order must be 0, 1 or 2; k >= 0; C0 and tmax > 0\n");
        return;
    }

    for (i = 0; i < n; i++)
    {
        double tt = tmax * i / (n - 1);
        double c;
        t[i] = tt;
        if (order == 0)      c = fmax(0.0, C0 - k * tt);
        else if (order == 1) c = C0 * exp(-k * tt);
        else                 c = C0 / (1.0 + k * C0 * tt);
        C[i] = c;
        rate[i] = k * pow(c, order);
    }
    if (k > 0.0)
    {
        if (order == 0)      half = C0 / (2.0 * k);
        else if (order == 1) half = log(2.0) / k;
        else                 half = 1.0 / (k * C0);
    }

    lab_store_vec("kin_t", t, n);
    lab_store_vec("kin_C", C, n);
    lab_store_vec("kin_rate", rate, n);
    set_var("kin_n", n);
    set_var("kin_half", half);
    set_var("kin_Cend", C[n - 1]);

    printf("\n  Kinetics — order %d\n", order);
    printf("  k=%g, C0=%g, tmax=%g\n", k, C0, tmax);
    if (half >= 0.0) printf("  Half-life: %.4g\n", half);
    printf("  Curve stored in $kin_t and $kin_C\n\n");
}

/* ═══════════════════════════════════════════════════════════
   REACTION ENERGY PROFILE
   ═══════════════════════════════════════════════════════════ */

void run_reaction(const char *args)
{
    double Ea = 50.0, dH = -20.0;
    char   cat[16] = "no";
    double s[161], E[161], Ea_used, barrier;
    int    i, n = 161;

    lab_param(args, "Ea", &Ea, 50.0, NULL);
    lab_param(args, "dH", &dH, -20.0, NULL);
    parse_named_string_param(args, "catalyst", cat, sizeof(cat));
    if (Ea <= 0.0)
    {
        printf("  reaction: activation energy Ea must be above zero\n");
        return;
    }
    Ea_used = (strcmp(cat, "yes") == 0) ? Ea * 0.6 : Ea;
    barrier = fmax(0.0, Ea_used - dH / 2.0);

    for (i = 0; i < n; i++)
    {
        double x = (double)i / (n - 1);
        s[i] = x;
        E[i] = dH * x + 4.0 * barrier * x * (1.0 - x);
    }

    lab_store_vec("rxn_s", s, n);
    lab_store_vec("rxn_E", E, n);
    set_var("rxn_n", n);
    set_var("rxn_Ea", Ea_used);
    set_var("rxn_dH", dH);
    set_var("rxn_Epeak", Ea_used);

    printf("\n  Reaction energy profile\n");
    printf("  Ea=%g kJ/mol, dH=%g kJ/mol, catalyst=%s\n", Ea, dH, cat);
    printf("  Activation energy used: %.3g kJ/mol\n", Ea_used);
    printf("  Curve stored in $rxn_s and $rxn_E\n\n");
}

/* ═══════════════════════════════════════════════════════════
   MAXWELL-BOLTZMANN SPEED DISTRIBUTION
   ═══════════════════════════════════════════════════════════ */

void run_maxwell(const char *args)
{
    double T = 298.15, M = 28.97;
    double v[241], f[241], Mkg, vp, vmax, vrms, vavg, factor;
    int    i, n = 241;

    lab_param(args, "T", &T, 298.15, NULL);
    lab_param(args, "M", &M, 28.97, NULL);
    if (T <= 0.0 || M <= 0.0)
    {
        printf("  maxwell: temperature T and molar mass M must be above zero\n");
        return;
    }

    Mkg  = M / 1000.0;
    vp   = sqrt(2.0 * LAB_R * T / Mkg);
    vrms = sqrt(3.0 * LAB_R * T / Mkg);
    vavg = sqrt(8.0 * LAB_R * T / (M_PI * Mkg));
    vmax = 4.0 * vp;
    factor = 4.0 * M_PI * pow(Mkg / (2.0 * M_PI * LAB_R * T), 1.5);

    for (i = 0; i < n; i++)
    {
        double speed = vmax * i / (n - 1);
        v[i] = speed;
        f[i] = factor * speed * speed * exp(-Mkg * speed * speed / (2.0 * LAB_R * T));
    }

    lab_store_vec("max_v", v, n);
    lab_store_vec("max_f", f, n);
    set_var("max_n", n);
    set_var("max_vp", vp);
    set_var("max_vrms", vrms);
    set_var("max_vavg", vavg);

    printf("\n  Maxwell-Boltzmann speed distribution\n");
    printf("  T=%g K, M=%g g/mol\n", T, M);
    printf("  Most probable speed: %.4g m/s\n", vp);
    printf("  Average speed: %.4g m/s   RMS speed: %.4g m/s\n", vavg, vrms);
    printf("  Curve stored in $max_v and $max_f\n\n");
}

/* ═══════════════════════════════════════════════════════════
   PHASE DIAGRAM — water or CO2
   ═══════════════════════════════════════════════════════════ */

void run_phase(const char *args)
{
    char   sub[16] = "water";
    double Tt, Pt, Tc, Pc, B, Bsub, slope;
    double vapT[121], vapP[121], subT[81], subP[81], meltT[41], meltP[41];
    int    i;

    parse_named_string_param(args, "substance", sub, sizeof(sub));
    if (strcmp(sub, "co2") == 0)
    {
        Tt = 216.6; Pt = 5.18e5; Tc = 304.1; Pc = 7.38e6;
        slope = 4.0;
        set_var("phase_kind", 0);
    }
    else
    {
        snprintf(sub, sizeof(sub), "water");
        Tt = 273.16; Pt = 611.7; Tc = 647.1; Pc = 22.064e6;
        slope = -1.2;
        set_var("phase_kind", 1);
    }

    B = log(Pc / Pt) / (1.0 / Tt - 1.0 / Tc);
    Bsub = B * 1.12;

    for (i = 0; i < 121; i++)
    {
        double T = Tt + (Tc - Tt) * i / 120.0;
        vapT[i] = T;
        vapP[i] = exp(log(Pt) + B * (1.0 / Tt - 1.0 / T));
    }
    for (i = 0; i < 81; i++)
    {
        double T = 0.65 * Tt + (0.35 * Tt) * i / 80.0;
        subT[i] = T;
        subP[i] = exp(log(Pt) + Bsub * (1.0 / Tt - 1.0 / T));
    }
    for (i = 0; i < 41; i++)
    {
        double logp = log10(Pt) + (log10(Pc * 100.0) - log10(Pt)) * i / 40.0;
        meltP[i] = pow(10.0, logp);
        meltT[i] = Tt + slope * (logp - log10(Pt));
    }

    lab_store_vec("phase_vap_T", vapT, 121);
    lab_store_vec("phase_vap_P", vapP, 121);
    lab_store_vec("phase_sub_T", subT, 81);
    lab_store_vec("phase_sub_P", subP, 81);
    lab_store_vec("phase_melt_T", meltT, 41);
    lab_store_vec("phase_melt_P", meltP, 41);
    set_var("phase_Tt", Tt);
    set_var("phase_Pt", Pt);
    set_var("phase_Tc", Tc);
    set_var("phase_Pc", Pc);

    printf("\n  Phase diagram — %s\n", sub);
    printf("  Triple point: %.1f K, %.4g Pa\n", Tt, Pt);
    printf("  Critical point: %.1f K, %.4g Pa\n", Tc, Pc);
    printf("  Curves stored in $phase_vap_*, $phase_sub_*, $phase_melt_*\n\n");
}

/* ═══════════════════════════════════════════════════════════
   ELECTROCHEMISTRY — Nernst equation
   ═══════════════════════════════════════════════════════════ */

void run_electrochem(const char *args)
{
    double E0 = 1.10, n_e = 2.0, T = 298.15, lqmin = -6.0, lqmax = 6.0;
    double lq[201], E[201], slope;
    int    i, n = 201;

    lab_param(args, "E0", &E0, 1.10, NULL);
    lab_param(args, "n", &n_e, 2.0, NULL);
    lab_param(args, "T", &T, 298.15, NULL);
    lab_param(args, "logQmin", &lqmin, -6.0, NULL);
    lab_param(args, "logQmax", &lqmax, 6.0, NULL);
    if (n_e <= 0.0 || T <= 0.0 || lqmax <= lqmin)
    {
        printf("  electrochem: n and T must be above zero, and logQmax > logQmin\n");
        return;
    }

    slope = LAB_R * T / (n_e * LAB_F);
    for (i = 0; i < n; i++)
    {
        double x = lqmin + (lqmax - lqmin) * i / (n - 1);
        lq[i] = x;
        E[i] = E0 - slope * log(lab_pow10(x));
    }

    lab_store_vec("ec_logQ", lq, n);
    lab_store_vec("ec_E", E, n);
    set_var("ec_n", n);
    set_var("ec_slope", slope);
    set_var("ec_Emin", E[n - 1]);
    set_var("ec_Emax", E[0]);

    printf("\n  Electrochemistry — Nernst equation\n");
    printf("  E0=%g V, n=%g, T=%g K\n", E0, n_e, T);
    printf("  Slope: %.4g V per decade of Q\n", slope * log(10.0));
    printf("  E at Qmin: %.4g V   E at Qmax: %.4g V\n", E[n - 1], E[0]);
    printf("  Curve stored in $ec_logQ and $ec_E\n\n");
}

/* ═══════════════════════════════════════════════════════════
   SPECTRUM — stick peaks from comma-separated lists
   ═══════════════════════════════════════════════════════════ */

static int lab_csv_doubles(const char *text, double *out, int max)
{
    int    n = 0;
    const char *p = text;
    while (*p && n < max)
    {
        char *end;
        double v;
        while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
        if (!*p) break;
        v = strtod(p, &end);
        if (end == p) break;
        out[n++] = v;
        p = end;
    }
    return n;
}

void run_spectrum(const char *args)
{
    char   kind[16] = "mass";
    char   peaks_s[256] = "15,29,45,77,105";
    char   heights_s[256] = "10,25,15,100,60";
    double x[64], y[64], max_y = 0.0;
    int    i, nx, ny, nkind = 0;

    parse_named_string_param(args, "kind", kind, sizeof(kind));
    parse_named_string_param(args, "peaks", peaks_s, sizeof(peaks_s));
    parse_named_string_param(args, "heights", heights_s, sizeof(heights_s));
    if (strcmp(kind, "ir") == 0)       nkind = 1;
    else if (strcmp(kind, "nmr") == 0) nkind = 2;

    nx = lab_csv_doubles(peaks_s, x, 64);
    ny = lab_csv_doubles(heights_s, y, 64);
    if (nx <= 0)
    {
        printf("  spectrum: peaks must be a comma-separated list, for example 15,29,45\n");
        return;
    }
    for (i = 0; i < nx; i++)
    {
        if (i >= ny) y[i] = 100.0;
        if (y[i] < 0.0) y[i] = 0.0;
        if (y[i] > max_y) max_y = y[i];
    }
    if (max_y <= 0.0) max_y = 1.0;

    lab_store_vec("spec_x", x, nx);
    lab_store_vec("spec_y", y, nx);
    set_var("spec_n", nx);
    set_var("spec_max", max_y);
    set_var("spec_kind", nkind);

    printf("\n  Spectrum — %s\n", kind);
    printf("  Peaks: %d\n", nx);
    for (i = 0; i < nx; i++) printf("    %.6g : %.6g\n", x[i], y[i]);
    printf("  Peaks stored in $spec_x and $spec_y\n\n");
}

/* ═══════════════════════════════════════════════════════════
   ATOMIC ELECTRON SHELLS
   ═══════════════════════════════════════════════════════════ */

void run_atomic(const char *args)
{
    static const int cap[] = { 2, 2, 6, 2, 6, 2, 10, 6, 2, 10, 6, 2, 14, 10, 6, 2, 14, 10, 6 };
    static const int nshell[] = { 1, 2, 2, 3, 3, 4, 3, 4, 5, 4, 5, 6, 4, 5, 6, 7, 5, 6, 7 };
    double Zd = 6.0;
    int    Z, i, left, shell[8] = { 0 }, nsh = 0;
    double shell_d[8];

    lab_param(args, "Z", &Zd, 6.0, NULL);
    Z = (int)(Zd + 0.5);
    if (Z < 1) Z = 1;
    if (Z > 54) Z = 54;
    left = Z;
    for (i = 0; i < (int)(sizeof(cap) / sizeof(cap[0])) && left > 0; i++)
    {
        int put = left < cap[i] ? left : cap[i];
        shell[nshell[i] - 1] += put;
        if (nshell[i] > nsh) nsh = nshell[i];
        left -= put;
    }

    for (i = 0; i < nsh; i++) shell_d[i] = (double)shell[i];
    lab_store_vec("atom_shells", shell_d, nsh);
    set_var("atom_Z", Z);
    set_var("atom_nshells", nsh);

    printf("\n  Atomic electron shells — Z=%d\n  ", Z);
    for (i = 0; i < nsh; i++) printf("%s%d", i ? ", " : "", shell[i]);
    printf("\n  Shell counts stored in $atom_shells\n\n");
}

/* ═══════════════════════════════════════════════════════════
   PERIODIC TABLE HEATMAP
   ═══════════════════════════════════════════════════════════ */

static double lab_electronegativity(int Z)
{
    static const double en[55] = {
        0,
        2.20, 0, 0.98, 1.57, 2.04, 2.55, 3.04, 3.44, 3.98, 0,
        0.93, 1.31, 1.61, 1.90, 2.19, 2.58, 3.16, 0,
        0.82, 1.00, 1.36, 1.54, 1.63, 1.66, 1.55, 1.83, 1.88, 1.91, 1.90,
        1.65, 1.81, 2.01, 2.18, 2.55, 2.96, 0,
        0.82, 0.95, 1.22, 1.33, 1.60, 2.16, 1.90, 2.20, 2.28, 2.20, 1.93,
        1.69, 1.78, 1.96, 2.05, 2.10, 2.66, 0
    };
    if (Z < 1 || Z > 54) return 0.0;
    return en[Z];
}

/* Period and group (0-based column) for Z = 1..54. */
static int lab_periodic_col(int Z)
{
    static const int cols[55] = {
        0,
        0,17,
        0,1,12,13,14,15,16,17,
        0,1,12,13,14,15,16,17,
        0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,
        0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17
    };
    if (Z < 1 || Z > 54) return -1;
    return cols[Z];
}

static int lab_periodic_row(int Z)
{
    if (Z <= 2) return 0;
    if (Z <= 10) return 1;
    if (Z <= 18) return 2;
    if (Z <= 36) return 3;
    if (Z <= 54) return 4;
    return -1;
}

void run_periodic(const char *args)
{
    char   prop[32] = "electronegativity";
    Matrix *mz = mat_new(5, 18), *mv = mat_new(5, 18);
    int    i, j, Z, use_z = 0;
    double maxv = 0.0;

    parse_named_string_param(args, "property", prop, sizeof(prop));
    if (strcmp(prop, "atomic_number") == 0) use_z = 1;
    if (!mz || !mv) { mat_free(mz); mat_free(mv); return; }
    for (i = 0; i < 5; i++) for (j = 0; j < 18; j++)
    {
        mz->data[i * 18 + j] = 0.0;
        mv->data[i * 18 + j] = 0.0;
    }
    for (Z = 1; Z <= 54; Z++)
    {
        int r = lab_periodic_row(Z), c = lab_periodic_col(Z);
        double val = use_z ? (double)Z : lab_electronegativity(Z);
        if (r < 0 || c < 0) continue;
        mz->data[r * 18 + c] = (double)Z;
        mv->data[r * 18 + c] = val;
        if (val > maxv) maxv = val;
    }

    set_mat_var("periodic_Z", mz);
    set_mat_var("periodic_val", mv);
    set_var("periodic_prop", use_z ? 1 : 0);
    set_var("periodic_max", maxv);

    printf("\n  Periodic table heatmap — %s\n", prop);
    printf("  Elements 1 to 54, grid 5 x 18\n");
    printf("  Grid stored in $periodic_Z and $periodic_val\n\n");
}
