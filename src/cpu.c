#include "cpu.h"
#include "alu.h"
#include <stdlib.h>

struct cpu {
    uint8_t a;
    uint8_t b;
    uint8_t c;
    uint8_t d;
    uint8_t e;
    uint8_t h;
    uint8_t l;

    uint8_t flags;

    uint16_t pc;
    uint16_t sp;

    uint8_t halted;
    uint8_t interrupt_enabled;

    uint64_t cycles;
    alu *alu;
};

cpu *make_cpu() {
    cpu *ret = malloc(sizeof(*ret));
    ret->alu = make_alu();
    return ret;
}
