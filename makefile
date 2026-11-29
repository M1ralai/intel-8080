CC = clang
AR = ar
CPPFLAGS = -Iinclude -Isrc
CFLAGS = -std=c99 -O2 -Wall -Wextra -Wpedantic -Werror
CORE = src/logic.c src/bus.c src/alu.c src/memory.c src/io.c src/clock.c src/opcode.c src/cpu.c src/machine.c
OBJ = $(patsubst src/%.c,lib/%.o,$(CORE))

.PHONY: all clean test test-logic sanitize serve
all: bin/8080 lib/lib8080.a bin/diagnostic

serve:
	python3 -m http.server 8085 --bind 127.0.0.1

lib/%.o: src/%.c
	@mkdir -p lib
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

lib/lib8080.a: $(OBJ)
	$(AR) rcs $@ $^

bin/8080: src/main.c lib/lib8080.a
	@mkdir -p bin
	$(CC) $(CPPFLAGS) $(CFLAGS) $< lib/lib8080.a $(LDFLAGS) -o $@

bin/test-%: tests/test_%.c lib/lib8080.a
	@mkdir -p bin
	$(CC) $(CPPFLAGS) $(CFLAGS) $< lib/lib8080.a $(LDFLAGS) -o $@

test-logic: bin/test-logic
	./bin/test-logic

test: bin/test-logic bin/test-machine bin/test-cpu bin/test-edges
	./bin/test-logic
	./bin/test-machine
	./bin/test-cpu
	./bin/test-edges

sanitize:
	$(MAKE) clean
	$(MAKE) CFLAGS='-std=c99 -O1 -g -Wall -Wextra -Wpedantic -Werror -fsanitize=address,undefined -fno-omit-frame-pointer' LDFLAGS='-fsanitize=address,undefined' test

clean:
	rm -rf lib bin

-include $(OBJ:.o=.d)

bin/diagnostic: tests/diagnostic.c lib/lib8080.a
	@mkdir -p bin
	$(CC) $(CPPFLAGS) $(CFLAGS) $< lib/lib8080.a $(LDFLAGS) -o $@
