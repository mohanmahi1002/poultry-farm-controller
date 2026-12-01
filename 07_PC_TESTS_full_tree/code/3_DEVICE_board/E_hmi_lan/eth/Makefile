CC ?= gcc
CFLAGS ?= -O2 -std=c11 -Wall -Wextra -Wpedantic -Werror
.PHONY: all clean
all: eth_ctrl
eth_ctrl: eth_ctrl.c
	$(CC) $(CFLAGS) -o $@ $<
clean:
	rm -f eth_ctrl
