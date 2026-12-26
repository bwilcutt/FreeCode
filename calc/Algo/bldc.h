/* =============================================================================
 * File:         bldc.h
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-04
 * Description:  Brushless DC motor under field-oriented control (FOC) for the
 *               math shell.  Provides run_bldc(), dispatched from main() when
 *               the user types "bldc ...".
 *
 *   bldc [R=<>] [L=<>] [Kt=<>] [P=<>] [J=<>] [B=<>] [Vdc=<>] [Imax=<>]
 *        [rpm=<>] [load=<>] [tload=<>] [t=<>]
 *        [bwi=<>] [bws=<>] [Kps=<>] [Kis=<>]
 *   bldc ?            full usage
 *
 *   Stored scalars:
 *     $bldc_Kt, $bldc_Ke, $bldc_lambda       motor constants
 *     $bldc_rpm_max, $bldc_Tpeak             what the motor + supply can do
 *     $bldc_Kpi, $bldc_Kii, $bldc_Kps, $bldc_Kis   loop gains used
 *     $bldc_rise, $bldc_over, $bldc_settle   start-up response
 *     $bldc_dip, $bldc_recover               response to the load step
 *     $bldc_sserr, $bldc_ipeak               final error, worst current
 *     $bldc_power, $bldc_eff, $bldc_vsat     end state, voltage-limit flag
 *   Stored column vectors (one row per recorded sample):
 *     $bldc_t, $bldc_speed, $bldc_cmd, $bldc_id, $bldc_iq,
 *     $bldc_ia, $bldc_ib, $bldc_ic, $bldc_vd, $bldc_vq,
 *     $bldc_theta, $bldc_torque, $bldc_load
 * ============================================================================= */

#ifndef BLDC_H
#define BLDC_H

#include "parse.h"

/*************************************************************
 * Function:    run_bldc
 * Input:       args (const char*) — everything after "bldc"
 * Output:      void — prints a report, stores $bldc_* variables
 * Description: Simulates a three-phase permanent-magnet motor
 *              driven by cascaded speed and dq current PI loops,
 *              starting from rest, with a load-torque step part
 *              way through the run.
 *************************************************************/
void run_bldc(const char *args);

/*************************************************************
 * Function:    bldc_speed_gains
 * Input:       J   (double) — inertia, kg·m²
 *              Kt  (double) — torque constant, N·m/A
 *              bws (double) — speed loop bandwidth, Hz
 *              Kps, Kis (double*) — receive the gains
 * Output:      void
 * Description: Speed loop gains from the bandwidth asked for.
 *              Shared with bode.c, so the loop it analyses is the
 *              loop bldc runs.
 *************************************************************/
void bldc_speed_gains(double J, double Kt, double bws, double *Kps, double *Kis);

#endif /* BLDC_H */
