#include <stdint.h>
#include "clock.h"
#if MACHINE_PHI1_NS == 0 || MACHINE_PHI2_NS == 0 || MACHINE_GAP12_NS == 0 || MACHINE_GAP21_NS == 0
#error Clock durations must be positive
#endif
enum machine_error clock_step(struct clock_state *c)
{
    static const uint64_t interval[] = { MACHINE_GAP21_NS, MACHINE_PHI1_NS, MACHINE_GAP12_NS, MACHINE_PHI2_NS };
    uint64_t duration = c->edges ? interval[c->next] : 0;
    if (UINT64_MAX - c->time_ns < duration || c->edges == UINT64_MAX ||
        (c->next == MACHINE_PHI2_FALL && c->tstates == UINT64_MAX)) return MACHINE_OVERFLOW;
    c->time_ns += duration; ++c->edges;
    switch (c->next) {
    case MACHINE_PHI1_RISE: c->phi1 = 1; break;
    case MACHINE_PHI1_FALL: c->phi1 = 0; break;
    case MACHINE_PHI2_RISE: c->phi2 = 1; break;
    case MACHINE_PHI2_FALL: c->phi2 = 0; ++c->tstates; break;
    }
    c->next = (enum machine_edge)((c->next + 1) % 4);
    return MACHINE_OK;
}
