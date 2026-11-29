#include <string.h>
#include "bus.h"
void bus_clear(struct machine_bus *bus) { memset(bus, 0, sizeof(*bus)); }
void bus_drive(struct machine_bus *bus, value data, uint16_t mask, uint32_t driver)
{
    unsigned old = bus->drive_mask;
    unsigned both = old & mask;
    unsigned conflict = both & bus->value.known & data.known & (bus->value.bits ^ data.bits);
    unsigned same = both & bus->value.known & data.known & ~(bus->value.bits ^ data.bits);
    unsigned known = (bus->value.known & ~mask) | (data.known & mask & ~old) | same;
    bus->conflict_mask |= conflict;
    bus->value.bits = (uint16_t)(((bus->value.bits & old) | (data.bits & mask & ~old)) & known);
    bus->value.known = (uint16_t)known;
    bus->drive_mask |= mask;
    if (mask) bus->drivers |= driver;
}
