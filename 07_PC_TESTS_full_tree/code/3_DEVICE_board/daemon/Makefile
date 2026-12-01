# Run daemon suites from one place. Live source tree: daemon/ (C_daemon/ is archived).
# Usage from this directory: make test-fast | make test-http | make test-all | make clean
ROOT := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))

.PHONY: test-all test-fast test-core test-hal test-modules test-storage test-main test-http clean

test-fast: test-core test-hal test-modules test-storage test-main
	@echo "== FAST DAEMON SUITES PASS =="

test-all: test-fast test-http
	@echo "== ALL DAEMON SUITES PASS =="

test-core:
	$(MAKE) -C $(ROOT)/core test

test-hal:
	cd $(ROOT)/hal && gcc -std=gnu11 -Wall -Wextra -Wpedantic -Werror *.c -o /tmp/hal_test -lm && /tmp/hal_test selftest

test-modules:
	$(MAKE) -C $(ROOT)/modules test

test-storage:
	$(MAKE) -C $(ROOT)/storage -f storage.mk test-storage

# Main loop: real HAL + real storage.
test-main:
	cd $(ROOT)/.. && $(MAKE) -f daemon/main/main.mk test-main
	cd $(ROOT)/.. && $(MAKE) -f daemon/main/main.mk sim && mkdir -p sim_data && ./poultryd --sim --selftest --config daemon/main/sim/daemon.json
	cd $(ROOT)/.. && rm -rf sim_data poultryd test_main

# HTTP API against the real engine (poultryd --sim). Needs curl + python3.
test-http:
	cd $(ROOT)/.. && $(MAKE) -f daemon/main/main.mk sim
	cd $(ROOT)/.. && BIN=$$PWD/poultryd SIM=$$PWD/daemon/main/sim sh daemon/http/tests/test_http.sh
	cd $(ROOT)/.. && rm -rf poultryd

clean:
	rm -rf $(ROOT)/core/build $(ROOT)/modules/build $(ROOT)/storage/build $(ROOT)/main/build
	rm -f $(ROOT)/../poultryd $(ROOT)/../test_main /tmp/hal_test
