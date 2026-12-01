# CHANGES in this zip (Fix 5g-1: mute_alarm + mute_min)

On top of Fix 5f. Paths under `code/3_DEVICE_board/daemon/`. `core/`, `storage/`, `modules/`, `hal/` were NOT changed.

## Edited
- `main/daemon_api.h`: new command type `CMD_MUTE_ALARMS`; two new fields in `daemon_cmd_t`: `mute_min` and `mute` (`mute` is only used by `CMD_ACK_ALARMS`: ack + mute in one request).
- `main/cmdq.h`, `main/cmdq.c`: `mute_pending` / `mute_min` in the queue; new one-shot `cmdq_take_mute()` (same style as `cmdq_take_ack`); `mute_min` above 1440 is refused (`DAEMON_ERR_BADARG`); mute does not touch the state file.
- `main/daemon.c` (`tick`): takes the mute request and passes it to `aw_tick(...)` (it was a fixed `false` before). `mute_min` sets `aw.cfg.mute_timeout_ms` (minutes x 60000).
- `http/main/http_server.c`: `mute_alarm` is no longer 501. `value` = minutes (integer 0..1440, number or text, none = 0). `POST /api/ack` with `mute_min` now really mutes (answer says `"mute":"requested"`, was `"not_implemented"`). `mute_min` must be an integer 0..1440, else 400 `bad_field`.
- `main/tests/test_main.c`: new `t_mute` (12 checks) -> main loop 213.
- `http/tests/test_http.sh`: 501 list no longer has `mute_alarm`; new checks for mute_alarm and mute_min -> HTTP 197.
- `http/API.md`, `README_START_HERE.md`, `FIX_PROGRESS.md`, this file.

## Rules / decisions (owner: confirm or change)
1. **Mute means (alarm module rule, not changed):** the buzzer is silent until a NEW alarm is raised. With `mute_min` N > 0 it also re-sounds after N minutes if a CRITICAL alarm is still unacked. `mute_min` 0 or absent = until a new alarm.
2. **The alarm relay is never changed by mute** (or ack).
3. Maximum 1440 minutes (24 h). My choice, not in the contract. Say if you want another limit.
4. Mute only has an effect while an alarm is active and unacked (alarm module rule). Mute with nothing to mute is accepted and does nothing.
5. The timeout is one global value (the last mute request wins).
6. Mute is not saved over a reboot (after a reboot an unacked alarm sounds again: safe side).

## Tests (all run)
core 92, HAL 11, modules 40, storage 44, main loop **213**, HTTP **197**, `--sim --selftest` PASS, `-Wall -Wextra -Werror` clean, main loop under ASan+UBSan 213/213.
Break tests, both caught: (1) tick always passes `mute=false` -> 3 mute checks fail; (2) `mute_min` ignored (timeout 0) -> "after mute_min the buzzer sounds again" fails. Code restored byte for byte.

Run: `cd code/3_DEVICE_board/daemon && make test-all`
