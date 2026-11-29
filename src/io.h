#ifndef INTEL8080_IO_H
#define INTEL8080_IO_H
#include "machine.h"
struct io { uint8_t devices[256]; };
enum machine_error io_map(struct io *io, const struct machine_io_region *r);
#endif
