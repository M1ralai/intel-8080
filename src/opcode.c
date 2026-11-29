#include "opcode.h"
struct opcode opcode_decode(uint8_t b)
{
    struct opcode d = { OP_NOP, (b >> 3) & 7, b & 7, (b >> 4) & 3, (b >> 3) & 7, (b >> 3) & 7, 4 };
    if (b >= 0x40 && b < 0x80) { d.operation = b == 0x76 ? OP_HALT : OP_MOV; if (d.operation == OP_MOV && d.dst != 6 && d.src != 6) d.fetch_states = 5; return d; }
    if (b >= 0x80 && b < 0xc0) { d.operation = OP_ALU; return d; }
    if (b < 0x40) {
        switch (b & 7) {
        case 0: break;
        case 1: d.operation = (b & 8) ? OP_DAD : OP_LXI; break;
        case 2:
            if (b < 0x20) d.operation = (b & 8) ? OP_LDAX : OP_STAX;
            else { static const enum operation op[] = {OP_SHLD,OP_LHLD,OP_STA,OP_LDA}; d.operation = op[(b-0x20)>>3]; }
            break;
        case 3: d.operation = (b & 8) ? OP_DCX : OP_INX; d.fetch_states = 5; break;
        case 4: d.operation = OP_INR; if (d.dst != 6) d.fetch_states = 5; break;
        case 5: d.operation = OP_DCR; if (d.dst != 6) d.fetch_states = 5; break;
        case 6: d.operation = OP_MVI; break;
        case 7:
            if (b < 0x20) { d.operation = OP_ROT; d.alu = (b >> 3) & 3; }
            else { static const enum operation op[] = { OP_DAA,OP_CMA,OP_STC,OP_CMC }; d.operation = op[(b-0x20)>>3]; }
            break;
        }
        return d;
    }
    switch (b & 7) {
    case 0: d.operation = OP_RCOND; d.fetch_states = 5; break;
    case 1:
        if (!(b & 8)) d.operation = OP_POP;
        else if (b == 0xc9 || b == 0xd9) d.operation = OP_RET;
        else { d.operation = b == 0xe9 ? OP_PCHL : OP_SPHL; d.fetch_states = 5; }
        break;
    case 2: d.operation = OP_JCOND; break;
    case 3:
        switch (b) {
        case 0xc3: case 0xcb: d.operation = OP_JMP; break;
        case 0xd3: d.operation = OP_OUT; break;
        case 0xdb: d.operation = OP_IN; break;
        case 0xe3: d.operation = OP_XTHL; break;
        case 0xeb: d.operation = OP_XCHG; break;
        case 0xf3: d.operation = OP_DI; break;
        case 0xfb: d.operation = OP_EI; break;
        }
        break;
    case 4: d.operation = OP_CCOND; d.fetch_states = 5; break;
    case 5: d.operation = (b & 8) ? OP_CALL : OP_PUSH; d.fetch_states = 5; break;
    case 6: d.operation = OP_ALUI; break;
    case 7: d.operation = OP_RST; d.fetch_states = 5; break;
    }
    return d;
}
