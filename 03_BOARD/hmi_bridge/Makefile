CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -Wpedantic -Werror -std=gnu11
.PHONY: all clean
all: hmi_bridge
hmi_bridge: hmi_bridge.c
	$(CC) $(CFLAGS) -o $@ $< -lm
clean:
	rm -f hmi_bridge
