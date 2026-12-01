# Task 7 modules: alarms, power (ATS), feed.  Plain C11, no dependencies.
CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror
INC     := -Iinclude -Imodules
BUILD   := build

MODS    := alarms power feed

.PHONY: all test clean
all: $(addprefix $(BUILD)/test_,$(MODS))

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/test_%: tests/test_%.c modules/%.c modules/%.h tests/t.h include/contract_assumed.h | $(BUILD)
	$(CC) $(CFLAGS) $(INC) tests/test_$*.c modules/$*.c -o $@

# Runs every suite; exits non-zero if any scenario FAILs.
test: all
	@rc=0; for m in $(MODS); do ./$(BUILD)/test_$$m || rc=1; echo; done; \
	if [ $$rc -eq 0 ]; then echo "ALL SCENARIOS PASS"; else echo "SOME SCENARIOS FAILED"; fi; exit $$rc

clean:
	rm -rf $(BUILD)
