/* =============================================================================
 * File:         stepper_graph.h
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-04
 * Description:  Interactive plot for the stepping motor (stepper) in Mathrix.
 *
 *               Left side, the motor itself at one moment of the move:
 *                 cross-section    — eight stator poles, lit by their phase
 *                                    current and marked with the N or S face
 *                                    they show the rotor; the toothed rotor
 *                                    turns underneath
 *                 current vectors  — coil A and coil B currents as arrows,
 *                                    their sum in white, where the driver is
 *                                    pointing (teal) and where the rotor
 *                                    actually is (peach).  The gap between
 *                                    those two is the lag; past 180° the
 *                                    rotor slips a tooth
 *               Right side, the whole move against time:
 *                 position         — commanded steps against the rotor, with
 *                                    every slipped tooth marked in red
 *                 speed            — profile against the rotor
 *                 currents         — coil A and coil B
 *
 *               Mouse and buttons as in every motor window (motor_graph.h):
 *               Play / Pause, playback speed, Restart; click or drag on a time
 *               plot to jump there; hover to read values.
 *
 *               All numbers come from parse ($step_*); fetched once when the
 *               window opens.
 * ============================================================================= */

#ifndef STEPPER_GRAPH_H
#define STEPPER_GRAPH_H

/*************************************************************
 * Function:    graph_window_open_stepper
 * Input:       void — reads the $step_* results from parse
 * Output:      void
 * Description: Fetches the move's traces and results and opens
 *              the interactive stepper window.  Called by
 *              input_form.c when plot_type == PLOT_STEPPER.
 *************************************************************/
void graph_window_open_stepper(void);

#endif /* STEPPER_GRAPH_H */
