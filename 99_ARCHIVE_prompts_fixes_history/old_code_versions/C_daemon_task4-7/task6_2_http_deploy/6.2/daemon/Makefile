# daemon/Makefile - cross build, tests, dist (Task 6.2)
#
# ASSUMPTION (6.1 main.mk was not provided): main/main.mk may define
#   MAIN_SRCS   the .c files of daemon/main that make up poultryd
# If it does not, every main/*.c except http_stub.c and *_test*.c is used.
# http_server.c and http_util.c are always added (http_stub.c is removed).
#
# Usage:  make                 ARM poultryd, hal_test, test_core
#         make pc              native poultryd (run with --sim)
#         make test            all PC tests
#         make static          fully static ARM poultryd
#         make dist            poultryd-<version>.tar.gz + .sha256
#         make clean

CROSS   ?= arm-linux-gnueabihf-
SYSROOT ?=
# SQLITE: auto | yes | no   (auto = probe for sqlite3.h in the sysroot/host)
SQLITE  ?= auto
ARCH_FLAGS ?= -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard
VERSION ?= $(shell git describe --tags --always --dirty 2>/dev/null || echo 0.0.0-nogit)

CC_ARM := $(CROSS)gcc
STRIP  := $(CROSS)strip
CC_PC  ?= cc

WARN    := -std=c11 -Wall -Wextra -Werror -O2
DEFS    := -DPOULTRYD_VERSION=\"$(VERSION)\"
INCS    := -Icore -Ihal -Imain
SYSFLAG := $(if $(SYSROOT),--sysroot=$(SYSROOT),)
ARM_CFLAGS := $(WARN) $(ARCH_FLAGS) $(SYSFLAG) $(DEFS) $(INCS)
PC_CFLAGS  := $(WARN) $(DEFS) $(INCS)
LDLIBS_BASE := -lrt -lm

-include main/main.mk

