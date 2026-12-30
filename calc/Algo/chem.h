/* =============================================================================
 * File:         chem.h
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-30
 * Description:  Chemistry graph algorithms for the math shell (Calc).
 *               Math lives here.  Drawing lives in Mathrix.
 *
 *   chem smiles=<smiles> [action=draw|rings|path|substructure|canonical|map]
 *        [query=<smiles>] [from=<atom>] [to=<atom>]
 *
 *   Everything is 0-based in stored matrices.  Printed reports use 1-based
 *   atom numbers, as chemists count them.
 *
 *   Stored scalars:
 *     $chem_natoms, $chem_nbonds, $chem_nrings
 *     $chem_mode            0 draw, 1 rings, 2 path, 3 substructure,
 *                           4 canonical, 5 map
 *     $chem_path_len        atoms on the shortest path (0 = none)
 *     $chem_match_count     number of substructure matches (0 = none)
 *     $chem_map_size        atoms in the best common mapping (0 = none)
 *
 *   Stored matrices (for Mathrix):
 *     $chem_info       N x 3   [atomic number, aromatic, charge]
 *     $chem_bonds      M x 3   [atom a, atom b, bond order 1/2/3, 4 aromatic]
 *     $chem_xy         N x 2   ring-aware 2D coordinates
 *     $chem_ring_bond  M x 1   ring id + 1, or 0 if not in a ring
 *     $chem_ring_atom  N x 1   ring id + 1, or 0 if not in a ring
 *     $chem_path       P x 1   atom indices along the shortest path
 *     $chem_match      Q x 1   target atom for each query atom (first match)
 *     $chem_rank       N x 1   canonical label (1..N)
 *     $chem_map        K x 2   [atom in smiles, atom in query] pairs
 *     $chem_q_info     N x 3   query molecule, for substructure and map
 *     $chem_q_bonds    M x 3   query molecule bonds
 *     $chem_q_xy       N x 2   query molecule coordinates
 * ============================================================================= */

#ifndef CHEM_H
#define CHEM_H

/*************************************************************
 * Function:    run_chem
 * Input:       args (const char*) — everything after "chem"
 * Output:      void — prints a report, stores $chem_* variables
 * Description: Reads a SMILES molecule, builds its graph, then runs
 *              the chosen action.  Coordinates and ring data are
 *              always stored so Mathrix can draw any action.
 *************************************************************/
void run_chem(const char *args);

#endif /* CHEM_H */
