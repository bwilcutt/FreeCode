/* =============================================================================
 * File:         chem_graph.h
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-30
 * Description:  Interactive chemistry drawing for Mathrix.  Calc does all the
 *               mathematics and graph work; this file only fetches the stored
 *               $chem_* variables and draws them.
 *
 *               draw          molecule with element labels and bond orders
 *               rings         SSSR ring bonds colored by ring
 *               path          click two atoms to find the shortest path
 *               substructure  matched atoms and bonds highlighted green
 *               canonical     canonical label shown beside every atom
 *               map           two molecules side by side, mapped atoms haloed
 * ============================================================================= */

#ifndef CHEM_GRAPH_H
#define CHEM_GRAPH_H

/*************************************************************
 * Function:    graph_window_open_chem
 * Input:       void — reads the $chem_* results from parse
 * Output:      void
 * Description: Fetches the molecule, its coordinates and action results,
 *              then opens the interactive Chemistry Graph window.  Called
 *              by input_form.c when plot_type == PLOT_CHEM.
 *************************************************************/
void graph_window_open_chem(void);

#endif /* CHEM_GRAPH_H */
