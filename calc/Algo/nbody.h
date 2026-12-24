/* =============================================================================
 * File:         nbody.h
 * Author:       Bryan Wilcutt
 * Date Started: 2026-12-23
 * Description:  N-body solar system simulator for the math shell.  The Sun,
 *               the eight planets, the Moon, Pluto and (optionally) one
 *               asteroid all pull on each other.  Provides run_nbody(),
 *               dispatched from main() when the user types "nbody ...".
 *
 *   nbody [start=<date>] [years=<>]
 *         [a=<AU> e=<> i=<deg> om=<deg> w=<deg> M=<deg> epoch=<JD>]
 *         [body=<name>] [mass=<times>] [speed=<times>]
 *   nbody ?            full usage
 *
 *   Rows of the per-body matrices are bodies, columns are samples, so
 *   "dump $nbody_x start=<body * samples> count=<samples>" is one body.
 *   Body order: Sun Mercury Venus Earth Moon Mars Jupiter Saturn Uranus
 *   Neptune Pluto, then the asteroid if there is one.
 *
 *   Stored scalars:
 *     $nbody_ran        how long the run lasted, years
 *     $nbody_dmin       asteroid's closest approach to Earth, km (-1 = no asteroid)
 *     $nbody_dmin_ld    the same in lunar distances
 *     $nbody_tca_d      days from the start to that approach
 *     $nbody_vrel       speed relative to Earth at that moment, km/s
 *     $nbody_hit        1 = the asteroid struck Earth
 *     $nbody_crash      1 = two bodies collided and the run stopped there
 *     $nbody_shift_e    how far the what-if moved Earth by the end, million km
 *     $nbody_shift_max  the largest such shift of any body, million km
 *     $nbody_err        energy error of the run (0 would be perfect)
 *   Stored matrices, whole run:
 *     $nbody_t                      days from the start            [n x 1]
 *     $nbody_x $nbody_y $nbody_z    positions, AU, ecliptic J2000  [bodies x n]
 *     $nbody_sun $nbody_ear $nbody_spd   distance from the Sun (AU), from
 *                   Earth (AU) and speed round the Sun (km/s) of Mercury,
 *                   Venus, Earth, Mars and the asteroid            [4|5 x n]
 *     $nbody_info                   full-precision summary for the window
 *   Stored only when something was changed (body=):
 *     $nbody_rx $nbody_ry $nbody_rz the same run with nothing changed
 *     $nbody_shift                  distance between the two, million km
 *   Stored only when the asteroid passes close to Earth:
 *     $nfly_t $nfly_x $nfly_y $nfly_z    a finely timed look at that pass
 *     $nfly_ear $nfly_moon $nfly_rel     asteroid's distance from Earth and
 *                   from the Moon (lunar distances), speed past Earth (km/s)
 * ============================================================================= */

#ifndef NBODY_H
#define NBODY_H

#include "parse.h"

/*************************************************************
 * Function:    run_nbody
 * Input:       args (const char*) — everything after "nbody"
 * Output:      void — prints a report, stores $nbody_* and $nfly_*
 * Description: Runs the solar system forward from the start date
 *              under everybody's gravity, with an optional asteroid
 *              and an optional "what if" change to one body.
 *************************************************************/
void run_nbody(const char *args);

#endif /* NBODY_H */
