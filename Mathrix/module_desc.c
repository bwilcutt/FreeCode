#include "module_desc.h"
#include <string.h>
#include <stdio.h>

/* ═══════════════════════════════════════════════════════════
   CHOICE LISTS
   Shared option arrays referenced by PT_CHOICE parameters.
   ═══════════════════════════════════════════════════════════ */

static const char *units_choices[]      = { "si", "us", NULL };
static const char *beam_type_choices[]  = { "ss", "cant", NULL };
static const char *beam_load_choices[]  = { "point", "udl", NULL };
static const char *bern_solve_choices[] = { "P1","V1","z1","P2","V2","z2", NULL };
static const char *gas_solve_choices[]  = { "P", "V", "n", "T", NULL };
static const char *heat_solve_choices[] = { "Q", "k", "A", "L", "T1", "T2", NULL };
static const char *pid_mode_choices[]   = { "sim", "step", "tune", "reset", NULL };
static const char *pid_type_choices[]   = { "PID", "PI", "P", NULL };
static const char *pid_method_choices[] = { "zn", "znol", "cc", NULL };
static const char *sch_units_choices[]  = { "au", "ev", NULL };
static const char *step_ms_choices[]    = { "1", "2", "4", "8", "16", "32", "64", "128", "256", NULL };
static const char *bode_sys_choices[]   = { "pid", "motor", "custom", NULL };
static const char *step_prof_choices[]  = { "trap", "scurve", NULL };
static const char *nbody_body_choices[] = { "none", "sun", "mercury", "venus", "earth", "moon",
                                            "mars", "jupiter", "saturn", "uranus", "neptune",
                                            "pluto", "asteroid", NULL };
static const char *chem_action_choices[] = { "draw", "rings", "path",
                                             "substructure", "canonical", "map", NULL };
static const char *chem_acid_choices[]   = { "strong", "weak", NULL };
static const char *chem_base_choices[]   = { "strong", "weak", NULL };
static const char *chem_yesno_choices[]  = { "no", "yes", NULL };
static const char *chem_phase_choices[]  = { "water", "co2", NULL };
static const char *chem_spec_choices[]   = { "mass", "ir", "nmr", NULL };
static const char *chem_prop_choices[]   = { "electronegativity", "atomic_number", NULL };
static const char *chem_kin_choices[]    = { "0", "1", "2", NULL };

/* ═══════════════════════════════════════════════════════════
   DESCRIPTOR TABLE
   One entry per parse command.  Terminated by {NULL}.
   ═══════════════════════════════════════════════════════════ */

