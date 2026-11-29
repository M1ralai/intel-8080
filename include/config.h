#ifndef INTEL8080_CONFIG_H
#define INTEL8080_CONFIG_H

/* A 2 MHz clock: phi1=100 ns, gap=50 ns, phi2=250 ns, gap=100 ns.
 * Durations describe simulated time, never host sleep intervals. */
#ifndef MACHINE_PHI1_NS
#define MACHINE_PHI1_NS 100u
#endif
#ifndef MACHINE_GAP12_NS
#define MACHINE_GAP12_NS 50u
#endif
#ifndef MACHINE_PHI2_NS
#define MACHINE_PHI2_NS 250u
#endif
#ifndef MACHINE_GAP21_NS
#define MACHINE_GAP21_NS 100u
#endif
#define MACHINE_MAX_DRIVERS 16u
#define MACHINE_MAX_EVENTS 8u

#endif
