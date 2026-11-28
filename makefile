CC = clang
CFLAGS = -Wall -Wextra -Iinclude
SRC = $(wildcard src/*.c)
OBJ = $(patsubst src/%.c,lib/%.o,$(SRC))
TARGET = bin/8080

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJ)
	@mkdir -p bin
	$(CC) $(OBJ) -o $@

lib/%.o: src/%.c
	@mkdir -p lib
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -rf lib bin