const ModuleDesc modules[] =
{
    /* ── Reynolds Number ───────────────────────────────────── */
    {
        "reynolds",
        "Reynolds Number",
        "Fluids",
        "Calculates the Reynolds number to classify flow regime",
        {
            { "V",   "Velocity",          "m/s",    PT_SCALAR, NULL, NULL, 1,
              "Mean flow velocity" },
            { "D",   "Diameter",          "m",      PT_SCALAR, NULL, NULL, 1,
              "Pipe or channel diameter" },
            { "nu",  "Kinematic visc.",   "m²/s",   PT_SCALAR, NULL, NULL, 0,
              "Kinematic viscosity (use instead of rho+mu)" },
            { "rho", "Density",           "kg/m³",  PT_SCALAR, NULL, NULL, 0,
              "Fluid density (use with mu)" },
            { "mu",  "Dynamic visc.",     "Pa·s",   PT_SCALAR, NULL, NULL, 0,
              "Dynamic viscosity (use with rho)" },
        },
        5,
        {
            { "Re", "Reynolds number", "", 0, "" },
        },
        1,
        1, PLOT_REYNOLDS, "Reynolds Number"
    },

    /* ── Navier-Stokes Cavity ──────────────────────────────── */
    {
        "navier",
        "Navier-Stokes Cavity",
        "Fluids",
        "Steady 2D flow in a square box whose lid slides sideways, checked "
        "against the published Ghia (1982) results at Re = 100, 400 and 1000",
        {
            { "Re",    "Reynolds number",  "",       PT_SCALAR, NULL, "100",    0,
              "Leave blank to work it out from lid speed, box size and viscosity" },
            { "V",     "Lid speed",        "m/s",    PT_SCALAR, NULL, NULL,     0,
              "Speed of the sliding lid (used only when Re is blank)" },
            { "D",     "Box size",         "m",      PT_SCALAR, NULL, NULL,     0,
              "Side length of the square box (used only when Re is blank)" },
            { "nu",    "Kinematic visc.",  "m²/s",   PT_SCALAR, NULL, NULL,     0,
              "Kinematic viscosity (use instead of rho+mu)" },
            { "rho",   "Density",          "kg/m³",  PT_SCALAR, NULL, NULL,     0,
              "Fluid density (use with mu)" },
            { "mu",    "Dynamic visc.",    "Pa·s",   PT_SCALAR, NULL, NULL,     0,
              "Dynamic viscosity (use with rho)" },
            { "N",     "Grid points",      "",       PT_SCALAR, NULL, "65",     0,
              "Points along each side; more is slower but more accurate. "
              "Use 129 or more for Re = 1000" },
            { "tol",   "Settle tolerance", "",       PT_SCALAR, NULL, "1e-5",   0,
              "How still the flow must be before it counts as settled" },
            { "maxit", "Max steps",        "",       PT_SCALAR, NULL, "400000", 0,
              "Give up after this many time steps if the flow has not settled" },
        },
        9,
        {
            { "navier_Re",     "Reynolds number",        "",  0, ""  },
            { "navier_psimin", "Main vortex strength",   "",  0, ""  },
            { "navier_xc",     "Main vortex centre x",   "",  0, ""  },
            { "navier_yc",     "Main vortex centre y",   "",  0, ""  },
            { "navier_err",    "Worst difference from Ghia", "", 0, "" },
            { "navier_conv",   "Settled (1 = yes)",      "",  0, ""  },
            { "navier_steps",  "Time steps taken",       "",  0, ""  },
            { "navier_y",      "Height on centre line",  "",  1, "x" },
            { "navier_u",      "Horizontal speed",       "",  1, "y" },
            { "navier_x",      "Position on centre line","",  1, ""  },
            { "navier_v",      "Vertical speed",         "",  1, ""  },
        },
        11,
        1, PLOT_NAVIER, "Navier-Stokes Cavity"
    },

    /* ── Channel Flow (Cylinder) ───────────────────────────── */
    {
        "channel",
        "Channel Flow (Cylinder)",
        "Fluids",
        "Flow through a channel past a cylinder: drag, lift, pressure drop and "
        "vortex shedding.  Defaults are the DFG benchmark (Schäfer & Turek 1996)",
        {
            { "Re",  "Reynolds number",  "",       PT_SCALAR, NULL, "20",    0,
              "Sets the inlet speed for you.  Leave blank to use Peak inlet "
              "speed instead.  20 and 100 are the benchmark cases" },
            { "U",   "Peak inlet speed", "m/s",    PT_SCALAR, NULL, NULL,    0,
              "Fastest speed at the inlet, mid-channel (used only when "
              "Reynolds number is blank)" },
            { "nu",  "Kinematic visc.",  "m²/s",   PT_SCALAR, NULL, "0.001", 0,
              "Kinematic viscosity of the fluid" },
            { "rho", "Density",          "kg/m³",  PT_SCALAR, NULL, "1",     0,
              "Fluid density — scales the forces and pressure" },
            { "L",   "Channel length",   "m",      PT_SCALAR, NULL, "2.2",   0,
              "Length of the channel" },
            { "H",   "Channel height",   "m",      PT_SCALAR, NULL, "0.41",  0,
              "Height of the channel, wall to wall" },
            { "cx",  "Cylinder x",       "m",      PT_SCALAR, NULL, "0.2",   0,
              "Distance of the cylinder centre from the inlet" },
            { "cy",  "Cylinder y",       "m",      PT_SCALAR, NULL, "0.2",   0,
              "Height of the cylinder centre above the bottom wall" },
            { "D",   "Cylinder diameter","m",      PT_SCALAR, NULL, "0.1",   0,
              "Diameter of the cylinder" },
            { "res", "Grid cells across","",       PT_SCALAR, NULL, "10",    0,
              "Grid cells across the cylinder.  10 takes seconds; 20 is "
              "about twice as accurate but takes minutes" },
            { "t",   "Longest time",     "s",      PT_SCALAR, NULL, "30",    0,
              "Stop after this much simulated time if the flow has not "
              "settled.  Use 8 or more to see vortex shedding" },
            { "tol", "Settle tolerance", "",       PT_SCALAR, NULL, "1e-4",  0,
              "How still the flow must be before it counts as settled" },
        },
        12,
        {
            { "channel_cd",     "Drag coefficient",           "",   0, ""  },
            { "channel_cl",     "Lift coefficient",           "",   0, ""  },
            { "channel_cdmax",  "Largest drag coefficient",   "",   0, ""  },
            { "channel_clmax",  "Largest lift coefficient",   "",   0, ""  },
            { "channel_dp",     "Pressure drop over cylinder","Pa", 0, ""  },
            { "channel_st",     "Strouhal number (0 = none)", "",   0, ""  },
            { "channel_steady", "Settled (1 = yes)",          "",   0, ""  },
            { "channel_time",   "Simulated time",             "s",  0, ""  },
            { "channel_steps",  "Time steps taken",           "",   0, ""  },
            { "channel_tv",     "Time",                       "s",  1, "x" },
            { "channel_cdv",    "Drag coefficient history",   "",   1, "y" },
            { "channel_clv",    "Lift coefficient history",   "",   1, ""  },
        },
        12,
        1, PLOT_CHANNEL, "Channel Flow Past a Cylinder"
    },

    /* ── Two Slits Against One ─────────────────────────────── */
    {
        "slittest",
        "Two Slits Against One",
        "Fluids",
        "Does a fluid make a double-slit pattern?  Massless particles ride the "
        "flow through two slits, then one, and are scored against wave optics "
        "over a range of Reynolds numbers.  Takes a few minutes",
        {
            { "Re_min",   "Lowest Reynolds no.",  "",  PT_SCALAR, NULL, "10",   0,
              "Start of the sweep, measured on the jet through a slit" },
            { "Re_max",   "Highest Reynolds no.", "",  PT_SCALAR, NULL, "1000", 0,
              "End of the sweep.  Past about 1000, raise Grid cells across "
              "or the fluid acts thicker than asked" },
            { "Re_steps", "Reynolds numbers",     "",  PT_SCALAR, NULL, "8",    0,
              "How many to try, evenly spread on a log scale.  Each one "
              "takes about 15 seconds" },
            { "a",        "Slit width",           "m", PT_SCALAR, NULL, "0.02", 0,
              "Width of each slit" },
            { "d",        "Slit separation",      "m", PT_SCALAR, NULL, "0.08", 0,
              "Distance between the two slits, centre to centre" },
            { "w",        "Wall thickness",       "m", PT_SCALAR, NULL, "0.02", 0,
              "Thickness of the wall the slits are cut in" },
            { "H",        "Channel height",       "m", PT_SCALAR, NULL, "0.8",  0,
              "Height of the channel, which is also the height of the screen" },
            { "Ls",       "Wall to screen",       "m", PT_SCALAR, NULL, "0.45", 0,
              "How far behind the wall the screen sits" },
            { "res",      "Grid cells across",    "",  PT_SCALAR, NULL, "4",    0,
              "Grid cells across one slit.  Doubling it is far more "
              "accurate and about 8 times slower" },
        },
        9,
        {
            { "slit_best",   "Best two-slit match (0 to 1)",   "", 0, ""  },
            { "slit_bestRe", "Reynolds number of best match",  "", 0, ""  },
            { "slit_re",     "Reynolds numbers tried",         "", 1, "x" },
            { "slit_match2", "Two-slit match",                 "", 1, "y" },
            { "slit_match1", "One-slit match",                 "", 1, ""  },
            { "slit_lambda", "Fitted wavelength",              "m", 1, "" },
        },
        6,
        1, PLOT_SLITTEST, "Two Slits Against One"
    },

    /* ── Manning's Equation ────────────────────────────────── */
    {
        "manning",
        "Manning's Equation",
        "Hydraulics",
        "Open-channel flow velocity, discharge, and Froude number",
        {
            { "n",     "Manning's n",      "",    PT_SCALAR, NULL, NULL, 1,
              "Roughness coefficient" },
            { "R",     "Hydraulic radius", "m",   PT_SCALAR, NULL, NULL, 1,
              "Cross-sectional area / wetted perimeter" },
            { "S",     "Channel slope",    "m/m", PT_SCALAR, NULL, NULL, 1,
              "Longitudinal slope (e.g. 1/500)" },
            { "A",     "Flow area",        "m²",  PT_SCALAR, NULL, NULL, 0,
              "Cross-sectional flow area (required for Q and Fr)" },
            { "D",     "Hydraulic depth",  "m",   PT_SCALAR, NULL, NULL, 0,
              "Mean hydraulic depth A/T (required for Fr)" },
            { "units", "Unit system",      "",    PT_CHOICE, units_choices, "si", 0,
              "SI (m/s) or US customary (ft/s)" },
        },
        6,
        {
            { "manning_V",  "Velocity",      "m/s",  0, "" },
            { "manning_Q",  "Discharge",     "m³/s", 0, "" },
            { "manning_Fr", "Froude number", "",     0, "" },
        },
        3,
        1, PLOT_MANNING, "Manning's Equation"
    },

    /* ── Darcy-Weisbach ────────────────────────────────────── */
    {
        "darcy",
        "Darcy-Weisbach",
        "Fluids",
        "Pipe head loss and pressure drop using Darcy-Weisbach",
        {
            { "f",     "Friction factor", "",    PT_SCALAR, NULL, NULL, 1,
              "Darcy friction factor" },
            { "L",     "Pipe length",     "m",   PT_SCALAR, NULL, NULL, 1,
              "Length of pipe" },
            { "D",     "Diameter",        "m",   PT_SCALAR, NULL, NULL, 1,
              "Internal pipe diameter" },
            { "V",     "Velocity",        "m/s", PT_SCALAR, NULL, NULL, 1,
              "Mean flow velocity" },
            { "units", "Unit system",     "",    PT_CHOICE, units_choices, "si", 0,
              "SI or US customary" },
        },
        5,
        {
            { "darcy_hf",     "Head loss", "m",    0, "" },
            { "darcy_dP_rho", "ΔP/ρ",      "J/kg", 0, "" },
        },
        2,
        1, PLOT_DARCY, "Darcy-Weisbach"
    },

    /* ── Bernoulli ─────────────────────────────────────────── */
    {
        "bernoulli",
        "Bernoulli's Equation",
        "Fluids",
        "Solve for any one Bernoulli variable given the others",
        {
            { "P1",    "Pressure 1",  "Pa",   PT_SCALAR, NULL, "0",    0,
              "Upstream pressure" },
            { "V1",    "Velocity 1",  "m/s",  PT_SCALAR, NULL, "0",    0,
              "Upstream velocity" },
            { "z1",    "Elevation 1", "m",    PT_SCALAR, NULL, "0",    0,
              "Upstream elevation" },
            { "P2",    "Pressure 2",  "Pa",   PT_SCALAR, NULL, "0",    0,
              "Downstream pressure" },
            { "V2",    "Velocity 2",  "m/s",  PT_SCALAR, NULL, "0",    0,
              "Downstream velocity" },
            { "z2",    "Elevation 2", "m",    PT_SCALAR, NULL, "0",    0,
              "Downstream elevation" },
            { "rho",   "Density",     "kg/m³",PT_SCALAR, NULL, "1000", 0,
              "Fluid density" },
            { "solve", "Solve for",   "",     PT_CHOICE, bern_solve_choices, "P2", 1,
              "Which variable to solve for" },
        },
        8,
        {
            { "bern_P1", "Pressure 1",  "Pa",  0, "" },
            { "bern_V1", "Velocity 1",  "m/s", 0, "" },
            { "bern_z1", "Elevation 1", "m",   0, "" },
            { "bern_P2", "Pressure 2",  "Pa",  0, "" },
            { "bern_V2", "Velocity 2",  "m/s", 0, "" },
            { "bern_z2", "Elevation 2", "m",   0, "" },
        },
        6,
        1, PLOT_BERNOULLI, "Bernoulli's Equation"
    },

    /* ── Orifice Flow ──────────────────────────────────────── */
    {
        "orifice",
        "Orifice Flow",
        "Hydraulics",
        "Flow rate and velocity through a submerged orifice",
        {
            { "Cd",    "Discharge coeff", "",   PT_SCALAR, NULL, "0.61", 1,
              "Discharge coefficient (0.61 sharp-edged, 0.98 rounded)" },
            { "A",     "Orifice area",    "m²", PT_SCALAR, NULL, NULL,   1,
              "Cross-sectional area of the orifice" },
            { "h",     "Head",            "m",  PT_SCALAR, NULL, NULL,   1,
              "Driving head above orifice centreline" },
            { "units", "Unit system",     "",   PT_CHOICE, units_choices, "si", 0,
              "SI or US customary" },
        },
        4,
        {
            { "orifice_Q", "Flow rate", "m³/s", 0, "" },
            { "orifice_V", "Velocity",  "m/s",  0, "" },
        },
        2,
        1, PLOT_ORIFICE, "Orifice Flow"
    },

    /* ── Beam Deflection ───────────────────────────────────── */
    {
        "beam",
        "Beam Deflection",
        "Structural",
        "Maximum deflection, moment, and reaction for simple beams",
        {
            { "type", "Support type",    "",    PT_CHOICE, beam_type_choices, "ss",    1,
              "ss = simply supported, cant = cantilever" },
            { "load", "Load type",       "",    PT_CHOICE, beam_load_choices, "point", 1,
              "point = point load, udl = uniformly distributed" },
            { "P",    "Point load",      "N",   PT_SCALAR, NULL, NULL,   0,
              "Applied point load (required for load=point)" },
            { "w",    "UDL intensity",   "N/m", PT_SCALAR, NULL, NULL,   0,
              "Distributed load intensity (required for load=udl)" },
            { "L",    "Span",            "m",   PT_SCALAR, NULL, NULL,   1,
              "Beam span length" },
            { "E",    "Young's modulus", "Pa",  PT_SCALAR, NULL, "200e9",1,
              "Modulus of elasticity" },
            { "I",    "Second moment",   "m⁴",  PT_SCALAR, NULL, NULL,   1,
              "Second moment of area" },
        },
        7,
        {
            { "beam_delta", "Max deflection", "m",   0, "" },
            { "beam_Mmax",  "Max moment",     "N·m", 0, "" },
            { "beam_R",     "Reaction",       "N",   0, "" },
        },
        3,
        1, PLOT_BEAM, "Beam Deflection Diagram"
    },

    /* ── Stress / Strain ───────────────────────────────────── */
    {
        "stress",
        "Axial Stress / Strain",
        "Structural",
        "Axial stress, strain, and deformation for a member",
        {
            { "F", "Axial force",     "N",  PT_SCALAR, NULL, NULL, 1,
              "Applied axial force (positive = tension)" },
            { "A", "Cross-section",   "m²", PT_SCALAR, NULL, NULL, 1,
              "Cross-sectional area" },
            { "E", "Young's modulus", "Pa", PT_SCALAR, NULL, NULL, 0,
              "Modulus of elasticity (required for strain)" },
            { "L", "Member length",   "m",  PT_SCALAR, NULL, NULL, 0,
              "Length (required for deformation)" },
        },
        4,
        {
            { "stress_sigma", "Stress",      "Pa", 0, "" },
            { "stress_eps",   "Strain",      "",   0, "" },
            { "stress_delta", "Deformation", "m",  0, "" },
        },
        3,
        1, PLOT_STRESS, "Axial Stress / Strain"
    },

    /* ── Mohr's Circle ─────────────────────────────────────── */
    {
        "mohrs",
        "Mohr's Circle",
        "Structural",
        "Principal stresses and max shear from a 2-D stress state",
        {
            { "sx",  "σx — normal stress", "Pa", PT_SCALAR, NULL, NULL, 1,
              "Normal stress on x-face" },
            { "sy",  "σy — normal stress", "Pa", PT_SCALAR, NULL, NULL, 1,
              "Normal stress on y-face" },
            { "txy", "τxy — shear stress", "Pa", PT_SCALAR, NULL, NULL, 1,
              "Shear stress on x-face" },
        },
        3,
        {
            { "mohrs_s1",    "Principal σ1", "Pa",  0, "" },
            { "mohrs_s2",    "Principal σ2", "Pa",  0, "" },
            { "mohrs_tmax",  "Max shear",    "Pa",  0, "" },
            { "mohrs_theta", "Angle θp",     "deg", 0, "" },
        },
        4,
        1, PLOT_MOHR, "Mohr's Circle"
    },

    /* ── Ideal Gas Law ─────────────────────────────────────── */
    {
        "idealgas",
        "Ideal Gas Law",
        "Thermo",
        "Solve for any ideal gas variable  PV = nRT",
        {
            { "P",     "Pressure",    "Pa",  PT_SCALAR, NULL, "0", 0,
              "Absolute pressure" },
            { "V",     "Volume",      "m³",  PT_SCALAR, NULL, "0", 0,
              "Volume of gas" },
            { "n",     "Moles",       "mol", PT_SCALAR, NULL, "0", 0,
              "Amount of substance" },
            { "T",     "Temperature", "K",   PT_SCALAR, NULL, "0", 0,
              "Absolute temperature" },
            { "solve", "Solve for",   "",    PT_CHOICE, gas_solve_choices, "P", 1,
              "Which variable to solve for" },
            { "units", "Unit system", "",    PT_CHOICE, units_choices, "si", 0,
              "SI or US customary" },
        },
        6,
        {
            { "gas_P", "Pressure",    "Pa",  0, "" },
            { "gas_V", "Volume",      "m³",  0, "" },
            { "gas_n", "Moles",       "mol", 0, "" },
            { "gas_T", "Temperature", "K",   0, "" },
        },
        4,
        1, PLOT_IDEALGAS, "Ideal Gas Law"
    },


/* ── Heat Conduction ───────────────────────────────────── */
{
    "heatcond",
    "Heat Conduction",
    "Thermo",
    "Fourier's Law: steady-state conduction through a slab  Q = kA(T1-T2)/L",
    {
        { "k",     "Conductivity",      "W/m·K", PT_SCALAR, NULL,         NULL, 1,
          "Thermal conductivity (copper=385, steel=50, glass=1.05, wood=0.12)" },
        { "A",     "Area",              "m²",    PT_SCALAR, NULL,         NULL, 1,
          "Cross-sectional area perpendicular to heat flow" },
        { "L",     "Thickness",         "m",     PT_SCALAR, NULL,         NULL, 1,
          "Slab thickness in direction of heat flow" },
        { "T1",    "Hot-face temp",     "K",     PT_SCALAR, NULL,         NULL, 1,
          "Temperature of the hot face" },
        { "T2",    "Cold-face temp",    "K",     PT_SCALAR, NULL,         NULL, 1,
          "Temperature of the cold face" },
        { "units", "Unit system",       "",      PT_CHOICE, units_choices, "si", 0,
          "SI or US customary" },
        { "solve", "Solve for",         "",      PT_CHOICE, heat_solve_choices, "Q", 0,
          "Leave blank to compute Q, or pick a variable to solve for" },
    },
    7,
    {
        { "heatcond_Q",   "Heat flow rate",    "W",    0, "" },
        { "heatcond_q",   "Heat flux",         "W/m²", 0, "" },
        { "heatcond_Rth", "Thermal resistance","K/W",  0, "" },
        { "heatcond_k",   "Conductivity",      "W/m·K",0, "" },
        { "heatcond_A",   "Area",              "m²",   0, "" },
        { "heatcond_L",   "Thickness",         "m",    0, "" },
        { "heatcond_T1",  "Hot-face temp",     "K",    0, "" },
        { "heatcond_T2",  "Cold-face temp",    "K",    0, "" },
    },
    8,
    1, PLOT_HEATCOND, "Heat Conduction"
},
    /* ── Specific Heat ─────────────────────────────────────── */
    {
        "specheat",
        "Specific Heat",
        "Thermo",
        "Q = m·c·ΔT — solve for any variable",
        {
            { "m",     "Mass",         "kg",     PT_SCALAR, NULL, "0", 0,
              "Mass of the substance" },
            { "c",     "Specific heat","J/kg·K", PT_SCALAR, NULL, "0", 0,
              "Specific heat capacity" },
            { "dT",    "Temp change",  "K",      PT_SCALAR, NULL, "0", 0,
              "Temperature change" },
            { "Q",     "Heat energy",  "J",      PT_SCALAR, NULL, "0", 0,
              "Heat transferred (leave 0 when solving for Q)" },
            { "solve", "Solve for",   "",        PT_CHOICE, heat_solve_choices, "Q", 1,
              "Which variable to solve for" },
        },
        5,
        {
            { "heat_Q",  "Heat energy",  "J",      0, "" },
            { "heat_m",  "Mass",         "kg",     0, "" },
            { "heat_c",  "Specific heat","J/kg·K", 0, "" },
            { "heat_dT", "Temp change",  "K",      0, "" },
        },
        4,
        1, PLOT_SPECHEAT, "Specific Heat "
    },

    /* ── PID Controller ────────────────────────────────────── */
    {
        "pid",
        "PID Controller",
        "Control Systems",
        "PID step, simulation, tuning, and reset",
        {
            /* index 0 — mode (positional, default sim) */
            { "mode",   "Mode",            "",  PT_CHOICE, pid_mode_choices,   "sim", 1,
              "sim=simulation, step=single step, tune=auto-tune, reset=clear" },
            /* index 1-6 — common params */
            { "Kp",     "Kp",              "",  PT_SCALAR, NULL, "1",   0,
              "Proportional gain" },
            { "Ki",     "Ki",              "",  PT_SCALAR, NULL, "0",   0,
              "Integral gain" },
            { "Kd",     "Kd",              "",  PT_SCALAR, NULL, "0",   0,
              "Derivative gain" },
            { "sp",     "Setpoint",        "",  PT_SCALAR, NULL, "1",   0,
              "Desired setpoint" },
            { "pv",     "Process var",     "",  PT_SCALAR, NULL, "0",   0,
              "Current process variable (step mode only)" },
            { "dt",     "Time step",       "s", PT_SCALAR, NULL, "0.1", 0,
              "Time step" },
            /* index 7-9 — sim-only params */
            { "pv0",    "Initial PV",      "",  PT_SCALAR, NULL, "0",   0,
              "Initial process variable (sim mode)" },
            { "n",      "Steps",           "",  PT_SCALAR, NULL, "100", 0,
              "Number of simulation steps (sim mode)" },
            { "gain",   "Plant gain",      "",  PT_SCALAR, NULL, "1",   0,
              "Plant gain K (sim mode)" },
            { "tau",    "Plant tau",       "s", PT_SCALAR, NULL, "1",   0,
              "Plant time constant (sim mode)" },
            /* index 11-12 — tune-only params */
            { "method", "Tune method",     "",  PT_CHOICE, pid_method_choices, "zn", 0,
              "zn=Ziegler-Nichols, znol=ZN open-loop, cc=Cohen-Coon" },
            { "type",   "Controller type", "",  PT_CHOICE, pid_type_choices,   "PID",0,
              "P, PI, or PID controller" },
        },
        13,
        {
            { "pid_out",      "Output",          "", 0, ""  },
            { "pid_error",    "Error",           "", 0, ""  },
            { "pid_integral", "Integral",        "", 0, ""  },
            { "pid_pv",       "Process var",     "", 0, ""  },
            { "pid_Kp",       "Tuned Kp",        "", 0, ""  },
            { "pid_Ki",       "Tuned Ki",        "", 0, ""  },
            { "pid_Kd",       "Tuned Kd",        "", 0, ""  },
            { "pid_pv_vec",   "PV time series",  "", 1, "y" },
            { "pid_out_vec",  "Output series",   "", 1, ""  },
        },
        9,
        1, PLOT_LINE, "PID Simulation — Process Variable"
    },

    /* ── Brushless DC Motor ────────────────────────────────── */
    {
        "bldc",
        "Brushless DC Motor",
        "Control Systems",
        "Field-oriented control of a brushless DC motor: it spins up to the "
        "speed you ask for, then a load lands on it part way through.  Leave "
        "the speed loop gains blank and they are worked out for you",
        {
            { "R",     "Phase resistance",   "Ω",          PT_SCALAR, NULL, "0.5",    0,
              "Resistance of one phase winding (datasheet: phase-to-phase ÷ 2)" },
            { "L",     "Phase inductance",   "H",          PT_SCALAR, NULL, "0.0005", 0,
              "Inductance of one phase winding (datasheet: phase-to-phase ÷ 2)" },
            { "Kt",    "Torque constant",    "N·m/A",      PT_SCALAR, NULL, "0.05",   0,
              "Torque per amp of current" },
            { "P",     "Pole pairs",         "",           PT_SCALAR, NULL, "4",      0,
              "Number of magnet poles divided by 2" },
            { "J",     "Inertia",            "kg·m²",      PT_SCALAR, NULL, "5e-5",   0,
              "Rotor inertia plus whatever is bolted to the shaft" },
            { "B",     "Friction",           "N·m·s/rad",  PT_SCALAR, NULL, "1e-5",   0,
              "Drag that grows with speed (bearings, air)" },
            { "Vdc",   "Supply voltage",     "V",          PT_SCALAR, NULL, "24",     0,
              "DC supply to the drive; it sets the top speed" },
            { "Imax",  "Current limit",      "A",          PT_SCALAR, NULL, "10",     0,
              "Most current the drive will give; it sets the peak torque" },
            { "rpm",   "Speed command",      "rpm",        PT_SCALAR, NULL, "2000",   0,
              "Speed to run at; negative runs it backwards" },
            { "load",  "Load torque",        "N·m",        PT_SCALAR, NULL, "0.1",    0,
              "Torque that suddenly lands on the shaft part way through" },
            { "tload", "Load time",          "s",          PT_SCALAR, NULL, NULL,     0,
              "When the load lands (blank = half way through the run)" },
            { "t",     "Run time",           "s",          PT_SCALAR, NULL, "0.5",    0,
              "How long to run the motor" },
            { "bwi",   "Current loop speed", "Hz",         PT_SCALAR, NULL, "1000",   0,
              "How fast the current loops react.  Higher is snappier and needs "
              "a faster drive" },
            { "bws",   "Speed loop speed",   "Hz",         PT_SCALAR, NULL, "50",     0,
              "How fast the speed loop reacts.  Keep it at least 5 times below "
              "the current loop" },
            { "Kps",   "Speed loop Kp",      "",           PT_SCALAR, NULL, NULL,     0,
              "Leave blank to work it out from the speed loop speed" },
            { "Kis",   "Speed loop Ki",      "",           PT_SCALAR, NULL, NULL,     0,
              "Leave blank to work it out from the speed loop speed" },
        },
        16,
        {
            { "bldc_rise",    "Rise time (10% to 90%)",            "s",    0, ""  },
            { "bldc_over",    "Overshoot",                         "%",    0, ""  },
            { "bldc_settle",  "Settled within 2% by (-1 = never)", "s",    0, ""  },
            { "bldc_dip",     "Speed dip when the load lands",     "rpm",  0, ""  },
            { "bldc_recover", "Back within 2% after (-1 = never)", "s",    0, ""  },
            { "bldc_sserr",   "Final speed error",                 "rpm",  0, ""  },
            { "bldc_ipeak",   "Peak current",                      "A",    0, ""  },
            { "bldc_power",   "Shaft power at the end",            "W",    0, ""  },
            { "bldc_eff",     "Efficiency at the end",             "%",    0, ""  },
            { "bldc_vsat",    "Ran out of voltage (1 = yes)",      "",     0, ""  },
            { "bldc_rpm_max", "Top speed on this supply",          "rpm",  0, ""  },
            { "bldc_Tpeak",   "Peak torque at the current limit",  "N·m",  0, ""  },
            { "bldc_Kps",     "Speed loop Kp used",                "",     0, ""  },
            { "bldc_Kis",     "Speed loop Ki used",                "",     0, ""  },
            { "bldc_t",       "Time",                              "s",    1, "x" },
            { "bldc_speed",   "Speed",                             "rpm",  1, "y" },
        },
        16,
        1, PLOT_BLDC, "Brushless DC Motor"
    },

    /* ── Stepping Motor ────────────────────────────────────── */
    {
        "stepper",
        "Stepping Motor",
        "Control Systems",
        "A hybrid stepper moved open loop by a speed profile, in full, half or "
        "micro steps.  Will it keep up, or lose steps?  Defaults are a common "
        "NEMA 17 on a 24 V driver",
        {
            { "R",       "Phase resistance",  "Ω",          PT_SCALAR, NULL, "1.65",   0,
              "Resistance of one coil (datasheet: resistance per phase)" },
            { "L",       "Phase inductance",  "H",          PT_SCALAR, NULL, "0.0028", 0,
              "Inductance of one coil (datasheet: inductance per phase)" },
            { "hold",    "Holding torque",    "N·m",        PT_SCALAR, NULL, "0.45",   0,
              "Datasheet holding torque, both coils on at rated current" },
            { "Irated",  "Rated current",     "A",          PT_SCALAR, NULL, "1.7",    0,
              "Datasheet rated current per phase" },
            { "I",       "Drive current",     "A",          PT_SCALAR, NULL, "1.7",    0,
              "Current the driver is set to.  More current, more torque, more heat" },
            { "steps",   "Steps per rev",     "",           PT_SCALAR, NULL, "200",    0,
              "Full steps per turn: 200 for a 1.8° motor, 400 for 0.9°" },
            { "J",       "Inertia",           "kg·m²",      PT_SCALAR, NULL, "1e-5",   0,
              "Rotor inertia plus whatever is bolted to the shaft" },
            { "B",       "Friction",          "N·m·s/rad",  PT_SCALAR, NULL, "1e-4",   0,
              "Drag that grows with speed" },
            { "Vs",      "Supply voltage",    "V",          PT_SCALAR, NULL, "24",     0,
              "Driver supply.  More voltage keeps the torque up at speed" },
            { "ms",      "Microsteps",        "",           PT_CHOICE, step_ms_choices, "16", 0,
              "Steps the driver cuts each full step into.  1 = full step, 2 = half step" },
            { "move",    "Move",              "rev",        PT_SCALAR, NULL, "1",      0,
              "How far to turn; negative turns the other way" },
            { "rpm",     "Top speed",         "rpm",        PT_SCALAR, NULL, "300",    0,
              "Fastest the profile goes (a short move may not get there)" },
            { "accel",   "Acceleration",      "rpm/s",      PT_SCALAR, NULL, "3000",   0,
              "How hard the profile speeds up and slows down" },
            { "profile", "Profile",           "",           PT_CHOICE, step_prof_choices, "trap", 0,
              "trap: straight ramps.  scurve: smooth ramps, gentler on the motor" },
            { "load",    "Load torque",       "N·m",        PT_SCALAR, NULL, "0.05",   0,
              "Friction the motor has to push against the whole move" },
            { "bwi",     "Current loop speed","Hz",         PT_SCALAR, NULL, "2000",   0,
              "How fast the driver's current control reacts" },
        },
        16,
        {
            { "step_ok",     "Kept up (1 = yes)",                   "",     0, ""  },
            { "step_missed", "Full steps missed",                   "",     0, ""  },
            { "step_err",    "Final position error",                "°",    0, ""  },
            { "step_tsync",  "Lost step at (-1 = never)",           "s",    0, ""  },
            { "step_angle",  "Worst lag (slips past 180)",          "° el", 0, ""  },
            { "step_time",   "Move time",                           "s",    0, ""  },
            { "step_rpm_pk", "Peak speed",                          "rpm",  0, ""  },
            { "step_ipeak",  "Peak current",                        "A",    0, ""  },
            { "step_tneed",  "Torque needed at peak",               "N·m",  0, ""  },
            { "step_tavail", "Torque left at top speed (estimate)", "N·m",  0, ""  },
            { "step_res",    "Step size",                           "°",    0, ""  },
            { "step_Km",     "Torque constant",                     "N·m/A",0, ""  },
            { "step_t",      "Time",                                "s",    1, "x" },
            { "step_pos",    "Position",                            "°",    1, "y" },
        },
        14,
        1, PLOT_STEPPER, "Stepping Motor"
    },

    /* ── Frequency Response (Bode plot) ────────────────────── */
    {
        "bode",
        "Frequency Response",
        "Control Systems",
        "Is this control loop stable, and how close is it to the edge?  Pick a "
        "system: only its own settings are used.  Leave Kp, Ki and Kd blank "
        "for sensible starting gains",
        {
            { "system", "System",             "",          PT_CHOICE, bode_sys_choices, "pid", 0,
              "pid: a PID on the PID Controller's plant.  motor: the Brushless DC "
              "Motor's speed loop.  custom: your own num and den" },
            { "Kp",    "Kp",                  "",          PT_SCALAR, NULL, NULL,     0,
              "Proportional gain (blank: pid 3, motor worked out, custom 1)" },
            { "Ki",    "Ki",                  "",          PT_SCALAR, NULL, NULL,     0,
              "Integral gain (blank: pid 2, motor worked out, custom 0)" },
            { "Kd",    "Kd",                  "",          PT_SCALAR, NULL, NULL,     0,
              "Derivative gain (blank: 0)" },
            { "delay", "Delay",               "s",         PT_SCALAR, NULL, NULL,     0,
              "Dead time in the loop: sensors, sampling, pipes (blank: 0.1 for pid, "
              "otherwise 0)" },
            { "gain",  "pid: plant gain",     "",          PT_SCALAR, NULL, "1",      0,
              "How far the plant moves per unit of push" },
            { "tau",   "pid: plant tau",      "s",         PT_SCALAR, NULL, "1",      0,
              "Plant time constant" },
            { "Kt",    "motor: torque const", "N·m/A",     PT_SCALAR, NULL, "0.05",   0,
              "Torque per amp of current" },
            { "J",     "motor: inertia",      "kg·m²",     PT_SCALAR, NULL, "5e-5",   0,
              "Rotor inertia plus whatever is bolted to the shaft" },
            { "B",     "motor: friction",     "N·m·s/rad", PT_SCALAR, NULL, "1e-5",   0,
              "Drag that grows with speed" },
            { "bwi",   "motor: current loop", "Hz",        PT_SCALAR, NULL, "1000",   0,
              "How fast the current loop reacts" },
            { "bws",   "motor: speed loop",   "Hz",        PT_SCALAR, NULL, "50",     0,
              "How fast the speed loop should react; sets Kp and Ki if they're blank" },
            { "num",   "custom: num",         "",          PT_STRING, NULL, "[1]",    0,
              "Top of the transfer function, highest power of s first" },
            { "den",   "custom: den",         "",          PT_STRING, NULL, "[1, 3, 3, 1]", 0,
              "Bottom of the transfer function, highest power of s first: "
              "[1, 2, 3] is s² + 2s + 3" },
        },
        14,
        {
            { "bode_stable", "Stable (1 = yes)",                      "",    0, ""  },
            { "bode_gm",     "Gain margin (999 = no limit)",          "dB",  0, ""  },
            { "bode_fpc",    "Gain margin read at (-1 = nowhere)",    "Hz",  0, ""  },
            { "bode_pm",     "Phase margin (999 = no limit)",         "°",   0, ""  },
            { "bode_fc",     "Phase margin read at (-1 = nowhere)",   "Hz",  0, ""  },
            { "bode_dm",     "Extra delay it can take (-1 = none)",   "s",   0, ""  },
            { "bode_ms",     "Peak sensitivity (under 2 is comfortable)", "", 0, "" },
            { "bode_bw",     "Closed loop bandwidth (-1 = none)",     "Hz",  0, ""  },
            { "bode_peak",   "Closed loop peak",                      "dB",  0, ""  },
            { "bode_usedKp", "Kp used",                               "",    0, ""  },
            { "bode_usedKi", "Ki used",                               "",    0, ""  },
            { "bode_usedKd", "Kd used",                               "",    0, ""  },
            { "bode_f",      "Frequency",                             "Hz",  1, "x" },
            { "bode_mag",    "Loop gain",                             "dB",  1, "y" },
        },
        14,
        1, PLOT_BODE, "Frequency Response"
    },

    /* ── Asteroid Impact Screening ─────────────────────────── */
    {
        "asteroid",
        "Asteroid Impact Screening",
        "Astro",
        "Will this asteroid hit Earth? Closest-approach search and impact "
        "probability from JPL orbital elements and their uncertainties",
        {
            { "a",     "Semi-major axis",   "AU",   PT_SCALAR, NULL, NULL,   1,
              "Size of the orbit (JPL: a)" },
            { "e",     "Eccentricity",      "",     PT_SCALAR, NULL, NULL,   1,
              "Shape of the orbit, 0 = circle, must be below 1 (JPL: e)" },
            { "i",     "Inclination",       "deg",  PT_SCALAR, NULL, NULL,   1,
              "Tilt of the orbit to the ecliptic (JPL: i)" },
            { "om",    "Ascending node",    "deg",  PT_SCALAR, NULL, NULL,   1,
              "Longitude of the ascending node (JPL: node, Omega)" },
            { "w",     "Arg. of perihelion","deg",  PT_SCALAR, NULL, NULL,   1,
              "Argument of perihelion (JPL: peri, omega)" },
            { "M",     "Mean anomaly",      "deg",  PT_SCALAR, NULL, NULL,   1,
              "Mean anomaly at the epoch (JPL: M)" },
            { "epoch", "Epoch",             "JD",   PT_SCALAR, NULL, NULL,   1,
              "Date the elements apply to, as JD or MJD (JPL: Epoch)" },
            { "start", "Search start",      "JD",   PT_SCALAR, NULL, NULL,   0,
              "First date to search, JD or MJD (blank = the epoch)" },
            { "span",  "Search length",     "days", PT_SCALAR, NULL, "365",  0,
              "How many days to search from the start" },
            { "step",  "Scan step",         "days", PT_SCALAR, NULL, "0.25", 0,
              "Sampling interval; every dip in distance is then refined" },
            { "sa",    "± Semi-major axis", "AU",   PT_SCALAR, NULL, NULL,   0,
              "1-sigma uncertainty of a (JPL lists it beside each element). "
              "Leave all ± fields blank for a plain yes/no answer" },
            { "se",    "± Eccentricity",    "",     PT_SCALAR, NULL, NULL,   0,
              "1-sigma uncertainty of e" },
            { "si",    "± Inclination",     "deg",  PT_SCALAR, NULL, NULL,   0,
              "1-sigma uncertainty of i" },
            { "som",   "± Ascending node",  "deg",  PT_SCALAR, NULL, NULL,   0,
              "1-sigma uncertainty of the ascending node" },
            { "sw",    "± Arg. of perihelion","deg",PT_SCALAR, NULL, NULL,   0,
              "1-sigma uncertainty of the argument of perihelion" },
            { "sM",    "± Mean anomaly",    "deg",  PT_SCALAR, NULL, NULL,   0,
              "1-sigma uncertainty of the mean anomaly" },
        },
        16,
        {
            { "asteroid_hit",     "Impact (1 = yes)",          "",     0, ""  },
            { "asteroid_prob",    "Impact probability",        "",     0, ""  },
            { "asteroid_dmin",    "Closest approach",          "km",   0, ""  },
            { "asteroid_dmin_er", "Closest approach",          "R⊕",   0, ""  },
            { "asteroid_dmin_ld", "Closest approach",          "LD",   0, ""  },
            { "asteroid_tca_d",   "Days to closest approach",  "days", 0, ""  },
            { "asteroid_vrel",    "Speed relative to Earth",   "km/s", 0, ""  },
            { "asteroid_bcap",    "Earth capture radius",      "km",   0, ""  },
            { "asteroid_t",       "Time from start",           "days", 1, "x" },
            { "asteroid_d",       "Earth distance",            "LD",   1, "y" },
        },
        10,
        1, PLOT_ASTEROID, "Asteroid — Distance from Earth"
    },

    /* ── N-Body Simulator ──────────────────────────────────── */
    {
        "nbody",
        "N-Body Simulator",
        "Astro",
        "The Sun, planets and Moon all pulling on each other.  Add an asteroid "
        "to see where it really goes, or change one body and see what happens "
        "to the rest",
        {
            { "start", "Start date",        "",       PT_STRING, NULL, NULL, 0,
              "Year-month-day, like 2029-04-13, or a Julian Date.  Blank = the "
              "asteroid's epoch, or 9 June 2026 without one.  1900 to 2100" },
            { "years", "Run for",           "years",  PT_SCALAR, NULL, "5",  0,
              "How long to run, up to 100 years" },
            { "body",  "What if: change",   "",       PT_CHOICE, nbody_body_choices, "none", 0,
              "Pick a body to change, then set its mass or speed below" },
            { "mass",  "Its mass",          "× real", PT_SCALAR, NULL, "1",  0,
              "2 = twice as heavy, 0 = no gravity at all.  Not for the asteroid" },
            { "speed", "Its speed",         "× real", PT_SCALAR, NULL, "1",  0,
              "1.1 = ten percent faster, 0 = stopped dead.  Not for the Sun" },
            { "a",     "Semi-major axis",   "AU",     PT_SCALAR, NULL, NULL, 0,
              "Asteroid: size of the orbit (JPL: a).  Leave all seven asteroid "
              "fields blank to run without one" },
            { "e",     "Eccentricity",      "",       PT_SCALAR, NULL, NULL, 0,
              "Asteroid: shape of the orbit, 0 = circle, must be below 1 (JPL: e)" },
            { "i",     "Inclination",       "deg",    PT_SCALAR, NULL, NULL, 0,
              "Asteroid: tilt of the orbit (JPL: i)" },
            { "om",    "Ascending node",    "deg",    PT_SCALAR, NULL, NULL, 0,
              "Asteroid: longitude of the ascending node (JPL: node, Omega)" },
            { "w",     "Arg. of perihelion","deg",    PT_SCALAR, NULL, NULL, 0,
              "Asteroid: argument of perihelion (JPL: peri, omega)" },
            { "M",     "Mean anomaly",      "deg",    PT_SCALAR, NULL, NULL, 0,
              "Asteroid: mean anomaly at the epoch (JPL: M)" },
            { "epoch", "Epoch",             "JD",     PT_SCALAR, NULL, NULL, 0,
              "Asteroid: date its numbers apply to, JD or MJD (JPL: Epoch)" },
        },
        12,
        {
            { "nbody_ran",       "Length of the run",                    "years",      0, ""  },
            { "nbody_dmin",      "Closest to Earth (-1 = no asteroid)",  "km",         0, ""  },
            { "nbody_dmin_ld",   "Closest to Earth",                     "LD",         0, ""  },
            { "nbody_tca_d",     "Days to closest approach",             "days",       0, ""  },
            { "nbody_vrel",      "Speed past Earth",                     "km/s",       0, ""  },
            { "nbody_hit",       "Asteroid hits Earth (1 = yes)",        "",           0, ""  },
            { "nbody_crash",     "Any collision (1 = yes)",              "",           0, ""  },
            { "nbody_shift_e",   "What if: Earth moved by",              "million km", 0, ""  },
            { "nbody_shift_max", "What if: furthest anyone moved",       "million km", 0, ""  },
            { "nbody_err",       "Energy error (0 = perfect)",           "",           0, ""  },
            { "nbody_t",         "Time from start",                      "days",       1, "x" },
            { "nbody_x",         "Positions, one row per body",          "AU",         1, "y" },
        },
        12,
        1, PLOT_NBODY, "N-Body Simulator"
    },

    /* ── Schrödinger Equation ──────────────────────────────── */
    {
        "schrodinger",
        "Schrödinger Equation (1D)",
        "Quantum",
        "Energy levels and wavefunctions of a particle trapped in any 1D "
        "potential.  Pick a preset, or type your own formula in $x",
        {
            { "V",     "Potential",        "",    PT_STRING, NULL, "harmonic", 1,
              "A preset — well, harmonic, finite, barrier, double — or a "
              "formula in $x, such as 0.5*$x^2 + 0.1*$x^4" },
            { "xmin",  "Box left wall",    "",    PT_SCALAR, NULL, "-5",   0,
              "Where the box starts; the particle can never go past it "
              "(nm when units = ev)" },
            { "xmax",  "Box right wall",   "",    PT_SCALAR, NULL, "5",    0,
              "Where the box ends (nm when units = ev)" },
            { "n",     "States",           "",    PT_SCALAR, NULL, "5",    0,
              "How many energy levels to find, lowest first (up to 50)" },
            { "N",     "Grid points",      "",    PT_SCALAR, NULL, "1000", 0,
              "More is more accurate and a little slower (up to 5000)" },
            { "m",     "Mass",             "",    PT_SCALAR, NULL, "1",    0,
              "Particle mass; in electron masses when units = ev" },
            { "units", "Units",            "",    PT_CHOICE, sch_units_choices, "au", 0,
              "au: hbar = 1 and mass 1.  ev: positions in nanometres, "
              "energies in electron-volts, mass in electron masses" },
            { "V0",    "Depth / height",   "",    PT_SCALAR, NULL, NULL,   0,
              "For the finite, barrier and double presets (default 10)" },
            { "a",     "Width",            "",    PT_SCALAR, NULL, NULL,   0,
              "Well or barrier width; for double, where the two dips sit" },
            { "k",     "Spring constant",  "",    PT_SCALAR, NULL, NULL,   0,
              "Stiffness of the harmonic preset (default 1)" },
        },
        10,
        {
            { "schrod_E0",     "Ground-state energy",         "", 0, ""  },
            { "schrod_n",      "States found",                "", 0, ""  },
            { "schrod_nbound", "States the potential holds (-1 = box only)", "", 0, "" },
            { "schrod_err",    "Worst difference from exact (-1 = none)",    "", 0, "" },
            { "schrod_x",      "Position",                    "", 1, "x" },
            { "schrod_V",      "Potential",                   "", 1, ""  },
            { "schrod_E",      "Energy levels",               "", 1, ""  },
            { "schrod_psi",    "Wavefunctions",               "", 1, "y" },
        },
        8,
        1, PLOT_SCHRODINGER, "Schrödinger Equation — Energy Levels"
    },

    /* ── Load CSV ──────────────────────────────────────────── */
    {
        "load",
        "Load CSV",
        "Signaling",
        "Load a column from a CSV file into a matrix variable",
        {
            { "file", "CSV filename",  "",  PT_STRING, NULL, NULL,     1,
              "Path to the CSV file" },
            { "col",  "Column number", "",  PT_SCALAR, NULL, "1",      0,
              "1-based column index to load" },
            { "var",  "Variable name", "",  PT_STRING, NULL, "signal", 0,
              "Name of the matrix variable to store the data in" },
        },
        3,
        {
            { "signal", "Loaded data", "", 1, "y" },
        },
        1,
        1, PLOT_LINE, "CSV Data"
    },

    /* ── FFT ───────────────────────────────────────────────── */
    {
        "fft",
        "FFT",
        "Signaling",
        "Cooley-Tukey radix-2 FFT of a column-vector variable",
        {
            { "var",    "Source variable", "", PT_STRING, NULL, "signal", 1,
              "Matrix variable holding the input signal (without $)" },
            { "prefix", "Output prefix",   "", PT_STRING, NULL, "fft",   0,
              "Prefix for output variables (_re, _im, _mag, _phase)" },
        },
        2,
        {
            { "fft_re",    "Real part",  "", 1, ""  },
            { "fft_im",    "Imaginary",  "", 1, ""  },
            { "fft_mag",   "Magnitude",  "", 1, "y" },
            { "fft_phase", "Phase",      "", 1, ""  },
        },
        4,
        1, PLOT_STEM, "FFT Magnitude Spectrum"
    },

    /* ── IFFT ──────────────────────────────────────────────── */
    {
        "ifft",
        "Inverse FFT",
        "Signaling",
        "Inverse FFT from real and imaginary column-vector variables",
        {
            { "re_var", "Real variable", "", PT_STRING, NULL, "fft_re", 1,
              "Matrix variable holding the real part (without $)" },
            { "im_var", "Imag variable", "", PT_STRING, NULL, "fft_im", 1,
              "Matrix variable holding the imaginary part (without $)" },
            { "prefix", "Output prefix", "", PT_STRING, NULL, "ifft",   0,
              "Prefix for the output variable (_out)" },
        },
        3,
        {
            { "ifft_out", "Recovered signal", "", 1, "y" },
        },
        1,
        1, PLOT_LINE, "IFFT — Recovered Signal"
    },

    /* ── Chemistry graph tools ─────────────────────────────── */
    {
        "chem",
        "Chemistry Graph",
        "Chemistry",
        "Molecule graph tools: draw, SSSR rings, shortest path, substructure "
        "search, canonical labels and atom mapping",
        {
            { "smiles", "Molecule (SMILES)", "", PT_STRING, NULL, "c1ccccc1", 1,
              "Molecule to draw, for example c1ccccc1 or CC(=O)O" },
            { "action", "Action", "", PT_CHOICE, chem_action_choices, "draw", 0,
              "draw, rings, path, substructure, canonical or map" },
            { "query",  "Query (SMILES)", "", PT_STRING, NULL, NULL, 0,
              "Second molecule for substructure or map" },
            { "from",   "From atom", "", PT_SCALAR, NULL, "0", 0,
              "Path start atom, counted from 0" },
            { "to",     "To atom", "", PT_SCALAR, NULL, NULL, 0,
              "Path end atom, counted from 0 (blank = last atom)" },
        },
        5,
        {
            { "chem_natoms",      "Atoms", "", 0, "" },
            { "chem_nbonds",      "Bonds", "", 0, "" },
            { "chem_nrings",      "Rings (SSSR)", "", 0, "" },
            { "chem_path_len",    "Path atoms", "", 0, "" },
            { "chem_match_count", "Substructure matches", "", 0, "" },
            { "chem_map_size",    "Mapped atoms", "", 0, "" },
        },
        6,
        1, PLOT_CHEM, "Chemistry Graph"
    },

    /* ── Titration curve ───────────────────────────────────── */
    {
        "titration",
        "Titration Curve",
        "Chemistry",
        "pH against added base volume for a monoprotic strong or weak acid and base",
        {
            { "acid", "Acid", "", PT_CHOICE, chem_acid_choices, "weak", 0,
              "strong or weak monoprotic acid" },
            { "base", "Base", "", PT_CHOICE, chem_base_choices, "strong", 0,
              "strong or weak monoprotic base" },
            { "Ca", "Acid concentration", "mol/L", PT_SCALAR, NULL, "0.1", 0,
              "Starting concentration of the acid" },
            { "Cb", "Base concentration", "mol/L", PT_SCALAR, NULL, "0.1", 0,
              "Concentration of the titrant base" },
            { "Va", "Acid volume", "mL", PT_SCALAR, NULL, "25", 0,
              "Volume of acid in the flask" },
            { "Ka", "Acid Ka", "", PT_SCALAR, NULL, "1.8e-5", 0,
              "Acid dissociation constant, used for a weak acid" },
            { "Kb", "Base Kb", "", PT_SCALAR, NULL, "1.8e-5", 0,
              "Base dissociation constant, used for a weak base" },
            { "Vmax", "Maximum base volume", "mL", PT_SCALAR, NULL, "50", 0,
              "Curve runs from 0 to this added volume" },
        },
        8,
        {
            { "tit_V", "Base volume", "mL", 1, "x" },
            { "tit_pH", "pH", "", 1, "y" },
            { "tit_equiv", "Equivalence volume", "mL", 0, "" },
        },
        3,
        1, PLOT_LINE, "Titration Curve"
    },

    /* ── Kinetics ──────────────────────────────────────────── */
    {
        "kinetics",
        "Kinetics",
        "Chemistry",
        "Concentration against time for zero, first or second order reaction",
        {
            { "order", "Reaction order", "", PT_CHOICE, chem_kin_choices, "1", 0,
              "0, 1 or 2" },
            { "k", "Rate constant", "", PT_SCALAR, NULL, "0.1", 0,
              "Units depend on order; keep consistent with concentration" },
            { "C0", "Starting concentration", "mol/L", PT_SCALAR, NULL, "1", 0,
              "Concentration at time zero" },
            { "tmax", "End time", "s", PT_SCALAR, NULL, "10", 0,
              "How long the curve runs" },
        },
        4,
        {
            { "kin_t", "Time", "s", 1, "x" },
            { "kin_C", "Concentration", "mol/L", 1, "y" },
            { "kin_half", "Half-life", "s", 0, "" },
        },
        3,
        1, PLOT_LINE, "Kinetics — Concentration vs Time"
    },

    /* ── Reaction energy profile ───────────────────────────── */
    {
        "reaction",
        "Reaction Energy Diagram",
        "Chemistry",
        "Energy against reaction progress with an activation barrier",
        {
            { "Ea", "Activation energy", "kJ/mol", PT_SCALAR, NULL, "50", 0,
              "Forward barrier from reactants to transition state" },
            { "dH", "Reaction enthalpy", "kJ/mol", PT_SCALAR, NULL, "-20", 0,
              "Negative for exothermic, positive for endothermic" },
            { "catalyst", "Catalyst", "", PT_CHOICE, chem_yesno_choices, "no", 0,
              "yes lowers the barrier to 60 percent" },
        },
        3,
        {
            { "rxn_s", "Reaction progress", "", 1, "x" },
            { "rxn_E", "Energy", "kJ/mol", 1, "y" },
            { "rxn_Ea", "Activation energy used", "kJ/mol", 0, "" },
        },
        3,
        1, PLOT_LINE, "Reaction Energy Diagram"
    },

    /* ── Maxwell-Boltzmann ─────────────────────────────────── */
    {
        "maxwell",
        "Maxwell-Boltzmann Speed",
        "Chemistry",
        "Molecular speed distribution at a chosen temperature and molar mass",
        {
            { "T", "Temperature", "K", PT_SCALAR, NULL, "298.15", 0,
              "Absolute temperature" },
            { "M", "Molar mass", "g/mol", PT_SCALAR, NULL, "28.97", 0,
              "Molar mass of the gas" },
        },
        2,
        {
            { "max_v", "Speed", "m/s", 1, "x" },
            { "max_f", "Probability density", "s/m", 1, "y" },
            { "max_vp", "Most probable speed", "m/s", 0, "" },
            { "max_vrms", "RMS speed", "m/s", 0, "" },
        },
        4,
        1, PLOT_LINE, "Maxwell-Boltzmann Speed Distribution"
    },

    /* ── Phase diagram ─────────────────────────────────────── */
    {
        "phase",
        "Phase Diagram",
        "Chemistry",
        "Pressure against temperature with solid, liquid and gas regions",
        {
            { "substance", "Substance", "", PT_CHOICE, chem_phase_choices, "water", 0,
              "water or carbon dioxide" },
        },
        1,
        {
            { "phase_Tt", "Triple point T", "K", 0, "" },
            { "phase_Pt", "Triple point P", "Pa", 0, "" },
            { "phase_Tc", "Critical T", "K", 0, "" },
            { "phase_Pc", "Critical P", "Pa", 0, "" },
        },
        4,
        1, PLOT_PHASE, "Phase Diagram"
    },

    /* ── Electrochemistry ──────────────────────────────────── */
    {
        "electrochem",
        "Electrochemistry (Nernst)",
        "Chemistry",
        "Cell potential from the Nernst equation as reaction quotient changes",
        {
            { "E0", "Standard potential", "V", PT_SCALAR, NULL, "1.10", 0,
              "Standard cell potential" },
            { "n", "Electrons", "", PT_SCALAR, NULL, "2", 0,
              "Number of electrons transferred" },
            { "T", "Temperature", "K", PT_SCALAR, NULL, "298.15", 0,
              "Absolute temperature" },
            { "logQmin", "log10 Q start", "", PT_SCALAR, NULL, "-6", 0,
              "Lowest reaction quotient on the curve" },
            { "logQmax", "log10 Q end", "", PT_SCALAR, NULL, "6", 0,
              "Highest reaction quotient on the curve" },
        },
        5,
        {
            { "ec_logQ", "log10(Q)", "", 1, "x" },
            { "ec_E", "Cell potential", "V", 1, "y" },
            { "ec_slope", "RT/nF", "V", 0, "" },
        },
        3,
        1, PLOT_LINE, "Electrochemical Cell — Nernst Equation"
    },

    /* ── Spectrum ──────────────────────────────────────────── */
    {
        "spectrum",
        "Spectrum",
        "Chemistry",
        "Stick spectrum from comma-separated peak positions and heights",
        {
            { "kind", "Spectrum kind", "", PT_CHOICE, chem_spec_choices, "mass", 0,
              "mass, ir or nmr; sets the axis label" },
            { "peaks", "Peak positions", "", PT_STRING, NULL, "15,29,45,77,105", 1,
              "Comma-separated positions, for example 15,29,45" },
            { "heights", "Peak heights", "", PT_STRING, NULL, "10,25,15,100,60", 0,
              "Comma-separated heights, same order as peaks" },
        },
        3,
        {
            { "spec_x", "Peak position", "", 1, "x" },
            { "spec_y", "Intensity", "", 1, "y" },
            { "spec_n", "Peaks", "", 0, "" },
        },
        3,
        1, PLOT_SPECTRUM, "Spectrum"
    },

    /* ── Atomic electron shells ────────────────────────────── */
    {
        "atomic",
        "Atomic Electron Shells",
        "Chemistry",
        "Nucleus and electron shell diagram for atomic number Z",
        {
            { "Z", "Atomic number", "", PT_SCALAR, NULL, "6", 1,
              "Element atomic number from 1 to 54" },
        },
        1,
        {
            { "atom_Z", "Atomic number", "", 0, "" },
            { "atom_nshells", "Shells", "", 0, "" },
            { "atom_shells", "Electrons per shell", "", 1, "" },
        },
        3,
        1, PLOT_ATOM, "Atomic Electron Shells"
    },

    /* ── Periodic table heatmap ────────────────────────────── */
    {
        "periodic",
        "Periodic Table Heatmap",
        "Chemistry",
        "Periodic table colored by electronegativity or atomic number",
        {
            { "property", "Property", "", PT_CHOICE, chem_prop_choices, "electronegativity", 0,
              "electronegativity or atomic_number" },
        },
        1,
        {
            { "periodic_prop", "Property code", "", 0, "" },
            { "periodic_max", "Largest value", "", 0, "" },
            { "periodic_val", "Heatmap grid", "", 1, "" },
        },
        3,
        1, PLOT_PERIODIC, "Periodic Table Heatmap"
    },

    /* ── terminator ─────────────────────────────────────────── */
    { NULL }
};

