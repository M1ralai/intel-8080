#include "memory.h"
enum machine_error memory_map(struct memory *m, const struct machine_memory_region *r)
{
    uint32_t end, i;
    if (!r || !r->size || r->size > 65536u - r->address ||
        r->kind < MACHINE_RAM || r->kind > MACHINE_EXTERNAL ||
        (r->kind == MACHINE_EXTERNAL ? !r->device || r->device > MACHINE_MAX_DRIVERS : r->device != 0)) return MACHINE_INVALID;
    end = r->address + r->size;
    for (i = r->address; i < end; ++i) if (m->kind[i]) return MACHINE_OVERLAP;
    for (i = r->address; i < end; ++i) { m->kind[i] = (uint8_t)(r->kind + 1); m->device[i] = (uint8_t)r->device; }
    return MACHINE_OK;
}
enum machine_error memory_load(struct memory *m, uint16_t address, const uint8_t *bytes, size_t size)
{
    size_t i;
    if (!bytes || !size || size > 65536u - address) return MACHINE_INVALID;
    for (i = 0; i < size; ++i) if (m->kind[address+i] != MACHINE_ROM + 1) return MACHINE_READ_ONLY;
    for (i = 0; i < size; ++i) m->bytes[address+i] = value_low(known_value(bytes[i]));
    return MACHINE_OK;
}
