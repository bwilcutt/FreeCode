/* =============================================================================
 * File:         bldc.c
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-04
 * Description:  Brushless DC (permanent-magnet synchronous) motor driven by
 *               field-oriented control.  See bldc.h for the command and the
 *               variables it stores.
 *
 *               Motor model, in the rotor's dq frame (surface magnets, so
 *               Ld = Lq = L; amplitude-invariant Clarke/Park):
 *                 L did/dt = vd - R id + we L iq
 *                 L diq/dt = vq - R iq - we L id - we lambda
 *                 Te       = 1.5 P lambda iq          (= Kt iq)
 *                 J dwm/dt = Te - B wm - TL
 *                 we       = P wm
 *
 *               Control, three nested loops of the shared PidCtl (pid.c):
 *                 speed PI    : speed error      -> iq command (limited to Imax)
 *                 d-axis PI   : 0 - id           -> vd
 *                 q-axis PI   : iq command - iq  -> vq
 *               plus decoupling feed-forward so the two current loops don't
 *               fight each other through the we*L cross terms, and a voltage
 *               limit of Vdc / sqrt(3) — what space-vector PWM can deliver.
 *
 *               Gains, when not given, are worked out from the motor:
 *                 current loop  Kpi = L * 2 pi bwi,  Kii = R * 2 pi bwi
 *                               (the PI zero cancels the L/R pole, leaving
 *                                a clean first-order loop at bwi Hz)
 *                 speed loop    Kps = J * 2 pi bws / Kt,  Kis = Kps * 2 pi bws / 4
 * ============================================================================= */

#include "bldc.h"
#include "pid.h"
#include "matrix.h"

/* ═══════════════════════════════════════════════════════════
   LIMITS
   ═══════════════════════════════════════════════════════════ */

#define BLDC_MAX_RECORD   4000      /* samples kept for plotting/animation        */
#define BLDC_MAX_STEPS    20000000  /* refuse runs longer than this many steps    */
#define BLDC_BAND         0.02      /* "settled" means within 2% of the command   */
#define BLDC_TWO_PI       (2.0 * M_PI)
#define BLDC_RPM          (60.0 / BLDC_TWO_PI)   /* rad/s -> rpm                  */

/* ═══════════════════════════════════════════════════════════
   HELPERS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    bldc_store
 * Input:       name (const char*)   — matrix variable, no '$'
 *              data (const double*) — values
 *              n    (int)           — how many
 * Output:      void
 * Description: Copies data into a new column vector and hands it
 *              to the variable store (which then owns it).
 **************************************************************/
static void bldc_store(const char *name, const double *data, int n)
{
    Matrix *m = mat_new(n, 1);

    memcpy(m->data, data, (size_t)n * sizeof(double));
    set_mat_var(name, m);
}

/*************************************************************
 * Function:    bldc_speed_gains
 * Input:       J, Kt (double) — inertia and torque constant
 *              bws (double) — speed loop bandwidth, Hz
 *              Kps, Kis (double*) — receive the gains
 * Output:      void
 * Description: Kps puts the crossover at bws; Kis is slow enough
 *              (a quarter of it) to stay out of the way there.
 **************************************************************/
void bldc_speed_gains(double J, double Kt, double bws, double *Kps, double *Kis)
{
    double ws = BLDC_TWO_PI * bws;

    *Kps = J * ws / Kt;
    *Kis = *Kps * ws / 4.0;
}

/*************************************************************
 * Function:    bldc_usage
 * Input:       void
 * Output:      void — prints the full usage text
 **************************************************************/
