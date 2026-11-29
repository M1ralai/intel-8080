#include "logic.h"

static unsigned mask(unsigned width) { return width == 16 ? 65535u : (1u << width) - 1u; }
value known_value(unsigned bits) { value r = { (uint16_t)bits, 65535 }; return r; }
value unknown_value(void) { value r = { 0, 0 }; return r; }
value value_mask(value a, unsigned width)
{
    a.known &= mask(width);
    a.bits &= a.known;
    return a;
}
int value_known(value a, unsigned width) { return (a.known & mask(width)) == mask(width); }
value value_and(value a, value b, unsigned width)
{
    value r = { (uint16_t)(a.bits & b.bits),
        (uint16_t)((a.known & b.known) | (a.known & ~a.bits) | (b.known & ~b.bits)) };
    return value_mask(r, width);
}
value value_or(value a, value b, unsigned width)
{
    value r = { (uint16_t)(a.bits | b.bits),
        (uint16_t)((a.known & b.known) | (a.known & a.bits) | (b.known & b.bits)) };
    return value_mask(r, width);
}
value value_xor(value a, value b, unsigned width)
{
    value r = { (uint16_t)(a.bits ^ b.bits), (uint16_t)(a.known & b.known) };
    return value_mask(r, width);
}
value value_not(value a, unsigned width) { a.bits = (uint16_t)~a.bits; return value_mask(a, width); }
value value_merge(value a, value b, unsigned width)
{
    value r = { a.bits, (uint16_t)(a.known & b.known & ~(a.bits ^ b.bits)) };
    return value_mask(r, width);
}
value value_add(value a, value b, value carry, unsigned width, value *out_carry, value *half)
{
    value r = unknown_value();
    unsigned bit, carries = (carry.known & 1) ? 1u << (carry.bits & 1) : 3u;
    for (bit = 0; bit < width; ++bit) {
        unsigned av, bv, cv, sums = 0, next = 0;
        for (av = 0; av < 2; ++av) {
            if ((a.known & (1u << bit)) && av != ((a.bits >> bit) & 1)) continue;
            for (bv = 0; bv < 2; ++bv) {
                if ((b.known & (1u << bit)) && bv != ((b.bits >> bit) & 1)) continue;
                for (cv = 0; cv < 2; ++cv) if (carries & (1u << cv)) {
                    unsigned sum = av + bv + cv;
                    sums |= 1u << (sum & 1);
                    next |= 1u << (sum >> 1);
                }
            }
        }
        if (sums != 3) { r.known |= 1u << bit; if (sums == 2) r.bits |= 1u << bit; }
        carries = next;
        if (bit == 3 && half) *half = carries == 3 ? unknown_value() : known_value(carries == 2);
    }
    if (out_carry) *out_carry = carries == 3 ? unknown_value() : known_value(carries == 2);
    return r;
}
value value_low(value a) { return value_mask(a, 8); }
value value_high(value a) { a.bits >>= 8; a.known >>= 8; return value_mask(a, 8); }
value value_join(value hi, value lo)
{
    value r = { (uint16_t)((hi.bits << 8) | (lo.bits & 255)),
                (uint16_t)((hi.known << 8) | (lo.known & 255)) };
    return value_mask(r, 16);
}
value value_inc(value a, int amount)
{
    return value_add(a, known_value((unsigned)amount), known_value(0), 16, NULL, NULL);
}
