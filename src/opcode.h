#ifndef INTEL8080_OPCODE_H
#define INTEL8080_OPCODE_H
#include <stdint.h>
enum operation { OP_NOP, OP_LXI, OP_STAX, OP_INX, OP_INR, OP_DCR, OP_MVI,
    OP_ROT, OP_DAD, OP_LDAX, OP_DCX, OP_SHLD, OP_DAA, OP_LHLD, OP_CMA,
    OP_STA, OP_STC, OP_LDA, OP_CMC, OP_MOV, OP_HALT, OP_ALU, OP_RCOND,
    OP_POP, OP_JCOND, OP_JMP, OP_CCOND, OP_PUSH, OP_ALUI, OP_RST, OP_RET,
    OP_CALL, OP_OUT, OP_IN, OP_XTHL, OP_PCHL, OP_XCHG, OP_DI, OP_SPHL, OP_EI };
struct opcode { enum operation operation; uint8_t dst, src, pair, condition, alu, fetch_states; };
struct opcode opcode_decode(uint8_t byte);
#endif
