/* =============================================================================
 * File:         stepper.h
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-04
 * Description:  Two-phase hybrid stepping motor driven open loop by a motion
 *               profile and a chopper (current-regulating) drive, for the math
 *               shell.  Provides run_stepper(), dispatched from main() when the
 *               user types "stepper ...".
 *
 *   stepper [R=<>] [L=<>] [hold=<>] [Irated=<>] [I=<>] [steps=<>] [J=<>]
 *           [B=<>] [Vs=<>] [ms=<>] [move=<>] [rpm=<>] [accel=<>]
 *           [profile=trap|scurve] [load=<>] [bwi=<>]
 *   stepper ?          full usage
 *
 *   Stored scalars:
 *     $step_ok, $step_missed, $step_err      did it keep up, how far off
 *     $step_tsync, $step_angle               when sync was lost, worst load angle
 *     $step_time, $step_rpm_pk, $step_ipeak  the move itself
 *     $step_tneed, $step_tavail              torque needed vs available (estimate)
 *     $step_Km, $step_res                    torque constant, step size
 *   Stored column vectors (one row per recorded sample):
 *     $step_t, $step_cmd, $step_pos, $step_spdcmd, $step_spd,
 *     $step_ia, $step_ib, $step_theta, $step_q, $step_torque
 *     $step_slip  — times at which the rotor slipped a whole tooth (-1 = none)
 * ============================================================================= */

#ifndef STEPPER_H
#define STEPPER_H

#include "parse.h"

/*************************************************************
 * Function:    run_stepper
 * Input:       args (const char*) — everything after "stepper"
 * Output:      void — prints a report, stores $step_* variables
 * Description: Moves a hybrid stepper through a trapezoidal or
 *              S-curve profile with full, half or micro steps,
 *              against a friction load, and reports whether it
 *              kept up and how many steps it missed if not.
 *************************************************************/
void run_stepper(const char *args);

#endif /* STEPPER_H */