# ---- source lists ------------------------------------------------------------
CORE_SRCS    := $(filter-out %/test_%.c,$(wildcard core/*.c))
HAL_SRCS     := $(filter-out hal/hal_test.c hal/test_%.c,$(wildcard hal/*.c))
ifeq ($(strip $(MAIN_SRCS)),)
MAIN_SRCS    := $(filter-out main/http_stub.c main/%_test.c main/test_%.c,$(wildcard main/*.c))
endif
MAIN_SRCS    := $(filter-out main/http_stub.c,$(MAIN_SRCS)) main/http_server.c main/http_util.c
DAEMON_SRCS  := $(sort $(CORE_SRCS) $(HAL_SRCS) $(MAIN_SRCS))
HDRS         := $(wildcard core/*.h hal/*.h main/*.h)
HAL_TEST_SRC := $(firstword $(wildcard hal/hal_test.c hal/tools/hal_test.c))
CORE_TEST_SRC:= $(firstword $(wildcard core/test_core.c core/tests/test_core.c tests/test_core.c))

# ---- sqlite probe: header AND library must link (a sysroot can have only one) --
probe = $(shell printf '\#include <sqlite3.h>\nint main(void){return (int)sqlite3_libversion_number();}\n' | $(1) -x c - -lsqlite3 -o /dev/null >/dev/null 2>&1 && echo yes || echo no)
ifeq ($(SQLITE),auto)
SQLITE_ARM := $(call probe,$(CC_ARM) $(SYSFLAG))
SQLITE_PC  := $(call probe,$(CC_PC))
else
SQLITE_ARM := $(SQLITE)
SQLITE_PC  := $(SQLITE)
endif
ifeq ($(SQLITE_ARM),yes)
ARM_CFLAGS += -DHAVE_SQLITE3
ARM_LIBS   := $(LDLIBS_BASE) -lsqlite3
else
ARM_LIBS   := $(LDLIBS_BASE)
endif
ifeq ($(SQLITE_PC),yes)
PC_CFLAGS  += -DHAVE_SQLITE3
PC_LIBS    := $(LDLIBS_BASE) -lsqlite3
else
PC_LIBS    := $(LDLIBS_BASE)
endif

OUT_ARM := build/arm
OUT_PC  := build/pc
OUT_ST  := build/static
DISTDIR := build/dist/poultryd-$(VERSION)
TARBALL := build/poultryd-$(VERSION).tar.gz

.PHONY: all pc test test-http test-core test-hal static dist clean info

all: $(OUT_ARM)/poultryd $(OUT_ARM)/hal_test $(OUT_ARM)/test_core

info:
	@echo "VERSION=$(VERSION)  CC=$(CC_ARM)  SYSROOT=$(SYSROOT)"
	@echo "sqlite: arm=$(SQLITE_ARM) pc=$(SQLITE_PC)"
	@echo "sources: $(DAEMON_SRCS)"

$(OUT_ARM) $(OUT_PC) $(OUT_ST):
	mkdir -p $@

# One binary per command line (no object dir): simple and robust with the IDE.
$(OUT_ARM)/poultryd: $(DAEMON_SRCS) $(HDRS) | $(OUT_ARM)
	$(CC_ARM) $(ARM_CFLAGS) -o $@.unstripped $(filter %.c,$^) $(ARM_LIBS)
	$(STRIP) -o $@ $@.unstripped

$(OUT_ARM)/hal_test: $(HAL_SRCS) $(HDRS) | $(OUT_ARM)
	@if [ -z "$(HAL_TEST_SRC)" ]; then \
	    echo "ASSUMPTION: hal/hal_test.c not found, skipping hal_test"; \
	else \
	    set -e; \
	    echo "$(CC_ARM) hal_test"; \
	    $(CC_ARM) $(ARM_CFLAGS) -o $@.unstripped $(HAL_TEST_SRC) $(filter %.c,$(HAL_SRCS)) $(LDLIBS_BASE); \
	    $(STRIP) -o $@ $@.unstripped; \
	fi

$(OUT_ARM)/test_core: $(CORE_SRCS) $(HDRS) | $(OUT_ARM)
	@if [ -z "$(CORE_TEST_SRC)" ]; then \
	    echo "ASSUMPTION: test_core.c not found, skipping test_core"; \
	else \
	    set -e; \
	    echo "$(CC_ARM) test_core"; \
	    $(CC_ARM) $(ARM_CFLAGS) -o $@.unstripped $(CORE_TEST_SRC) $(filter %.c,$(CORE_SRCS)) $(LDLIBS_BASE); \
	    $(STRIP) -o $@ $@.unstripped; \
	fi

pc: $(OUT_PC)/poultryd
$(OUT_PC)/poultryd: $(DAEMON_SRCS) $(HDRS) | $(OUT_PC)
	$(CC_PC) $(PC_CFLAGS) -o $@ $(filter %.c,$^) $(PC_LIBS)

static: $(OUT_ST)/poultryd
$(OUT_ST)/poultryd: $(DAEMON_SRCS) $(HDRS) | $(OUT_ST)
	$(CC_ARM) $(ARM_CFLAGS) -static -o $@.unstripped $(filter %.c,$^) $(ARM_LIBS)
	$(STRIP) -o $@ $@.unstripped

# ---- tests (PC) ------------------------------------------------------------
test: test-http test-core test-hal

$(OUT_PC)/test_http_server: tests/test_http_main.c main/http_server.c main/http_util.c $(wildcard main/*.h tests/stub/*.h) | $(OUT_PC)
	$(CC_PC) $(WARN) -Itests/stub -Imain -o $@ tests/test_http_main.c main/http_server.c main/http_util.c

test-http: $(OUT_PC)/test_http_server
	BIN=$(OUT_PC)/test_http_server sh tests/test_http.sh

test-core:
	@if [ -z "$(CORE_TEST_SRC)" ]; then \
	    echo "ASSUMPTION: core test not found, skipped"; \
	else \
	    set -e; mkdir -p $(OUT_PC); \
	    $(CC_PC) $(PC_CFLAGS) -o $(OUT_PC)/test_core $(CORE_TEST_SRC) $(CORE_SRCS) $(LDLIBS_BASE); \
	    $(OUT_PC)/test_core; \
	fi

test-hal:
	@echo "hal tests: run hal_test --sim from Task 5 (not part of this task)"

# ---- dist ------------------------------------------------------------------
dist: all
	rm -rf $(DISTDIR) && mkdir -p $(DISTDIR)/bin $(DISTDIR)/init $(DISTDIR)/config
	cp $(OUT_ARM)/poultryd $(DISTDIR)/bin/
	cp $(OUT_ARM)/poultryd.unstripped $(DISTDIR)/bin/
	@for b in hal_test test_core; do [ -f $(OUT_ARM)/$$b ] && cp $(OUT_ARM)/$$b $(DISTDIR)/bin/ || true; done
	cp deploy/poultryd.init $(DISTDIR)/init/poultryd
	cp deploy/daemon.json.template deploy/update.conf.template $(DISTDIR)/config/
	cp deploy/install.sh deploy/update.sh $(DISTDIR)/
	chmod 0755 $(DISTDIR)/install.sh $(DISTDIR)/update.sh $(DISTDIR)/init/poultryd
	echo "$(VERSION)" > $(DISTDIR)/VERSION
	cd $(DISTDIR) && find . -type f ! -name SHA256SUMS | sort | xargs sha256sum > SHA256SUMS
	tar -C build/dist -czf $(TARBALL) poultryd-$(VERSION)
	cd build && sha256sum poultryd-$(VERSION).tar.gz > poultryd-$(VERSION).tar.gz.sha256
	@echo "built $(TARBALL) and its .sha256"

clean:
	rm -rf build
