# Cross-compile example: make CC=arm-linux-gnueabihf-gcc LDFLAGS=-static
CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror
LDFLAGS ?=
HAL_DIR := ../../02_VITIS/daemon/hal
HAL_SRC := $(HAL_DIR)/io.c $(HAL_DIR)/hal_json.c
all: poultry-agent
poultry-agent: agent.c gpio_sync.c gpio_sync.h clock_policy.h $(HAL_SRC) $(HAL_DIR)/io.h $(HAL_DIR)/hal_json.h
	$(CC) $(CFLAGS) -I$(HAL_DIR) agent.c gpio_sync.c $(HAL_SRC) -o $@ $(LDFLAGS) -lm
strip: poultry-agent
	strip poultry-agent
test-gpio-safety:
	$(CC) $(CFLAGS) -I$(HAL_DIR) gpio_sync_safety_test.c gpio_sync.c $(HAL_SRC) -o /tmp/gpio_sync_safety_test -lm
	/tmp/gpio_sync_safety_test
test-clock-policy:
	$(CC) $(CFLAGS) clock_policy_test.c -o /tmp/gpio_clock_policy_test
	/tmp/gpio_clock_policy_test
test-host: poultry-agent test-gpio-safety test-clock-policy
clean:
	rm -f poultry-agent
.PHONY: all strip clean test-gpio-safety test-clock-policy test-host
