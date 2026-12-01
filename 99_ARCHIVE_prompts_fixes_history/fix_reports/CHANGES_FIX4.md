# CHANGES in this zip (Fix 4: HTTP server on the real engine)

Read `FIX_PROGRESS.md` section "Fix 4" for the reasons, tests and open points. This file is the plain file list.
All paths are under `code/3_DEVICE_board/daemon/`. `core/`, `storage/`, `hal/`, `modules/` were NOT changed.

## Rewritten
- `http/main/http_server.c` (engine adapter, 3 tokens -> sources, `/api/state`, `/api/command/<id>`, `/api/ack`, 202, 409/422 for settings, snake_case errors, command table)
- `http/tests/test_http.sh` (170 checks against the real `poultryd --sim`)
- `http/API.md`

## Edited
- `main/daemon_api.h`, `main/cmdq.c`, `main/cmdq.h`, `main/daemon.c`, `main/daemon.h`, `main/status.c`, `main/hal_glue.c`, `main/hal_glue.h`, `main/main.c`
- `main/main.mk` (links the real HTTP), `Makefile` (`test-http` in `test-all`)
- `main/tests/test_main.c` (+18 checks, 86 total)
- `http/main/http_util.c` (status texts 202, 501)
- `http/deploy/daemon.json.template` (`http` block), `http/Makefile` (notice only), `http/REPORT_6_2.md` and `http/contract_assumptions_6_2.md` (historical note)
- `FIX_PROGRESS.md`

## Deleted
- `main/http_stub.c`, `http/main/http_server.h`, `http/tests/test_http_main.c`, `http/tests/stub/daemon_api.h`

## New
- `CHANGES_FIX4.md` (this file)

## Run everything
`cd code/3_DEVICE_board/daemon` then `make test-all` (needs gcc, curl, python3).
