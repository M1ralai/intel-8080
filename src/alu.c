#include "alu.h"

static value flag(value flags, unsigned bit)
{
    value r = { !!(flags.bits & bit), (flags.known & bit) ? 1 : 0 };
    return r;
}
static void set_flag(value *flags, unsigned bit, value val)
{
    flags->bits &= ~bit; flags->known &= ~bit;
    if (val.known & 1) { flags->known |= bit; if (val.bits & 1) flags->bits |= bit; }
}
static value szp(value a)
{
    value f = { 2, 0x2a };
    unsigned p = a.bits, i;
    set_flag(&f, FLAG_S, (value){ (a.bits >> 7) & 1, (a.known >> 7) & 1 });
    if (a.bits & a.known) set_flag(&f, FLAG_Z, known_value(0));
    else if (value_known(a, 8)) set_flag(&f, FLAG_Z, known_value(1));
    if (value_known(a, 8)) {
        unsigned parity = 0;
        for (i = 0; i < 8; ++i) parity ^= (p >> i) & 1;
        set_flag(&f, FLAG_P, known_value(!parity));
    }
    return f;
}
static struct alu_result decimal_adjust(value a, value flags)
{
    struct alu_result r = { {0,0}, {0,0} };
    unsigned av, ac, cy, first = 1;
    for (av = 0; av < 256; ++av) {
        if (((av ^ a.bits) & a.known & 255) != 0) continue;
        for (ac = 0; ac < 2; ++ac) for (cy = 0; cy < 2; ++cy) {
            unsigned correction, sum;
            struct alu_result candidate;
            if ((flags.known & FLAG_AC) && ac != !!(flags.bits & FLAG_AC)) continue;
            if ((flags.known & FLAG_C) && cy != !!(flags.bits & FLAG_C)) continue;
            correction = ((av & 15) > 9 || ac) ? 6 : 0;
            if (av > 0x99 || cy) correction |= 0x60;
            sum = av + correction;
            candidate.result = value_low(known_value(sum));
            candidate.flags = szp(candidate.result);
            set_flag(&candidate.flags, FLAG_C, known_value(cy || av > 0x99));
            set_flag(&candidate.flags, FLAG_AC, known_value(((av ^ sum ^ correction) & 16) != 0));
            if (first) { r = candidate; first = 0; }
            else { r.result = value_merge(r.result, candidate.result, 8); r.flags = value_merge(r.flags, candidate.flags, 8); }
        }
    }
    return r;
}
struct alu_result alu_run(enum alu_operation op, value a, value b, value flags)
{
    struct alu_result r;
    value carry = known_value(0), half = known_value(0), cin = known_value(0);
    a = value_low(a); b = value_low(b);
    if (op == ALU_DAA) return decimal_adjust(a, flags);
    if (op >= ALU_RLC) {
        value incoming, outgoing;
        r.flags = flags;
        if (op == ALU_RLC || op == ALU_RAL) {
            outgoing = (value){ (a.bits >> 7) & 1, (a.known >> 7) & 1 };
            incoming = op == ALU_RLC ? outgoing : flag(flags, FLAG_C);
            r.result = (value){ (uint16_t)((a.bits << 1) | incoming.bits), (uint16_t)((a.known << 1) | incoming.known) };
        } else {
            outgoing = (value){ a.bits & 1, a.known & 1 };
            incoming = op == ALU_RRC ? outgoing : flag(flags, FLAG_C);
            r.result = (value){ (uint16_t)((a.bits >> 1) | (incoming.bits << 7)), (uint16_t)((a.known >> 1) | (incoming.known << 7)) };
        }
        r.result = value_low(r.result); set_flag(&r.flags, FLAG_C, outgoing); return r;
    }
    if (op == ALU_ADC || op == ALU_SBB) cin = flag(flags, FLAG_C);
    if (op == ALU_INR || op == ALU_DCR) b = known_value(1);
    if (op == ALU_SUB || op == ALU_SBB || op == ALU_CMP || op == ALU_DCR) {
        r.result = value_add(a, value_not(b, 8), value_not(cin, 1), 8, &carry, &half);
        carry = value_not(carry, 1);
    } else if (op == ALU_AND) {
        r.result = value_and(a, b, 8);
        half = value_or((value){(a.bits >> 3) & 1, (a.known >> 3) & 1},
                        (value){(b.bits >> 3) & 1, (b.known >> 3) & 1}, 1);
    } else if (op == ALU_XOR) r.result = value_xor(a, b, 8);
    else if (op == ALU_OR) r.result = value_or(a, b, 8);
    else r.result = value_add(a, b, cin, 8, &carry, &half);
    r.flags = szp(r.result);
    set_flag(&r.flags, FLAG_C, (op == ALU_INR || op == ALU_DCR) ? flag(flags, FLAG_C) : carry);
    set_flag(&r.flags, FLAG_AC, half);
    return r;
}
