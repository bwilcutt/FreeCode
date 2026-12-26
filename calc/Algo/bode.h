/* =============================================================================
 * File:         bode.h
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-26
 * Description:  Frequency response of a control loop for the math shell.
 *               Provides run_bode(), dispatched from main() when the user
 *               types "bode ...".
 *
 *   bode system=pid    [gain=<>] [tau=<>] [delay=<>] [Kp=<>] [Ki=<>] [Kd=<>]
 *   bode system=motor  [Kt=<>] [J=<>] [B=<>] [bwi=<>] [bws=<>]
 *                      [Kp=<>] [Ki=<>] [Kd=<>] [delay=<>]
 *   bode system=custom num=<list> den=<list>
 *                      [Kp=<>] [Ki=<>] [Kd=<>] [delay=<>]
 *   all: [boost=<dB>] [fmin=<>] [fmax=<>]
 *   bode ?             full usage
 *
 *   Stored scalars:
 *     $bode_stable             1 = the closed loop is stable
 *     $bode_gm,  $bode_fpc     gain margin (dB) and where it is read (Hz)
 *     $bode_pm,  $bode_fc      phase margin (deg) and where it is read (Hz)
 *     $bode_gmlow              how far the gain may FALL (dB, below zero)
 *     $bode_dm                 extra delay the loop can take (s)
 *     $bode_ms                 peak sensitivity (1 = calm, over 2 = nervous)
 *     $bode_bw                 closed loop bandwidth (Hz)
 *     $bode_peak               closed loop peak (dB)
 *     $bode_boost              gain turned up by (dB)
 *     $bode_usedKp, $bode_usedKi, $bode_usedKd   gains after the boost
 *     A margin of 999 means nothing limits it; -1 elsewhere means "none".
 *   Stored column vectors (one row per frequency):
 *     $bode_f, $bode_lf        frequency (Hz) and its log10
 *     $bode_mag, $bode_phase   open loop, dB and degrees
 *     $bode_re, $bode_im       open loop as a point in the complex plane
 *     $bode_cl                 closed loop, dB
 * ============================================================================= */

#ifndef BODE_H
#define BODE_H

#include "parse.h"

/*************************************************************
 * Function:    run_bode
 * Input:       args (const char*) — everything after "bode"
 * Output:      void — prints a report, stores $bode_* variables
 * Description: Builds the open loop (controller x system x delay),
 *              sweeps it over frequency, finds the stability
 *              margins and decides whether the closed loop is
 *              stable.
 *************************************************************/
void run_bode(const char *args);

#endif /* BODE_H */
