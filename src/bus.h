#ifndef INTEL8080_BUS_H
#define INTEL8080_BUS_H
#include "logic.h"
void bus_clear(struct machine_bus *bus);
void bus_drive(struct machine_bus *bus, value data, uint16_t mask, uint32_t driver);
#endif
