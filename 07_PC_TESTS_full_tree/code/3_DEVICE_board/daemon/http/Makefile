# Compatibility entry point for the live daemon tree.
# The old task-6.2 source list and output layout are retired. All compilation
# now comes from daemon/main/main.mk, which links the real HAL, storage and HTTP.
BOARD_ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
DAEMON_ROOT := $(BOARD_ROOT)/daemon
HTTP_DIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
ARM_CC ?= arm-linux-gnueabihf-gcc
ARM_CFLAGS ?= -D_FILE_OFFSET_BITS=64 -D_TIME_BITS=64 -O2 -Wall -Wextra -Wpedantic -Werror
VERSION ?= fix10-nogit
DIST_ROOT ?= $(HTTP_DIR)/dist

.PHONY: all sim test-fast test-http test-all arm dist clean
all: sim
sim:
	$(MAKE) -C $(BOARD_ROOT) -f daemon/main/main.mk sim

test-fast:
	$(MAKE) -C $(DAEMON_ROOT) test-fast

test-http:
	$(MAKE) -C $(DAEMON_ROOT) test-http

test-all:
	$(MAKE) -C $(DAEMON_ROOT) test-all

# Cross build is intentionally opt-in. It fails loudly if the toolchain is absent.
arm:
	@command -v $(ARM_CC) >/dev/null 2>&1 || { echo "ERROR: $(ARM_CC) not installed; install the exact board toolchain first" >&2; exit 2; }
	mkdir -p $(DIST_ROOT)/arm
	$(MAKE) -C $(BOARD_ROOT) -f daemon/main/main.mk sim CC=$(ARM_CC) CFLAGS="$(ARM_CFLAGS)" SIM_BIN=$(DIST_ROOT)/arm/poultryd

# Package only after a successful ARM build. No x86 executable is copied here.
dist: arm
	mkdir -p $(DIST_ROOT)/poultryd-$(VERSION)/bin $(DIST_ROOT)/poultryd-$(VERSION)/init $(DIST_ROOT)/poultryd-$(VERSION)/config
	cp $(DIST_ROOT)/arm/poultryd $(DIST_ROOT)/poultryd-$(VERSION)/bin/poultryd
	cp $(HTTP_DIR)/deploy/poultryd.init $(DIST_ROOT)/poultryd-$(VERSION)/init/poultryd
	cp $(HTTP_DIR)/deploy/daemon.json.template $(DIST_ROOT)/poultryd-$(VERSION)/config/daemon.json.template
	cp $(HTTP_DIR)/deploy/update.conf.template $(DIST_ROOT)/poultryd-$(VERSION)/config/update.conf.template
	cp $(HTTP_DIR)/deploy/install.sh $(HTTP_DIR)/deploy/update.sh $(DIST_ROOT)/poultryd-$(VERSION)/
	printf '%s\n' '$(VERSION)' > $(DIST_ROOT)/poultryd-$(VERSION)/VERSION
	cd $(DIST_ROOT)/poultryd-$(VERSION) && find . -type f ! -name SHA256SUMS ! -name install.sh | sort | xargs sha256sum > SHA256SUMS
	cd $(DIST_ROOT) && tar -czf poultryd-$(VERSION).tar.gz poultryd-$(VERSION)

clean:
	rm -rf $(BOARD_ROOT)/poultryd $(DIST_ROOT)
