# main.mk - include from a parent Makefile, or: make -f daemon/main/main.mk sim
MAIN_DIR   ?= $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))
CORE_DIR   ?= $(MAIN_DIR)/../core
HAL_DIR    ?= $(MAIN_DIR)/../hal
STUB_DIR   ?= $(MAIN_DIR)/tests/stubs
STORAGE_MK ?= $(MAIN_DIR)/../storage/storage.mk
SIM_BIN    ?= poultryd
TEST_BIN   ?= test_main
CC         ?= gcc
CSTD_FLAGS ?= -std=c11 -Wall -Wextra -Werror -O2 -g
LDLIBS_MAIN ?=

MAIN_SRCS  = $(MAIN_DIR)/daemon.c $(MAIN_DIR)/cmdq.c $(MAIN_DIR)/hal_glue.c $(MAIN_DIR)/status.c $(MAIN_DIR)/main.c
HTTP_SRCS ?= $(MAIN_DIR)/http_stub.c
CORE_SRCS ?= $(CORE_DIR)/core.c

# Part 1 (storage): use the real one if storage.mk is present, else the stubs under tests/stubs.
-include $(STORAGE_MK)
STORAGE_STUB_SRCS = $(addprefix $(STUB_DIR)/,engine_time.c json_out.c settings.c state_store.c logstore.c minijson.c)
ifeq ($(strip $(STORAGE_SRCS)),)
STORAGE_SRCS_USED = $(STORAGE_STUB_SRCS)
STORAGE_INC = -I$(STUB_DIR)
else
STORAGE_SRCS_USED = $(STORAGE_SRCS)
endif

# HAL: stubs by default (ASSUMED API). Real HAL: make HAL_SRCS="..." HAL_INC="-I..."
HAL_STUB_SRCS = $(addprefix $(STUB_DIR)/hal/,hal_json.c io.c hal_clock.c modbus_rtu.c vsensor.c watchdog.c)
ifeq ($(strip $(HAL_SRCS)),)
HAL_SRCS_USED = $(HAL_STUB_SRCS) $(STUB_DIR)/minijson.c
HAL_INC = -I$(STUB_DIR)/hal -I$(STUB_DIR)
else
HAL_SRCS_USED = $(HAL_SRCS)
endif

MAIN_INC = -I$(MAIN_DIR) -I$(CORE_DIR) $(STORAGE_INC) $(HAL_INC)
ALL_SRCS = $(sort $(MAIN_SRCS) $(HTTP_SRCS) $(CORE_SRCS) $(STORAGE_SRCS_USED) $(HAL_SRCS_USED))
TEST_SRCS = $(MAIN_DIR)/tests/test_main.c $(filter-out $(MAIN_DIR)/main.c,$(ALL_SRCS))

.PHONY: sim test-main
sim: $(SIM_BIN)
$(SIM_BIN): $(ALL_SRCS)
	$(CC) $(CSTD_FLAGS) $(CFLAGS) $(MAIN_INC) -o $@ $(sort $(ALL_SRCS)) $(LDLIBS_MAIN)
$(TEST_BIN): $(TEST_SRCS)
	$(CC) $(CSTD_FLAGS) $(CFLAGS) $(MAIN_INC) -o $@ $(sort $(TEST_SRCS)) $(LDLIBS_MAIN)
test-main: $(TEST_BIN)
	POULTRYD_QUIET=1 ./$(TEST_BIN)
