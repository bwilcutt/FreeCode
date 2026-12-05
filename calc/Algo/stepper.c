/* =============================================================================
 * File:         stepper.c
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-04
 * Description:  Two-phase hybrid stepping motor, open loop.  See stepper.h for
 *               the command and the variables it stores.
 *
 *               Motor model (Nr rotor teeth = steps per rev / 4, so one
 *               electrical turn is four full steps):
 *                 L diA/dt = vA - R iA + Km w sin(Nr th)
 *                 L diB/dt = vB - R iB - Km w cos(Nr th)
 *                 Te       = Km ( -iA sin(Nr th) + iB cos(Nr th) )
 *                 J dw/dt  = Te - B w - friction load
 *               With iA = I cos(q), iB = I sin(q) the torque is
 *               Km I sin(q - Nr th): the rotor is pulled toward the commanded
 *               electrical angle q, hardest when it lags 90 degrees, and it
 *               slips a whole tooth (four full steps) once it lags past 180.
 *
 *               Drive: each coil has a PI current loop — the shared PidCtl
 *               from pid.c — whose output is clamped to the supply, like a
 *               chopper H-bridge.  At speed, back-EMF and inductance eat the
 *               supply, the current can't follow, and torque falls away.
 *               That is what stalls steppers, and what this is here to show.
 *
 *               Km comes from the datasheet: holding torque is quoted with
 *               both phases on at rated current, a current vector of
 *               sqrt(2) * Irated, so Km = hold / (sqrt(2) * Irated).
 * ============================================================================= */

#include "stepper.h"
#include "pid.h"
#include "matrix.h"

/* ═══════════════════════════════════════════════════════════
   LIMITS
   ═══════════════════════════════════════════════════════════ */

#define STEP_MAX_RECORD   4000      /* samples kept for plotting/animation      */
#define STEP_MAX_STEPS    20000000  /* refuse runs longer than this many steps  */
#define STEP_MAX_SLIPS    2000      /* slip times kept                          */
#define STEP_TWO_PI       (2.0 * M_PI)
#define STEP_RPM          (60.0 / STEP_TWO_PI)   /* rad/s -> rpm                */
#define STEP_DEG          (180.0 / M_PI)

/* ═══════════════════════════════════════════════════════════
   MOTION PROFILE
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Struct:      StepProfile
 * Description: A move of D radians: ramp up for ta seconds, cruise
 *              at v, ramp down for ta.  The ramp is a straight line
 *              (trapezoid) or half a cosine (S-curve, no jerk spike
 *              at the corners).
 **************************************************************/
typedef struct
{
    double D;        /* distance, rad (always positive; dir carries the sign) */
    double dir;      /* +1 or -1                                             */
    double v;        /* cruise speed reached, rad/s                          */
    double ta;       /* ramp time, s                                         */
    double T;        /* whole move, s                                        */
    int    scurve;   /* 1 = S-curve ramps                                    */
} StepProfile;

/*************************************************************
 * Function:    step_profile_make
 * Input:       p (StepProfile*) — filled in
 *              D (double) — signed distance, rad
 *              vmax (double) — top speed, rad/s
 *              amax (double) — peak acceleration, rad/s²
 *              scurve (int) — 1 = S-curve ramps
 * Output:      void
 * Description: A short move never reaches vmax; the profile then
 *              becomes a triangle at the speed the distance allows.
 *              Both ramps cover v²/(2a) * k, with k = 1 for a
 *              trapezoid and pi/2 for the cosine (it starts gently,
 *              so it needs longer to get to the same speed).
 **************************************************************/
