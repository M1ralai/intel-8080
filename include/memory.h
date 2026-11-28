#ifndef __INTEL_8080_MEMORY__
#define __INTEL_8080_MEMORY__
#include <stdlib.h>

typedef struct memory memory;

memory* make_mem();
void write_mem(memory* mem, uint16_t addr, uint8_t val);
uint8_t read_mem(memory* mem, uint16_t addr);
void destroy_mem(memory *mem);

#endif
