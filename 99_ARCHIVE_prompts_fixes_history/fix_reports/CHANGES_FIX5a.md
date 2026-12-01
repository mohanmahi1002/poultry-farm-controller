# CHANGES in this zip (Fix 5a: lead fan restored after reboot)

On top of Fix 4 (see `CHANGES_FIX4.md`). Paths under `code/3_DEVICE_board/daemon/`.

## Edited
- `main/daemon.c` (2 lines: `core_set_lead_fan` after `core_state_init`; `persist()` uses `core_get_lead_fan`)
- `main/tests/test_main.c` (+2 checks, 88 total)
- `../../../FIX_PROGRESS.md` (Fix 5a section, plan split into small steps)

## New
- `CHANGES_FIX5a.md` (this file)

Nothing else changed. Run: `cd code/3_DEVICE_board/daemon && make test-all`