static void step_profile_make(StepProfile *p, double D, double vmax, double amax,
                              int scurve)
{
    double k = scurve ? M_PI / 2.0 : 1.0;

    p->dir    = (D < 0.0) ? -1.0 : 1.0;
    p->D      = fabs(D);
    p->scurve = scurve;
    p->v      = vmax;

    /* not enough room to get to vmax and back: settle for less */
    if (2.0 * k * p->v * p->v / (2.0 * amax) > p->D)
        p->v = sqrt(p->D * amax / k);

    p->ta = (p->v > 0.0) ? k * p->v / amax : 0.0;
    p->T  = (p->v > 0.0) ? 2.0 * p->ta + (p->D - p->v * p->ta) / p->v : 0.0;
}

/*************************************************************
 * Function:    step_ramp_pos / step_ramp_vel
 * Input:       p (const StepProfile*), t (double) — time into the ramp
 * Output:      double — distance / speed covered by the ramp so far
 **************************************************************/
static double step_ramp_pos(const StepProfile *p, double t)
{
    if (p->scurve)
        return 0.5 * p->v * (t - p->ta / M_PI * sin(M_PI * t / p->ta));
    return 0.5 * (p->v / p->ta) * t * t;
}

static double step_ramp_vel(const StepProfile *p, double t)
{
    if (p->scurve)
        return 0.5 * p->v * (1.0 - cos(M_PI * t / p->ta));
    return (p->v / p->ta) * t;
}

/*************************************************************
 * Function:    step_profile_at
 * Input:       p (const StepProfile*), t (double) — time into the move
 *              pos, vel (double*) — receive signed position and speed
 * Output:      void
 * Description: Ramp up, cruise, ramp down (as the ramp up run
 *              backwards from the end), then parked at the target.
 **************************************************************/
static void step_profile_at(const StepProfile *p, double t, double *pos, double *vel)
{
    double s, v;

    if (p->T <= 0.0 || t >= p->T)                 /* finished (or no move at all) */
    {
        s = p->D;  v = 0.0;
    }
    else if (t <= 0.0)
    {
        s = 0.0;   v = 0.0;
    }
    else if (t < p->ta)                           /* ramping up */
    {
        s = step_ramp_pos(p, t);
        v = step_ramp_vel(p, t);
    }
    else if (t <= p->T - p->ta)                   /* cruising */
    {
        s = step_ramp_pos(p, p->ta) + p->v * (t - p->ta);
        v = p->v;
    }
    else                                          /* ramping down */
    {
        s = p->D - step_ramp_pos(p, p->T - t);
        v = step_ramp_vel(p, p->T - t);
    }
    *pos = p->dir * s;
    *vel = p->dir * v;
}

/* ═══════════════════════════════════════════════════════════
   HELPERS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    step_store
 * Input:       name (const char*)   — matrix variable, no '$'
 *              data (const double*) — values
 *              n    (int)           — how many (at least 1)
 * Output:      void
 * Description: Copies data into a new column vector and hands it
 *              to the variable store (which then owns it).
 **************************************************************/
static void step_store(const char *name, const double *data, int n)
{
    Matrix *m = mat_new(n, 1);

    memcpy(m->data, data, (size_t)n * sizeof(double));
    set_mat_var(name, m);
}

/*************************************************************
 * Function:    step_command_angle
 * Input:       qe (double) — smooth commanded electrical angle, rad
 *              ms (int)    — microsteps per full step (1 = full step)
 * Output:      double — the electrical angle the driver actually puts
 *              out: the nearest step it has
 * Description: Microstepping drivers move the current vector in
 *              ms equal slices per full step (90 electrical degrees).
 *              Full stepping energises both phases, so its vector
 *              sits on the diagonals: 45, 135, 225 and 315 degrees.
 **************************************************************/
static double step_command_angle(double qe, int ms)
{
    double slice = (M_PI / 2.0) / ms;

    if (ms == 1)
        return M_PI / 4.0 + floor((qe - M_PI / 4.0) / slice + 0.5) * slice;
    return floor(qe / slice + 0.5) * slice;
}

/*************************************************************
 * Function:    step_usage
 * Input:       void
 * Output:      void — prints the full usage text
 **************************************************************/