static void bldc_usage(void)
{
    printf(
        "\n  Brushless DC motor, field-oriented control\n"
        "  ──────────────────────────────────────────────────────────\n"
        "  bldc [R=<>] [L=<>] [Kt=<>] [P=<>] [J=<>] [B=<>]\n"
        "       [Vdc=<>] [Imax=<>] [rpm=<>] [load=<>] [tload=<>] [t=<>]\n"
        "       [bwi=<>] [bws=<>] [Kps=<>] [Kis=<>]\n"
        "\n"
        "  Motor\n"
        "    R     phase resistance           ohm       (0.5)\n"
        "    L     phase inductance           H         (0.0005)\n"
        "    Kt    torque constant            N·m/A     (0.05)\n"
        "    P     pole pairs                           (4)\n"
        "    J     rotor + load inertia       kg·m²     (5e-5)\n"
        "    B     viscous friction           N·m·s/rad (1e-5)\n"
        "  Drive\n"
        "    Vdc   supply voltage             V         (24)\n"
        "    Imax  current limit              A         (10)\n"
        "  Run\n"
        "    rpm   speed command              rpm       (2000)\n"
        "    load  load torque step           N·m       (0.1)\n"
        "    tload when the load hits         s         (half of t)\n"
        "    t     run time                   s         (0.5)\n"
        "  Tuning\n"
        "    bwi   current loop bandwidth     Hz        (1000)\n"
        "    bws   speed loop bandwidth       Hz        (50)\n"
        "    Kps   speed loop Kp  (blank = worked out from bws)\n"
        "    Kis   speed loop Ki  (blank = worked out from bws)\n"
        "\n"
        "  -> $bldc_rise $bldc_over $bldc_settle $bldc_dip $bldc_recover\n"
        "     $bldc_sserr $bldc_ipeak $bldc_power $bldc_eff $bldc_vsat\n"
        "     $bldc_rpm_max $bldc_Tpeak $bldc_Kt $bldc_Ke $bldc_lambda\n"
        "     $bldc_Kpi $bldc_Kii $bldc_Kps $bldc_Kis\n"
        "  -> vectors $bldc_t $bldc_speed $bldc_cmd $bldc_id $bldc_iq\n"
        "     $bldc_ia $bldc_ib $bldc_ic $bldc_vd $bldc_vq\n"
        "     $bldc_theta $bldc_torque $bldc_load\n"
        "  ──────────────────────────────────────────────────────────\n\n");
}

/* ═══════════════════════════════════════════════════════════
   PUBLIC — run_bldc
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    run_bldc
 * Input:       args (const char*) — everything after "bldc"
 * Output:      void — prints a report, stores $bldc_* variables
 * Description: Reads the motor, drive and run settings, works out
 *              any gains not given, runs the motor from rest to
 *              the speed command, drops the load on it, and
 *              measures how well the control coped.
 **************************************************************/
