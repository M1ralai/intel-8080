#ifndef INTEL8080_MEMORY_H
#define INTEL8080_MEMORY_H
#include "logic.h"
struct memory { value bytes[65536]; uint8_t kind[65536], device[65536]; };
enum machine_error memory_map(struct memory *m, const struct machine_memory_region *r);
enum machine_error memory_load(struct memory *m, uint16_t address, const uint8_t *bytes, size_t size);
#endif
