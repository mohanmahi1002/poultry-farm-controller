# main.mk - include from a parent Makefile, or: make -f daemon/main/main.mk sim
MAIN_DIR   := $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))
CORE_DIR := $(MAIN_DIR)/../core
HAL_DIR := $(MAIN_DIR)/../hal
MODULES_DIR := $(MAIN_DIR)/../modules
STORAGE_MK := $(MAIN_DIR)/../storage/storage.mk
SIM_BIN    ?= poultryd
TEST_BIN   ?= test_main
CC         ?= gcc
CSTD_FLAGS ?= -std=c11 -Wall -Wextra -Werror -O2 -g
LDLIBS_MAIN ?= -lm

MAIN_SRCS  = $(MAIN_DIR)/alarm_wire.c $(MAIN_DIR)/power_wire.c $(MAIN_DIR)/feed_wire.c $(MODULES_DIR)/alarms.c $(MODULES_DIR)/power.c $(MODULES_DIR)/feed.c $(MAIN_DIR)/daemon.c $(MAIN_DIR)/cmdq.c $(MAIN_DIR)/hal_glue.c $(MAIN_DIR)/status.c $(MAIN_DIR)/main.c
HTTP_DIR := $(MAIN_DIR)/../http/main
# HTTP: the REAL server (Fix 4). http_stub.c is deleted. It talks to the engine only through main/daemon_api.h.
HTTP_SRCS ?= $(HTTP_DIR)/http_server.c $(HTTP_DIR)/http_util.c
CORE_SRCS ?= $(CORE_DIR)/core.c

# Storage: ALWAYS the real one in daemon/storage (the old stub storage was deleted in Fix 1c: it used a different settings schema).
.DEFAULT_GOAL := sim
include $(STORAGE_MK)
STORAGE_SRCS_USED = $(STORAGE_SRCS)

# HAL: ALWAYS the real HAL in daemon/hal (it has its own sim backends: io "sim", vsensor, watchdog "sim").
HAL_SRCS_USED = $(addprefix $(HAL_DIR)/,hal_json.c io.c hal_clock.c modbus_rtu.c vsensor.c watchdog.c)
HAL_INC = -I$(HAL_DIR)

MAIN_INC = -I$(MAIN_DIR) -I$(HTTP_DIR) -I$(MODULES_DIR) -I$(MODULES_DIR)/include -I$(CORE_DIR) $(STORAGE_INC) $(HAL_INC)
ALL_SRCS = $(sort $(MAIN_SRCS) $(HTTP_SRCS) $(CORE_SRCS) $(STORAGE_SRCS_USED) $(HAL_SRCS_USED))
TEST_SRCS = $(MAIN_DIR)/tests/test_main.c $(filter-out $(MAIN_DIR)/main.c,$(ALL_SRCS))

.PHONY: sim test-main
sim: $(SIM_BIN)
$(SIM_BIN): $(ALL_SRCS)
	$(CC) $(CSTD_FLAGS) $(CFLAGS) $(MAIN_INC) -o $@ $(sort $(ALL_SRCS)) $(LDLIBS_MAIN) $(STORAGE_LIBS)
$(TEST_BIN): $(TEST_SRCS)
	$(CC) $(CSTD_FLAGS) -DGLUE_TEST_HOOKS $(CFLAGS) $(MAIN_INC) -o $@ $(sort $(TEST_SRCS)) $(LDLIBS_MAIN) $(STORAGE_LIBS)
test-main: $(TEST_BIN)
	POULTRYD_QUIET=1 ./$(TEST_BIN)