/* ═══════════════════════════════════════════════════════════
   HELPER IMPLEMENTATIONS
   ═══════════════════════════════════════════════════════════ */

/*************************************************************
 * Function:    md_find
 * Input:       command (const char*) — parse command keyword
 * Output:      const ModuleDesc* — matching descriptor or NULL
 * Description: Linear search through modules[].
 *************************************************************/
const ModuleDesc *md_find(const char *command)
{
    const ModuleDesc *m;
    for (m = modules; m->command; m++)
        if (strcmp(m->command, command) == 0) return m;
    return NULL;
}

/*************************************************************
 * Function:    md_categories
 * Input:       cats     (const char**) — array to fill
 *              max_cats (int)          — capacity of cats[]
 * Output:      int — number of unique categories found
 * Description: Walks modules[] collecting unique category
 *              strings in first-seen order.
 *************************************************************/
int md_categories(const char **cats, int max_cats)
{
    const ModuleDesc *m;
    int               count = 0;
    int               i;
    int               found;

    for (m = modules; m->command && count < max_cats; m++)
    {
        found = 0;
        for (i = 0; i < count; i++)
            if (strcmp(cats[i], m->category) == 0) { found = 1; break; }
        if (!found) cats[count++] = m->category;
    }
    return count;
}

/*************************************************************
 * Function:    md_in_category
 * Input:       category (const char*)        — category to match
 *              results  (const ModuleDesc**) — array to fill
 *              max      (int)                — capacity of results[]
 * Output:      int — number of modules found
 * Description: Fills results[] with modules matching category.
 *************************************************************/
