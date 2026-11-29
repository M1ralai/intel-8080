#ifndef INTEL8080_LOGIC_H
#define INTEL8080_LOGIC_H
#include "machine.h"
typedef machine_value value;
value known_value(unsigned bits);
value unknown_value(void);
value value_mask(value a, unsigned width);
value value_and(value a, value b, unsigned width);
value value_or(value a, value b, unsigned width);
value value_xor(value a, value b, unsigned width);
value value_not(value a, unsigned width);
value value_add(value a, value b, value carry, unsigned width, value *out_carry, value *half);
value value_join(value hi, value lo);
value value_low(value a);
value value_high(value a);
value value_inc(value a, int amount);
value value_merge(value a, value b, unsigned width);
int value_known(value a, unsigned width);
#endif