static void step_usage(void)
{
    printf(
        "\n  Stepping motor (two-phase hybrid), open loop\n"
        "  ──────────────────────────────────────────────────────────\n"
        "  stepper [R=<>] [L=<>] [hold=<>] [Irated=<>] [I=<>] [steps=<>]\n"
        "          [J=<>] [B=<>] [Vs=<>] [ms=<>] [move=<>] [rpm=<>]\n"
        "          [accel=<>] [profile=trap|scurve] [load=<>] [bwi=<>]\n"
        "\n"
        "  Motor (defaults are a common NEMA 17)\n"
        "    R       phase resistance          ohm       (1.65)\n"
        "    L       phase inductance          H         (0.0028)\n"
        "    hold    holding torque            N·m       (0.45)\n"
        "    Irated  rated current per phase   A         (1.7)\n"
        "    steps   full steps per rev                  (200)\n"
        "    J       rotor + load inertia      kg·m²     (1e-5)\n"
        "    B       viscous friction          N·m·s/rad (1e-4)\n"
        "  Drive\n"
        "    I       drive current per phase   A         (1.7)\n"
        "    Vs      supply voltage            V         (24)\n"
        "    ms      microsteps per full step  1 2 4 8 16 32 64 128 256  (16)\n"
        "    bwi     chopper current loop      Hz        (2000)\n"
        "  Move\n"
        "    move    distance                  rev       (1)\n"
        "    rpm     top speed                 rpm       (300)\n"
        "    accel   acceleration              rpm/s     (3000)\n"
        "    profile trap or scurve                      (trap)\n"
        "    load    friction load torque      N·m       (0.05)\n"
        "\n"
        "  -> $step_ok $step_missed $step_err $step_tsync $step_angle\n"
        "     $step_time $step_rpm_pk $step_ipeak $step_tneed $step_tavail\n"
        "     $step_Km $step_res\n"
        "  -> vectors $step_t $step_cmd $step_pos $step_spdcmd $step_spd\n"
        "     $step_ia $step_ib $step_theta $step_q $step_torque $step_slip\n"
        "  ──────────────────────────────────────────────────────────\n\n");
}

/* ═══════════════════════════════════════════════════════════
   PUBLIC — run_stepper
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    run_stepper
 * Input:       args (const char*) — everything after "stepper"
 * Output:      void — prints a report, stores $step_* variables
 * Description: Reads the motor, drive and move, runs the move, and
 *              judges whether the rotor kept up with the commanded
 *              steps.
 **************************************************************/