int md_in_category(const char *category,
                   const ModuleDesc **results, int max)
{
    const ModuleDesc *m;
    int               count = 0;

    for (m = modules; m->command && count < max; m++)
        if (strcmp(m->category, category) == 0)
            results[count++] = m;
    return count;
}

/*************************************************************
 * Function:    md_build_command
 * Input:       desc   (const ModuleDesc*) — module descriptor
 *              values (const char**)      — value per param
 *              buf    (char*)             — output buffer
 *              buflen (size_t)            — buffer capacity
 * Output:      int — 1 on success, 0 if buf too small
 * Description: Builds a complete parse command string.
 *              Special handling:
 *                - "load" uses positional filename before key=val
 *                - "fft"/"ifft" use bare variable name
 *                - "pid" prepends the mode choice and filters
 *                  mode-specific parameters so that sim-only
 *                  params are omitted in step mode, and
 *                  tune-only params are omitted in sim/step mode.
 *                - "schrodinger" and "slittest" separate key=val
 *                  pairs with commas: schrodinger because its V
 *                  formula may hold spaces, slittest to match it.
 *              All other commands use standard key=value pairs.
 *************************************************************/
int md_build_command(const ModuleDesc  *desc,
                     const char       **values,
                     char              *buf,
                     size_t             buflen)
{
    int         i;
    size_t      pos = 0;
    int         n;
    const char *mode;

    /* command name */
    n = snprintf(buf + pos, buflen - pos, "%s", desc->command);
    if (n < 0 || (size_t)n >= buflen - pos) return 0;
    pos += n;

    /* ── special: load <filename> [col=N] [var=name] ── */
    if (strcmp(desc->command, "load") == 0)
    {
        for (i = 0; i < desc->n_params; i++)
        {
            if (!values[i] || values[i][0] == '\0') continue;
            if (strcmp(desc->params[i].key, "file") == 0)
                n = snprintf(buf + pos, buflen - pos, " %s", values[i]);
            else
                n = snprintf(buf + pos, buflen - pos, " %s=%s",
                             desc->params[i].key, values[i]);
            if (n < 0 || (size_t)n >= buflen - pos) return 0;
            pos += n;
        }
    }
    /* ── special: fft $var [var=prefix] ── */
    else if (strcmp(desc->command, "fft") == 0)
    {
        for (i = 0; i < desc->n_params; i++)
        {
            if (!values[i] || values[i][0] == '\0') continue;
            if (strcmp(desc->params[i].key, "var") == 0 && i == 0)
                n = snprintf(buf + pos, buflen - pos, " $%s", values[i]);
            else
                n = snprintf(buf + pos, buflen - pos, " var=%s", values[i]);
            if (n < 0 || (size_t)n >= buflen - pos) return 0;
            pos += n;
        }
    }
    /* ── special: ifft $re $im [var=prefix] ── */
    else if (strcmp(desc->command, "ifft") == 0)
    {
        for (i = 0; i < desc->n_params; i++)
        {
            if (!values[i] || values[i][0] == '\0') continue;
            if (strcmp(desc->params[i].key, "re_var") == 0)
                n = snprintf(buf + pos, buflen - pos, " $%s", values[i]);
            else if (strcmp(desc->params[i].key, "im_var") == 0)
                n = snprintf(buf + pos, buflen - pos, " $%s", values[i]);
            else
                n = snprintf(buf + pos, buflen - pos, " var=%s", values[i]);
            if (n < 0 || (size_t)n >= buflen - pos) return 0;
            pos += n;
        }
    }
    /* ── special: pid <mode> key=val ... ── */
    else if (strcmp(desc->command, "pid") == 0)
    {
        /* index 0 is mode — emit as positional word */
        mode = (values[0] && values[0][0]) ? values[0] : "sim";
        n = snprintf(buf + pos, buflen - pos, " %s", mode);
        if (n < 0 || (size_t)n >= buflen - pos) return 0;
        pos += n;

        for (i = 1; i < desc->n_params; i++)
        {
            if (!values[i] || values[i][0] == '\0') continue;

            /* skip tune-only params unless mode is tune */
            if (strcmp(mode, "tune") != 0 &&
                (strcmp(desc->params[i].key, "method") == 0 ||
                 strcmp(desc->params[i].key, "type")   == 0))
                continue;

            /* skip sim-only params when in step mode */
            if (strcmp(mode, "step") == 0 &&
                (strcmp(desc->params[i].key, "pv0")  == 0 ||
                 strcmp(desc->params[i].key, "n")    == 0 ||
                 strcmp(desc->params[i].key, "gain") == 0 ||
                 strcmp(desc->params[i].key, "tau")  == 0))
                continue;

            /* skip step-only params when in sim mode */
            if (strcmp(mode, "sim") == 0 &&
                strcmp(desc->params[i].key, "pv") == 0)
                continue;

            n = snprintf(buf + pos, buflen - pos, " %s=%s",
                         desc->params[i].key, values[i]);
            if (n < 0 || (size_t)n >= buflen - pos) return 0;
            pos += n;
        }
    }
    /* ── special: schrodinger / slittest key=val, key=val, ... ──
          Commas, not spaces: parse reads the potential formula up to
          the next top-level comma, so "0.5*$x^2 + 1" arrives whole.
          slittest takes the same punctuation, for consistency. ── */
    else if (strcmp(desc->command, "schrodinger") == 0 ||
             strcmp(desc->command, "slittest")    == 0)
    {
        const char *sep = " ";   /* first pair follows the command name */
        for (i = 0; i < desc->n_params; i++)
        {
            if (!values[i] || values[i][0] == '\0') continue;
            n = snprintf(buf + pos, buflen - pos, "%s%s=%s",
                         sep, desc->params[i].key, values[i]);
            if (n < 0 || (size_t)n >= buflen - pos) return 0;
            pos += n;
            sep = ", ";
        }
    }
    /* ── standard: command key=val key=val ... ── */
    else
    {
        for (i = 0; i < desc->n_params; i++)
        {
            if (!values[i] || values[i][0] == '\0') continue;
            n = snprintf(buf + pos, buflen - pos, " %s=%s",
                         desc->params[i].key, values[i]);
            if (n < 0 || (size_t)n >= buflen - pos) return 0;
            pos += n;
        }
    }

    /* trailing newline for parse */
    n = snprintf(buf + pos, buflen - pos, "\n");
    if (n < 0 || (size_t)n >= buflen - pos) return 0;
    return 1;
}
