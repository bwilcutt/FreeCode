#ifndef PID_H
#define PID_H
 
/*************************************************************
 * pid.h — PID controller for the math shell
 *
 * Provides run_pid(), dispatched from main() when the user
 * types any "pid ..." command.
 *
 * Sub-commands:
 *
 *   pid step  Kp=<> Ki=<> Kd=<> sp=<> pv=<> dt=<>
 *             [imin=<> imax=<>] [omin=<> omax=<>]
 *   Stored scalars:
 *     $pid_out        — control output
 *     $pid_error      — current error (sp - pv)
 *     $pid_integral   — accumulated integral (persists across calls)
 *     $pid_prev_err   — previous error (persists across calls)
 *
 *   pid sim   Kp=<> Ki=<> Kd=<> sp=<> pv0=<> dt=<> n=<>
 *             gain=<> tau=<> [imin=<> imax=<>] [omin=<> omax=<>]
 *   Stored scalars (final step values):
 *     $pid_pv         — final process variable
 *     $pid_out        — final control output
 *     $pid_integral   — final integral accumulator
 *     $pid_prev_err   — final previous error
 *   Stored matrix column vectors (full time series, n+1 points):
 *     $pid_pv_vec     — process variable at every step (plottable)
 *     $pid_out_vec    — control output at every step   (plottable)
 *
 *   pid tune  method=zn   Ku=<> Tu=<>           [type=P|PI|PID]
 *   pid tune  method=znol K=<> L=<> tau=<>      [type=P|PI|PID]
 *   pid tune  method=cc   K=<> L=<> tau=<>      [type=P|PI|PID]
 *   Stored scalars:
 *     $pid_Kp, $pid_Ki, $pid_Kd, $pid_Ti, $pid_Td
 *
 *   pid reset
 *     Zeroes $pid_integral and $pid_prev_err.
 *************************************************************/
 
#include "parse.h"

/*************************************************************
 * Struct:      PidCtl
 * Description: One PID controller's gains, limits and memory.
 *              The same control law run_pid() uses, packaged so
 *              other algorithms (bldc, and the stepper to come)
 *              call it instead of growing their own copy.
 *
 *   Kp, Ki, Kd   — parallel-form gains
 *   imin, imax   — integrator clamp (anti-windup)
 *   omin, omax   — output clamp (saturation)
 *   integral     — accumulated integral of error * dt
 *   prev_err     — error from the previous tick
 *   derivative   — derivative term from the most recent tick
 *   first        — 1 until the first tick, so the derivative
 *                  doesn't kick on a previous error that never was
 *************************************************************/
typedef struct
{
    double Kp, Ki, Kd;
    double imin, imax;
    double omin, omax;
    double integral;
    double prev_err;
    double derivative;
    int    first;
} PidCtl;

/*************************************************************
 * Function:    pid_clamp
 * Input:       v (double) — value; lo, hi (double) — bounds
 * Output:      double — v limited to [lo, hi]
 * Description: Shared saturation helper.
 *************************************************************/
double pid_clamp(double v, double lo, double hi);

/*************************************************************
 * Function:    pid_ctl_init
 * Input:       c (PidCtl*) — controller to set up
 *              Kp, Ki, Kd (double) — gains
 *              imin, imax (double) — integrator clamp
 *              omin, omax (double) — output clamp
 * Output:      void
 * Description: Sets gains and limits, zeroes the memory and
 *              marks the controller as not yet ticked.
 *************************************************************/
void pid_ctl_init(PidCtl *c, double Kp, double Ki, double Kd,
                  double imin, double imax, double omin, double omax);

/*************************************************************
 * Function:    pid_update
 * Input:       c     (PidCtl*) — controller
 *              error (double)  — setpoint minus measurement
 *              dt    (double)  — time since the last tick
 * Output:      double — clamped controller output
 * Description: One tick of  u = Kp*e + Ki*∫e dt + Kd*de/dt
 *              with integrator and output clamps.
 *************************************************************/
double pid_update(PidCtl *c, double error, double dt);

void run_pid(const char *args);
 
#endif /* PID_H */
 