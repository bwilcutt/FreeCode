/* =============================================================================
 * File:         nbody_graph.h
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-23
 * Description:  Interactive plot for the N-body simulator (nbody) in Mathrix.
 *
 *               Left side, the map: the solar system at one moment, moving.
 *                 scroll           zoom, from the whole system down to Earth
 *                 drag             spin it and tip it on its side
 *                 hollow rings     where a body would really have been, when
 *                                  the run changed something (a "what if")
 *               Right side, the whole run against time:
 *                 distance from the Sun
 *                 distance from Earth, with the asteroid's closest pass marked
 *                 speed — or, in a what-if, how far everyone was moved
 *
 *               Buttons: the view (inner planets, all planets, Earth and
 *               Moon), the trails, and — when the asteroid passes close to
 *               Earth — a slow-motion look at the flyby.  Play / Pause,
 *               playback speed, Restart and scrubbing on the time plots are
 *               the same as in every motor window (motor_graph.h).
 *
 *               All numbers come from parse ($nbody_*, $nfly_*); fetched once
 *               when the window opens.
 * ============================================================================= */

#ifndef NBODY_GRAPH_H
#define NBODY_GRAPH_H

/*************************************************************
 * Function:    graph_window_open_nbody
 * Input:       void — reads the $nbody_* results from parse
 * Output:      void
 * Description: Fetches the orbits and results and opens the
 *              interactive solar system window.  Called by
 *              input_form.c when plot_type == PLOT_NBODY.
 *************************************************************/
void graph_window_open_nbody(void);

#endif /* NBODY_GRAPH_H */