void run_stepper(const char *args)
{
    /* ── settings: a garden-variety NEMA 17 on a 24 V driver ── */
    double R     = 1.65,  L     = 0.0028, hold  = 0.45,   Irated = 1.7;
    double I     = 1.7,   steps_d = 200.0, J    = 1e-5,   B      = 1e-4;
    double Vs    = 24.0,  ms_d  = 16.0,   move  = 1.0,    rpm    = 300.0;
    double accel = 3000.0, load = 0.05,   bwi   = 2000.0;
    char   profile[16] = "trap";
    int    found;

    /* ── derived ── */
    int    steps, ms, Nr, scurve;
    double Km, wi, Kpi, Kii, fullStep, dt, tEnd, wPk, ePk;
    double tNeed, tAvail, iAvail, alpha;
    long   nSteps, step, k;
    int    nRec, rec;
    StepProfile prof;

    /* ── controllers and state ── */
    PidCtl ctlA, ctlB;
    double iA = 0.0, iB = 0.0, w = 0.0, th, th0, t, Te = 0.0, TL;
    double pos, vel, q, q0, iAr, iBr, vA, vB, s, c, mag;

    /* ── measurements ── */
    int    slipIdx = 0, slipNow, nSlip = 0, lostSync = 0;
    double tSync = -1.0, lagMax = 0.0, lag, ipeak = 0.0, spdPk = 0.0;
    double missed, errDeg, actualRel;
    double slipT[STEP_MAX_SLIPS];

    /* ── recorded traces ── */
    double *rT, *rCmd, *rPos, *rSc, *rSp, *rIa, *rIb, *rTh, *rQ, *rTe;

    while (*args && isspace(*args)) args++;
    if (*args == '?') { step_usage(); return; }

    /* ── read whatever the user gave ── */
    parse_named_param(args, "R",      &R,       &found);
    parse_named_param(args, "L",      &L,       &found);
    parse_named_param(args, "hold",   &hold,    &found);
    parse_named_param(args, "Irated", &Irated,  &found);
    parse_named_param(args, "I",      &I,       &found);
    parse_named_param(args, "steps",  &steps_d, &found);
    parse_named_param(args, "J",      &J,       &found);
    parse_named_param(args, "B",      &B,       &found);
    parse_named_param(args, "Vs",     &Vs,      &found);
    parse_named_param(args, "ms",     &ms_d,    &found);
    parse_named_param(args, "move",   &move,    &found);
    parse_named_param(args, "rpm",    &rpm,     &found);
    parse_named_param(args, "accel",  &accel,   &found);
    parse_named_param(args, "load",   &load,    &found);
    parse_named_param(args, "bwi",    &bwi,     &found);
    parse_named_string_param(args, "profile", profile, sizeof(profile));

    /* ── sanity: say what is wrong and what to change ── */
    steps  = (int)(steps_d + 0.5);
    ms     = (int)(ms_d + 0.5);
    scurve = (strcmp(profile, "scurve") == 0);
    if (R <= 0.0)      { printf("  stepper: Phase resistance (R) must be above zero\n");      return; }
    if (L <= 0.0)      { printf("  stepper: Phase inductance (L) must be above zero\n");      return; }
    if (hold <= 0.0)   { printf("  stepper: Holding torque (hold) must be above zero\n");     return; }
    if (Irated <= 0.0) { printf("  stepper: Rated current (Irated) must be above zero\n");    return; }
    if (I <= 0.0)      { printf("  stepper: Drive current (I) must be above zero\n");         return; }
    if (J <= 0.0)      { printf("  stepper: Inertia (J) must be above zero\n");               return; }
    if (B < 0.0)       { printf("  stepper: Friction (B) can't be negative\n");               return; }
    if (Vs <= 0.0)     { printf("  stepper: Supply voltage (Vs) must be above zero\n");       return; }
    if (rpm <= 0.0)    { printf("  stepper: Top speed (rpm) must be above zero\n");           return; }
    if (accel <= 0.0)  { printf("  stepper: Acceleration (accel) must be above zero\n");      return; }
    if (load < 0.0)    { printf("  stepper: Load torque (load) can't be negative\n");         return; }
    if (bwi <= 0.0)    { printf("  stepper: Current loop speed (bwi) must be above zero\n");  return; }
    if (steps < 4 || steps % 4 != 0)
    {
        printf("  stepper: Steps per rev must be a multiple of 4 (200 for a 1.8° motor,\n"
               "           400 for a 0.9° motor)\n");
        return;
    }
    if (ms < 1 || ms > 256 || (ms & (ms - 1)) != 0)
    {
        printf("  stepper: Microsteps (ms) must be 1, 2, 4, 8, 16, 32, 64, 128 or 256\n");
        return;
    }
    if (strcmp(profile, "trap") != 0 && !scurve)
    {
        printf("  stepper: Profile must be trap or scurve\n");
        return;
    }

    /* ── motor constants ── */
    Nr       = steps / 4;                          /* rotor teeth                  */
    Km       = hold / (M_SQRT2 * Irated);          /* see the file header          */
    fullStep = STEP_TWO_PI / steps;                /* one full step, rad           */

    /* ── the move ── */
    step_profile_make(&prof, move * STEP_TWO_PI, rpm / STEP_RPM,
                      accel / STEP_RPM, scurve);
    tEnd = prof.T + ((0.25 * prof.T > 0.1) ? 0.25 * prof.T : 0.1);   /* room to settle */

    /* ── chopper current loops: zero cancels the coil's L/R pole ── */
    wi  = STEP_TWO_PI * bwi;
    Kpi = L * wi;
    Kii = R * wi;
    pid_ctl_init(&ctlA, Kpi, Kii, 0.0, -Vs / Kii, Vs / Kii, -Vs, Vs);
    pid_ctl_init(&ctlB, Kpi, Kii, 0.0, -Vs / Kii, Vs / Kii, -Vs, Vs);

    /* ── time step: fine enough for the current loop, the coil, and
          the fastest electrical turn the profile asks for ── */
    wPk = prof.v;
    dt  = L / R;
    if (1.0 / wi < dt)                       dt = 1.0 / wi;
    if (wPk > 0.0 && 1.0 / (Nr * wPk) < dt)  dt = 1.0 / (Nr * wPk);
    dt /= 50.0;
    nSteps = (long)ceil(tEnd / dt);
    if (nSteps > STEP_MAX_STEPS)
    {
        printf("  stepper: That move would take %ld time steps, which is too long.\n"
               "           Shorten the move, or raise the speed or acceleration.\n", nSteps);
        return;
    }

    /* ── recording ── */
    k    = nSteps / STEP_MAX_RECORD + 1;
    nRec = (int)(nSteps / k) + 1;
    rT  = calloc((size_t)nRec, sizeof(double));  rCmd = calloc((size_t)nRec, sizeof(double));
    rPos = calloc((size_t)nRec, sizeof(double)); rSc  = calloc((size_t)nRec, sizeof(double));
    rSp = calloc((size_t)nRec, sizeof(double));  rIa  = calloc((size_t)nRec, sizeof(double));
    rIb = calloc((size_t)nRec, sizeof(double));  rTh  = calloc((size_t)nRec, sizeof(double));
    rQ  = calloc((size_t)nRec, sizeof(double));  rTe  = calloc((size_t)nRec, sizeof(double));
    if (!rT || !rCmd || !rPos || !rSc || !rSp || !rIa || !rIb || !rTh || !rQ || !rTe)
    {
        printf("  stepper: out of memory\n");
        free(rT); free(rCmd); free(rPos); free(rSc); free(rSp);
        free(rIa); free(rIb); free(rTh); free(rQ); free(rTe);
        return;
    }

    /* ── start parked: rotor sitting where the first step holds it,
          coils already carrying the holding current ── */
    q0  = step_command_angle(0.0, ms);
    th0 = q0 / Nr;
    th  = th0;
    iA  = I * cos(q0) * (ms == 1 ? M_SQRT2 : 1.0);
    iB  = I * sin(q0) * (ms == 1 ? M_SQRT2 : 1.0);
    ctlA.integral = (R * iA) / Kii;                /* steady state: integrator holds R*i */
    ctlB.integral = (R * iB) / Kii;
    rec = 0;

    /* ═══════════ the run ═══════════ */
    for (step = 0; step <= nSteps; step++)
    {
        t = step * dt;

        /* ── where the profile wants the shaft, and the step the
              driver puts out for it ── */
        step_profile_at(&prof, t, &pos, &vel);
        q = step_command_angle(Nr * (th0 + pos), ms);

        /* ── current commands.  Full step: both phases fully on,
              so each coil gets I with the right sign.  Micro: a
              sine/cosine pair of amplitude I ── */
        if (ms == 1)
        {
            iAr = (cos(q) >= 0.0) ? I : -I;
            iBr = (sin(q) >= 0.0) ? I : -I;
        }
        else
        {
            iAr = I * cos(q);
            iBr = I * sin(q);
        }

        /* ── chopper: PI on each coil, limited to the supply ── */
        vA = pid_update(&ctlA, iAr - iA, dt);
        vB = pid_update(&ctlB, iBr - iB, dt);

        /* ── the motor answers ── */
        s  = sin(Nr * th);
        c  = cos(Nr * th);
        iA += (vA - R * iA + Km * w * s) / L * dt;
        iB += (vB - R * iB - Km * w * c) / L * dt;
        Te  = Km * (-iA * s + iB * c);

        /* friction load: opposes motion; at a standstill it pushes back
           only as hard as it's pushed, like any honest friction */
        if (fabs(w) > 1e-3)  TL = (w > 0.0) ? load : -load;
        else                 TL = pid_clamp(Te, -load, load);

        w  += (Te - B * w - TL) / J * dt;
        th += w * dt;

        /* ── measurements ── */
        mag = hypot(iA, iB);
        if (mag > ipeak) ipeak = mag;
        if (fabs(w) > spdPk) spdPk = fabs(w);

        /* lag behind the commanded step, electrical radians.  Every
           whole turn it slips is a tooth: four full steps gone */
        lag     = q - Nr * th;
        slipNow = (int)floor(lag / STEP_TWO_PI + 0.5);
        if (slipNow != slipIdx)
        {
            if (nSlip < STEP_MAX_SLIPS) slipT[nSlip] = t;
            nSlip++;
            if (!lostSync) { lostSync = 1; tSync = t; }
            slipIdx = slipNow;
        }
        if (!lostSync && fabs(lag) > lagMax) lagMax = fabs(lag);

        /* ── record ── */
        if (step % k == 0 && rec < nRec)
        {
            rT[rec]   = t;
            rCmd[rec] = (q - q0) / Nr * STEP_DEG;       /* stepped command, deg */
            rPos[rec] = (th - th0) * STEP_DEG;
            rSc[rec]  = vel * STEP_RPM;
            rSp[rec]  = w * STEP_RPM;
            rIa[rec]  = iA;
            rIb[rec]  = iB;
            rTh[rec]  = th;
            rQ[rec]   = q;
            rTe[rec]  = Te;
            rec++;
        }
    }
    nRec = rec;

    /* ═══════════ score the run ═══════════ */
    actualRel = th - th0;
    errDeg    = (actualRel - (step_command_angle(Nr * (th0 + prof.dir * prof.D), ms) - q0) / Nr)
              * STEP_DEG;
    missed    = floor(fabs(errDeg) / (fullStep * STEP_DEG) + 0.5);

    /* ── a back-of-envelope check to go with the simulation: torque
          the move needs at its hardest, against what the motor can
          still make at top speed once back-EMF and inductance have
          taken their cut of the supply ── */
    alpha  = accel / STEP_RPM;                         /* peak, either profile */
    tNeed  = J * alpha + load + B * wPk;
    ePk    = Nr * wPk;                                   /* electrical rad/s   */
    iAvail = (Vs - Km * wPk) / hypot(R, ePk * L);
    if (iAvail < 0.0) iAvail = 0.0;
    if (iAvail > I)   iAvail = I;
    tAvail = Km * iAvail * (ms == 1 ? M_SQRT2 : 1.0);

    /* ═══════════ report ═══════════ */
    printf("\n  Stepping Motor — Open Loop\n");
    printf("  ──────────────────────────────────────────────────────────\n");
    printf("  Motor       : R=%g ohm  L=%g H  hold=%g N·m at %g A  %d steps/rev\n",
           R, L, hold, Irated, steps);
    printf("                J=%g kg·m²  B=%g\n", J, B);
    printf("  Drive       : I=%g A  Vs=%g V  %s  chopper %g Hz\n", I, Vs,
           ms == 1 ? "full step" : ms == 2 ? "half step" : "microstepping", bwi);
    if (ms > 2) printf("                1/%d step\n", ms);
    printf("  Move        : %g rev at up to %g rpm, %g rpm/s, %s, load %g N·m\n",
           move, rpm, accel, scurve ? "S-curve" : "trapezoid", load);
    printf("  ──────────────────────────────────────────────────────────\n");
    printf("  Step size                  : %.4g°\n", 360.0 / steps / ms);
    printf("  Move time                  : %.4g s   (top speed reached %.4g rpm)\n",
           prof.T, prof.v * STEP_RPM);
    printf("  Torque needed at peak      : %.4g N·m\n", tNeed);
    printf("  Torque left at top speed   : %.4g N·m   (estimate)\n", tAvail);
    printf("  ──────────────────────────────────────────────────────────\n");
    if (!lostSync)
    {
        printf("  Kept up                    : yes, no steps missed\n");
        printf("  Worst lag behind the step  : %.3g° electrical  (slips past 180°)\n",
               lagMax * STEP_DEG);
    }
    else
    {
        printf("  Kept up                    : NO — lost step at %.4g s\n", tSync);
        printf("  Steps missed               : %.0f full steps\n", missed);
    }
    printf("  Final position error       : %.4g°\n", errDeg);
    printf("  Peak speed                 : %.4g rpm\n", spdPk * STEP_RPM);
    printf("  Peak current               : %.4g A\n", ipeak);
    printf("  ──────────────────────────────────────────────────────────\n");

    /* ── plain-English advice when it goes wrong or nearly does ── */
    if (lostSync)
        printf("  The motor fell behind the steps and slipped.  Lower the speed or\n"
               "  acceleration, raise the drive current or supply voltage, or reduce\n"
               "  the load or inertia.\n");
    else if (lagMax * STEP_DEG > 90.0)
        printf("  Close call: the rotor lagged past 90°, where the pull starts to fade.\n"
               "  A little more speed, acceleration or load and it will slip.\n");
    if (I > Irated * 1.0000001)
        printf("  Warning: the drive current is above the motor's rated current — it\n"
               "  will run hot.\n");
    printf("\n");

    /* ═══════════ store ═══════════ */
    set_var("step_ok",     lostSync ? 0.0 : 1.0);
    set_var("step_missed", missed);
    set_var("step_err",    errDeg);
    set_var("step_tsync",  tSync);
    set_var("step_angle",  lagMax * STEP_DEG);
    set_var("step_time",   prof.T);
    set_var("step_rpm_pk", spdPk * STEP_RPM);
    set_var("step_ipeak",  ipeak);
    set_var("step_tneed",  tNeed);
    set_var("step_tavail", tAvail);
    set_var("step_Km",     Km);
    set_var("step_res",    360.0 / steps / ms);
    set_var("step_Nr",     (double)Nr);           /* the drawing needs the teeth */
    set_var("step_ms",     (double)ms);
    set_var("step_I",      I);
    set_var("step_nslip",  (double)nSlip);

    step_store("step_t",      rT,   nRec);
    step_store("step_cmd",    rCmd, nRec);
    step_store("step_pos",    rPos, nRec);
    step_store("step_spdcmd", rSc,  nRec);
    step_store("step_spd",    rSp,  nRec);
    step_store("step_ia",     rIa,  nRec);
    step_store("step_ib",     rIb,  nRec);
    step_store("step_theta",  rTh,  nRec);
    step_store("step_q",      rQ,   nRec);
    step_store("step_torque", rTe,  nRec);

    /* slip times; a lone -1 means "none", so an old run's slips can't
       linger in the variable store looking current */
    if (nSlip > 0)
        step_store("step_slip", slipT, nSlip < STEP_MAX_SLIPS ? nSlip : STEP_MAX_SLIPS);
    else
    {
        double none = -1.0;
        step_store("step_slip", &none, 1);
    }

    free(rT); free(rCmd); free(rPos); free(rSc); free(rSp);
    free(rIa); free(rIb); free(rTh); free(rQ); free(rTe);

    printf("  $step_t … $step_torque  [%d x 1]  — traces for the plot\n\n", nRec);
}
