#include "io.h"
enum machine_error io_map(struct io *io, const struct machine_io_region *r)
{
    unsigned i;
    if (!r || r->first > 255 || !r->count || r->count > 256 - r->first ||
        !r->device || r->device > MACHINE_MAX_DRIVERS) return MACHINE_INVALID;
    for (i = r->first; i < r->first + r->count; ++i) if (io->devices[i]) return MACHINE_OVERLAP;
    for (i = r->first; i < r->first + r->count; ++i) io->devices[i] = (uint8_t)r->device;
    return MACHINE_OK;
}
