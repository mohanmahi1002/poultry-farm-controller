# make test                       -> build + run scenarios on the PC
# make CC=arm-linux-gnueabihf-gcc LDFLAGS=-static   -> cross build for the board (then copy build/test_core, run in PuTTY)
CC ?= gcc
CFLAGS ?= -std=c11 -Wall -Wextra -Wpedantic -Werror -O2
all: build/test_core
build/test_core: core/core.c core/core.h tests/test_core.c
	@mkdir -p build
	$(CC) $(CFLAGS) $(LDFLAGS) core/core.c tests/test_core.c -o $@
test: build/test_core
	./build/test_core
clean:
	rm -rf build
.PHONY: all test clean
