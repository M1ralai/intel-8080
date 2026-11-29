#ifndef INTEL8080_CLOCK_H
#define INTEL8080_CLOCK_H
#include "machine.h"
struct clock_state { uint64_t edges, tstates, time_ns; enum machine_edge next; uint8_t phi1, phi2; };
enum machine_error clock_step(struct clock_state *clock);
#endif
