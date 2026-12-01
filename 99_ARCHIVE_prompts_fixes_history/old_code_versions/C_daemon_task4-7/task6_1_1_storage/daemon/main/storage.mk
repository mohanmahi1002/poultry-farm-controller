# storage.mk - Part 1 (storage layer) Makefile fragment.
# Run from daemon/main:  make -f storage.mk test-storage
# Part 2 includes this file and uses STORAGE_SRCS / STORAGE_EXT_SRCS / STORAGE_CFLAGS / STORAGE_LIBS.
STORAGE_DIR ?= $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))
CORE_DIR    ?= $(STORAGE_DIR)/../core
HAL_DIR     ?= $(STORAGE_DIR)/../hal
STORAGE_BUILD ?= $(STORAGE_DIR)/build
CC          ?= gcc

# our sources
STORAGE_SRCS = $(STORAGE_DIR)/engine_time.c $(STORAGE_DIR)/json_out.c $(STORAGE_DIR)/atomic_file.c \
               $(STORAGE_DIR)/settings.c $(STORAGE_DIR)/state_store.c $(STORAGE_DIR)/logstore.c
# read-only sources from core and hal that the storage layer links against
STORAGE_EXT_SRCS = $(CORE_DIR)/core.c $(HAL_DIR)/hal_json.c
STORAGE_INC = -I$(STORAGE_DIR) -I$(CORE_DIR) -I$(HAL_DIR)

# SQLite: auto = use it only if sqlite3.h is found (add --sysroot=... in SQLITE_PROBE_FLAGS when cross compiling); yes / no force it
SQLITE ?= auto
HASH := \#
ifeq ($(SQLITE),auto)
  ifneq ($(shell printf '%s\n' '$(HASH)include <sqlite3.h>' | $(CC) $(SQLITE_PROBE_FLAGS) -E -x c - >/dev/null 2>&1 && echo y),)
    SQLITE := yes
  else
    SQLITE := no
  endif
endif
ifeq ($(SQLITE),yes)
  STORAGE_CFLAGS_SQ = -DHAVE_SQLITE3
  STORAGE_LIBS = -lsqlite3 -lm
else
  STORAGE_CFLAGS_SQ =
  STORAGE_LIBS = -lm
endif
STORAGE_CFLAGS = -std=c11 -Wall -Wextra -Werror -O2 $(STORAGE_INC) $(STORAGE_CFLAGS_SQ)

$(STORAGE_BUILD)/test_storage: $(STORAGE_SRCS) $(STORAGE_EXT_SRCS) $(STORAGE_DIR)/tests/test_storage.c $(STORAGE_DIR)/tests/test_storage.h
	@mkdir -p $(STORAGE_BUILD)
	$(CC) $(STORAGE_CFLAGS) -DSTORAGE_TEST_MAIN $(STORAGE_SRCS) $(STORAGE_EXT_SRCS) $(STORAGE_DIR)/tests/test_storage.c -o $@ $(STORAGE_LIBS)

test-storage: $(STORAGE_BUILD)/test_storage
	$<

clean-storage:
	rm -rf $(STORAGE_BUILD)

.PHONY: test-storage clean-storage
