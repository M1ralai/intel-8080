#include "memory.h"

struct memory {
    uint8_t mem[65536];
};

void write_mem(memory *mem, uint16_t addr, uint8_t val) {
    mem->mem[addr] = val;
    return;
}

uint8_t read_mem(memory *mem, uint16_t addr) {
    return mem->mem[addr];
}