void run_bldc(const char *args)
{
    /* ── settings, with a small hobby-class motor as the default ── */
    double R    = 0.5,    L    = 0.0005, Kt   = 0.05,  P_d  = 4.0;
    double J    = 5e-5,   B    = 1e-5,   Vdc  = 24.0,  Imax = 10.0;
    double rpm  = 2000.0, load = 0.1,    tload = -1.0, tEnd = 0.5;
    double bwi  = 1000.0, bws  = 50.0,   Kps  = 0.0,   Kis  = 0.0;
    int    found, gotKps = 0, gotKis = 0;

    /* ── derived constants ── */
    int    P;
    double lambda, Ke, Vlim, wi, Kpi, Kii, autoKps, autoKis;
    double wmMax, rpmMax, Tpeak, wCmd, dt;
    long   nSteps, step, k;
    int    nRec, rec;

    /* ── controllers and state ── */
    PidCtl ctlSpeed, ctlD, ctlQ;
    double id = 0.0, iq = 0.0, wm = 0.0, thm = 0.0, t = 0.0;
    double iqRef, we, vd = 0.0, vq = 0.0, vmag, Te = 0.0, TL = 0.0;
    double did, diq, thE;
    int    vsat = 0;
    long   satSteps = 0;              /* steps spent at the voltage limit */

    /* ── measurements, taken at full resolution as we go ── */
    double t10 = -1.0, t90 = -1.0, spdMax = 0.0, tOutPre = 0.0;
    double spdMinPost = 1e300, tOutPost = -1.0, ipeak = 0.0;
    double spdRpm, err, band;
    double rise, over, settle, dip, recover, ssErr, pShaft, pIn, eff;

    /* ── recorded traces ── */
    double *rT, *rSpd, *rCmd, *rId, *rIq, *rIa, *rIb, *rIc;
    double *rVd, *rVq, *rTh, *rTe, *rTl;

    while (*args && isspace(*args)) args++;
    if (*args == '?') { bldc_usage(); return; }

    /* ── read whatever the user gave ── */
    parse_named_param(args, "R",     &R,     &found);
    parse_named_param(args, "L",     &L,     &found);
    parse_named_param(args, "Kt",    &Kt,    &found);
    parse_named_param(args, "P",     &P_d,   &found);
    parse_named_param(args, "J",     &J,     &found);
    parse_named_param(args, "B",     &B,     &found);
    parse_named_param(args, "Vdc",   &Vdc,   &found);
    parse_named_param(args, "Imax",  &Imax,  &found);
    parse_named_param(args, "rpm",   &rpm,   &found);
    parse_named_param(args, "load",  &load,  &found);
    parse_named_param(args, "tload", &tload, &found);
    parse_named_param(args, "t",     &tEnd,  &found);
    parse_named_param(args, "bwi",   &bwi,   &found);
    parse_named_param(args, "bws",   &bws,   &found);
    found = 0; parse_named_param(args, "Kps", &Kps, &found); gotKps = found;
    found = 0; parse_named_param(args, "Kis", &Kis, &found); gotKis = found;

    /* ── sanity: say what is wrong and what to change ── */
    P = (int)(P_d + 0.5);
    if (R <= 0.0)    { printf("  bldc: Phase resistance (R) must be above zero\n");  return; }
    if (L <= 0.0)    { printf("  bldc: Phase inductance (L) must be above zero\n");  return; }
    if (Kt <= 0.0)   { printf("  bldc: Torque constant (Kt) must be above zero\n");  return; }
    if (P < 1)       { printf("  bldc: Pole pairs (P) must be 1 or more\n");         return; }
    if (J <= 0.0)    { printf("  bldc: Inertia (J) must be above zero\n");           return; }
    if (B < 0.0)     { printf("  bldc: Friction (B) can't be negative\n");           return; }
    if (Vdc <= 0.0)  { printf("  bldc: Supply voltage (Vdc) must be above zero\n");  return; }
    if (Imax <= 0.0) { printf("  bldc: Current limit (Imax) must be above zero\n");  return; }
    if (tEnd <= 0.0) { printf("  bldc: Run time (t) must be above zero\n");          return; }
    if (bwi <= 0.0 || bws <= 0.0)
    {
        printf("  bldc: Both loop bandwidths (bwi, bws) must be above zero\n");
        return;
    }
    if (bws > bwi / 5.0)
        printf("  bldc: Note — the speed loop should be at least 5 times slower than the\n"
               "        current loop.  Lower bws or raise bwi if the speed rings.\n");
    if (tload < 0.0) tload = 0.5 * tEnd;   /* default: drop the load half way */

    /* ── motor constants.  Kt is what the datasheet sells you;
          lambda (magnet flux) is what the equations want ── */
    lambda = Kt / (1.5 * P);
    Ke     = P * lambda;                   /* back-EMF, V per rad/s, phase peak */
    Vlim   = Vdc / sqrt(3.0);              /* most a sine drive gets out of Vdc */
    wmMax  = Vlim / Ke;                    /* no-load top speed, rad/s          */
    rpmMax = wmMax * BLDC_RPM;
    Tpeak  = Kt * Imax;                    /* torque at the current limit       */
    wCmd   = rpm / BLDC_RPM;

    /* ── gains from the bandwidths, unless the user brought their own ── */
    wi  = BLDC_TWO_PI * bwi;
    Kpi = L * wi;
    Kii = R * wi;
    bldc_speed_gains(J, Kt, bws, &autoKps, &autoKis);
    if (!gotKps) Kps = autoKps;
    /* a home-made Kps brings its own Kis along in proportion */
    if (!gotKis) Kis = autoKis * (Kps / autoKps);

    /* ── time step: fine enough for the current loop, the L/R time
          constant and the fastest electrical rotation we could see ── */
    dt = L / R;
    if (1.0 / wi < dt)              dt = 1.0 / wi;
    if (1.0 / (P * wmMax) < dt)     dt = 1.0 / (P * wmMax);
    dt /= 50.0;
    nSteps = (long)ceil(tEnd / dt);
    if (nSteps > BLDC_MAX_STEPS)
    {
        printf("  bldc: That run would take %ld time steps, which is too long.\n"
               "        Shorten the run time (t) or lower the current loop bandwidth (bwi).\n",
               nSteps);
        return;
    }

    /* ── recording: keep every k-th step, at most BLDC_MAX_RECORD ── */
    k    = nSteps / BLDC_MAX_RECORD + 1;
    nRec = (int)(nSteps / k) + 1;
    rT  = calloc((size_t)nRec, sizeof(double));  rSpd = calloc((size_t)nRec, sizeof(double));  rCmd = calloc((size_t)nRec, sizeof(double));
    rId = calloc((size_t)nRec, sizeof(double));  rIq  = calloc((size_t)nRec, sizeof(double));
    rIa = calloc((size_t)nRec, sizeof(double));  rIb  = calloc((size_t)nRec, sizeof(double));  rIc  = calloc((size_t)nRec, sizeof(double));
    rVd = calloc((size_t)nRec, sizeof(double));  rVq  = calloc((size_t)nRec, sizeof(double));
    rTh = calloc((size_t)nRec, sizeof(double));  rTe  = calloc((size_t)nRec, sizeof(double));  rTl  = calloc((size_t)nRec, sizeof(double));
    if (!rT || !rSpd || !rCmd || !rId || !rIq || !rIa || !rIb || !rIc ||
        !rVd || !rVq || !rTh || !rTe || !rTl)
    {
        printf("  bldc: out of memory\n");
        free(rT);  free(rSpd); free(rCmd); free(rId); free(rIq);
        free(rIa); free(rIb);  free(rIc);  free(rVd); free(rVq);
        free(rTh); free(rTe);  free(rTl);
        return;
    }

    /* ── the three controllers.  Integrators are clamped so the
          integral term alone can never ask for more than the limit ── */
    pid_ctl_init(&ctlSpeed, Kps, Kis, 0.0,
                 (Kis > 0 ? -Imax / Kis : 0.0), (Kis > 0 ? Imax / Kis : 0.0),
                 -Imax, Imax);
    pid_ctl_init(&ctlD, Kpi, Kii, 0.0, -Vlim / Kii, Vlim / Kii, -Vlim, Vlim);
    pid_ctl_init(&ctlQ, Kpi, Kii, 0.0, -Vlim / Kii, Vlim / Kii, -Vlim, Vlim);

    band = BLDC_BAND * fabs(rpm);
    rec  = 0;

    /* ═══════════ the run ═══════════ */
    for (step = 0; step <= nSteps; step++)
    {
        t  = step * dt;
        /* the load always fights the commanded direction */
        TL = (t >= tload) ? load * (rpm < 0 ? -1.0 : 1.0) : 0.0;
        we = P * wm;

        /* ── outer loop: speed error becomes a torque (iq) request ── */
        iqRef = pid_update(&ctlSpeed, wCmd - wm, dt);

        /* ── inner loops: hold id at zero (no torque from it, only heat)
              and make iq follow the request.  The feed-forward terms
              cancel the motor's own cross-coupling and back-EMF, so
              the PI only has to fix what's left ── */
        vd = pid_update(&ctlD, 0.0 - id, dt)   - we * L * iq;
        vq = pid_update(&ctlQ, iqRef - iq, dt) + we * (L * id + lambda);

        /* ── the inverter can only deliver so much: shrink the voltage
              vector to the limit, keeping its direction ── */
        vmag = hypot(vd, vq);
        if (vmag > Vlim)
        {
            vd  *= Vlim / vmag;
            vq  *= Vlim / vmag;
            satSteps++;
        }

        /* ── the motor answers (Euler; dt is tiny next to every
              time constant in sight) ── */
        did = (vd - R * id + we * L * iq) / L;
        diq = (vq - R * iq - we * L * id - we * lambda) / L;
        id += did * dt;
        iq += diq * dt;
        Te  = 1.5 * P * lambda * iq;
        wm += (Te - B * wm - TL) / J * dt;
        thm += wm * dt;

        /* ── measurements ── */
        spdRpm = wm * BLDC_RPM;
        err    = fabs(spdRpm - rpm);
        if (hypot(id, iq) > ipeak) ipeak = hypot(id, iq);

        if (t < tload)
        {
            /* start-up: rise, overshoot, last time outside the band */
            if (t10 < 0.0 && fabs(spdRpm) >= 0.1 * fabs(rpm)) t10 = t;
            if (t90 < 0.0 && fabs(spdRpm) >= 0.9 * fabs(rpm)) t90 = t;
            if (fabs(spdRpm) > spdMax) spdMax = fabs(spdRpm);
            if (err > band) tOutPre = t;
        }
        else
        {
            /* after the load lands: how far it sags, when it's back */
            /* signed: an overloaded motor can be dragged backwards */
            if (spdRpm * (rpm < 0 ? -1.0 : 1.0) < spdMinPost)
                spdMinPost = spdRpm * (rpm < 0 ? -1.0 : 1.0);
            if (err > band) tOutPost = t;
        }

        /* ── record every k-th step for the plots and the animation ── */
        if (step % k == 0 && rec < nRec)
        {
            thE      = P * thm;
            rT[rec]  = t;
            rSpd[rec] = spdRpm;
            rCmd[rec] = rpm;
            rId[rec] = id;
            rIq[rec] = iq;
            /* inverse Park: back to the three currents a scope would see */
            rIa[rec] = id * cos(thE)                  - iq * sin(thE);
            rIb[rec] = id * cos(thE - BLDC_TWO_PI / 3) - iq * sin(thE - BLDC_TWO_PI / 3);
            rIc[rec] = id * cos(thE + BLDC_TWO_PI / 3) - iq * sin(thE + BLDC_TWO_PI / 3);
            rVd[rec] = vd;
            rVq[rec] = vq;
            rTh[rec] = thm;
            rTe[rec] = Te;
            rTl[rec] = TL;
            rec++;
        }
    }
    nRec = rec;

    /* ═══════════ score the run ═══════════ */
    rise    = (t10 >= 0.0 && t90 >= 0.0) ? t90 - t10 : -1.0;
    over    = (rpm != 0.0) ? 100.0 * (spdMax - fabs(rpm)) / fabs(rpm) : 0.0;
    if (over < 0.0) over = 0.0;
    settle  = (tOutPre >= tload - 2.0 * dt) ? -1.0 : tOutPre;   /* -1 = never settled */
    if (tload < tEnd)
    {
        dip     = fabs(rpm) - spdMinPost;
        if (dip < 0.0) dip = 0.0;
        recover = (tOutPost < 0.0) ? 0.0
                : (tOutPost >= tEnd - 2.0 * dt) ? -1.0           /* -1 = never recovered */
                : tOutPost - tload;
    }
    else
    {
        dip = 0.0;
        recover = 0.0;
    }
    /* a blip at the limit when a step lands is normal; only call it
       out of voltage if it lasted more than 2% of the run */
    vsat   = (satSteps > 0.02 * nSteps);
    ssErr  = rpm - wm * BLDC_RPM;
    pShaft = TL * wm;                                   /* power reaching the load */
    pIn    = 1.5 * (vd * id + vq * iq);                 /* power out of the drive  */
    eff    = (pIn > 0.0 && pShaft > 0.0) ? 100.0 * pShaft / pIn : 0.0;

    /* ═══════════ report ═══════════ */
    printf("\n  Brushless DC Motor — Field-Oriented Control\n");
    printf("  ──────────────────────────────────────────────────────────\n");
    printf("  Motor       : R=%g ohm  L=%g H  Kt=%g N·m/A  P=%d  J=%g kg·m²  B=%g\n",
           R, L, Kt, P, J, B);
    printf("  Drive       : Vdc=%g V  Imax=%g A\n", Vdc, Imax);
    printf("  Run         : %g rpm, %g N·m load at %g s, %g s long\n",
           rpm, load, tload, tEnd);
    printf("  ──────────────────────────────────────────────────────────\n");
    printf("  Top speed on this supply   : %.0f rpm\n", rpmMax);
    printf("  Peak torque at Imax        : %.4g N·m\n", Tpeak);
    printf("  Back-EMF constant Ke       : %.4g V/(rad/s)   (%.4g V per 1000 rpm)\n",
           Ke, Ke * 1000.0 / BLDC_RPM);
    printf("  Current loop gains         : Kp=%.4g  Ki=%.4g\n", Kpi, Kii);
    printf("  Speed loop gains           : Kp=%.4g  Ki=%.4g%s\n", Kps, Kis,
           (gotKps || gotKis) ? "  (yours)" : "");
    printf("  ──────────────────────────────────────────────────────────\n");
    if (rise >= 0.0)  printf("  Rise time (10%% to 90%%)     : %.4g s\n", rise);
    else              printf("  Rise time                  : never reached 90%% of the command\n");
    printf("  Overshoot                  : %.3g %%\n", over);
    if (settle >= 0.0) printf("  Settled (within 2%%) by     : %.4g s\n", settle);
    else               printf("  Settled                    : not before the load hit\n");
    if (tload < tEnd)
    {
        printf("  Speed dip when load hit    : %.4g rpm\n", dip);
        if (recover >= 0.0) printf("  Back within 2%% after       : %.4g s\n", recover);
        else                printf("  Back within 2%%             : never, by the end of the run\n");
    }
    printf("  Final speed error          : %.4g rpm\n", ssErr);
    printf("  Peak current               : %.4g A\n", ipeak);
    printf("  Shaft power at the end     : %.4g W\n", pShaft);
    printf("  Efficiency at the end      : %.3g %%\n", eff);
    printf("  ──────────────────────────────────────────────────────────\n");

    /* ── plain-English warnings for the things that bite ── */
    if (fabs(rpm) > rpmMax)
        printf("  Warning: %g rpm is faster than this motor can spin on %g V (top speed\n"
               "           %.0f rpm).  Raise the supply voltage or lower the speed.\n",
               rpm, Vdc, rpmMax);
    else if (vsat)
        printf("  Warning: the drive ran out of voltage during the run, so the current\n"
               "           loops lost control for a while.  More supply voltage helps.\n");
    if (load > Tpeak)
        printf("  Warning: the load (%g N·m) is more than the motor can push at the\n"
               "           current limit (%.4g N·m).  It will slow down and stall.\n"
               "           Raise Imax or pick a motor with a bigger Kt.\n", load, Tpeak);
    printf("\n");

    /* ═══════════ store ═══════════ */
    set_var("bldc_Kt",      Kt);
    set_var("bldc_Ke",      Ke);
    set_var("bldc_lambda",  lambda);
    set_var("bldc_rpm_max", rpmMax);
    set_var("bldc_Tpeak",   Tpeak);
    set_var("bldc_Kpi",     Kpi);
    set_var("bldc_Kii",     Kii);
    set_var("bldc_Kps",     Kps);
    set_var("bldc_Kis",     Kis);
    set_var("bldc_rise",    rise);
    set_var("bldc_over",    over);
    set_var("bldc_settle",  settle);
    set_var("bldc_dip",     dip);
    set_var("bldc_recover", recover);
    set_var("bldc_sserr",   ssErr);
    set_var("bldc_ipeak",   ipeak);
    set_var("bldc_power",   pShaft);
    set_var("bldc_eff",     eff);
    set_var("bldc_vsat",    (double)vsat);
    set_var("bldc_P",       (double)P);       /* the animation draws P magnet pairs */
    set_var("bldc_rpm",     rpm);
    set_var("bldc_tload",   tload);

    bldc_store("bldc_t",      rT,   nRec);
    bldc_store("bldc_speed",  rSpd, nRec);
    bldc_store("bldc_cmd",    rCmd, nRec);
    bldc_store("bldc_id",     rId,  nRec);
    bldc_store("bldc_iq",     rIq,  nRec);
    bldc_store("bldc_ia",     rIa,  nRec);
    bldc_store("bldc_ib",     rIb,  nRec);
    bldc_store("bldc_ic",     rIc,  nRec);
    bldc_store("bldc_vd",     rVd,  nRec);
    bldc_store("bldc_vq",     rVq,  nRec);
    bldc_store("bldc_theta",  rTh,  nRec);
    bldc_store("bldc_torque", rTe,  nRec);
    bldc_store("bldc_load",   rTl,  nRec);

    free(rT);  free(rSpd); free(rCmd); free(rId); free(rIq);
    free(rIa); free(rIb);  free(rIc);  free(rVd); free(rVq);
    free(rTh); free(rTe);  free(rTl);

    printf("  $bldc_t … $bldc_load  [%d x 1]  — traces for the plot\n\n", nRec);
}
