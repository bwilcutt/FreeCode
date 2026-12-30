/* =============================================================================
 * File:         chem_lab.h
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-30
 * Description:  Chemistry lab calculations for Calc.  All numbers and curves
 *               are made here; Mathrix only draws them.
 *
 *   titration   acid/base titration curve, pH against added volume
 *   kinetics    concentration against time for order 0, 1 or 2
 *   reaction    energy profile against reaction progress
 *   maxwell     Maxwell-Boltzmann molecular speed distribution
 *   phase       phase diagram boundary curves (water or CO2)
 *   electrochem Nernst cell potential against log10(Q)
 *   spectrum    stick spectrum from comma-separated peak lists
 *   atomic      electron shell counts for element Z
 *   periodic    periodic table heatmap grid for Z = 1..54
 * ============================================================================= */

#ifndef CHEM_LAB_H
#define CHEM_LAB_H

void run_titration(const char *args);
void run_kinetics(const char *args);
void run_reaction(const char *args);
void run_maxwell(const char *args);
void run_phase(const char *args);
void run_electrochem(const char *args);
void run_spectrum(const char *args);
void run_atomic(const char *args);
void run_periodic(const char *args);

#endif /* CHEM_LAB_H */
