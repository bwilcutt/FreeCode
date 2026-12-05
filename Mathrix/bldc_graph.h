/* =============================================================================
 * File:         bldc_graph.h
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-04
 * Description:  Interactive plot for the brushless DC motor (bldc) in Mathrix.
 *
 *               Left side, the motor itself at one moment of the run:
 *                 cross-section    — stator coils glow with their phase
 *                                    current (dot = current out of the page,
 *                                    cross = into it); the magnet rotor turns
 *                 current vectors  — the three phase currents as arrows on
 *                                    their a / b / c axes, their sum in white,
 *                                    and the d and q axes turning with the
 *                                    magnet.  Good control keeps the white
 *                                    arrow on q: all torque, no wasted d.
 *               Right side, the whole run against time:
 *                 speed            — actual against command (dashed)
 *                 currents         — iq and id, or the three phase currents
 *                 torque           — what the motor makes against the load
 *
 *               What the mouse and buttons do:
 *                 Play / Pause     — run the motor through the run in slow
 *                                    motion; a cursor sweeps the time plots
 *                 click or drag    — on any time plot, jump the motor to
 *                                    that moment
 *                 hover            — read the values under the mouse
 *                 Currents button  — dq currents or the three phase currents
 *                 Playback button  — slow, normal or fast
 *
 *               All numbers come from parse ($bldc_*); this file fetches
 *               them once when the window opens and then only draws.
 * ============================================================================= */

#ifndef BLDC_GRAPH_H
#define BLDC_GRAPH_H

/*************************************************************
 * Function:    graph_window_open_bldc
 * Input:       void — reads the $bldc_* results from parse
 * Output:      void
 * Description: Fetches the run's traces and results and opens
 *              the interactive motor window.  Called by
 *              input_form.c when plot_type == PLOT_BLDC.
 *************************************************************/
void graph_window_open_bldc(void);

#endif /* BLDC_GRAPH_H */
