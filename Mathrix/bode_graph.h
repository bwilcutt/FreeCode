/* =============================================================================
 * File:         bode_graph.h
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-26
 * Description:  Interactive frequency response (Bode) plot for Mathrix.
 *
 *               What the user can do:
 *                 Gain slider     — turn the controller up or down; the plots,
 *                                   the margins and the verdict all follow
 *                 Play / Pause    — sweep up through the frequencies
 *                 click or drag   — on any plot, go to that frequency
 *                 hover           — read the values under the mouse
 *
 *               All numbers come from parse ($bode_*), including after every
 *               move of the slider: the window asks parse to run the same loop
 *               again with the new gain, and only draws the answer.
 * ============================================================================= */

#ifndef BODE_GRAPH_H
#define BODE_GRAPH_H

/*************************************************************
 * Function:    graph_window_open_bode
 * Input:       void — reads the $bode_* results from parse
 * Output:      void
 * Description: Fetches the loop's response and margins and opens
 *              the interactive window.  Called by input_form.c
 *              when plot_type == PLOT_BODE.
 *************************************************************/
void graph_window_open_bode(void);

#endif /* BODE_GRAPH_H */
