# Local HMI UART protocol (Fix 9)

This document describes the supported UART bridge as implemented in `hmi_bridge.c`.
The HMI is a local client. It does not choose its security source: the daemon binds
`UART_HMI` from the token configured for the bridge.

## 1. Physical link

| Item | Value |
|---|---|
| Device | Supplied at start with `-d`; never hard-code a board UART path |
| Forbidden device | The Linux console device named by `/proc/cmdline` (normally `ttyPS0`) |
| Serial format | 115200 baud default; supported range 9600–230400; 8N1, no flow control |
| Authentication | Required token file supplied with `-k`; regular file, mode 0600, at least 32 characters |
| Daemon | Loopback IPv4; default 127.0.0.1:8080 |
| Source | Always `UART_HMI`, selected by the daemon token binding, never by HMI JSON |

Start example (adjust device only after checking the actual board):

```sh
hmi_bridge -d /dev/ttyPS1 -k /etc/poultryd/token_hmi
```

Recommended HMI polling: `GET_STATE` at 1–2 Hz and `GET_SETTINGS` only when the
settings screen opens. The bridge rate-limits reads to 20/s (burst 20) and writes
to 5/s (burst 10).

## 2. Frame format

```text
+------+-----------+------+------+------------------+-----------+
| 0x7E | LEN (u16) | TYPE | SEQ  | PAYLOAD (JSON)   | CRC16     |
|  1 B |  2 B  LE  | 1 B  | 1 B  | LEN-2 bytes      | 2 B  LE   |
+------+-----------+------+------+------------------+-----------+
```

`LEN` counts TYPE + SEQ + PAYLOAD (minimum 2, maximum 8194). Payload maximum
is 8192 bytes so the contract-D state (including 16 fans) is not truncated. CRC is CRC-16/CCITT-FALSE over LEN + TYPE + SEQ + payload; the
check value for `123456789` is `0x29B1`. Multi-byte fields are little-endian.
A partial frame older than 200 ms is discarded. A CRC failure is silently
 discarded; retry after 300 ms with the same sequence number.

## 3. Message types

| Type | Name | Direction | Payload |
|---|---|---|---|
| 0x01 | GET_STATE | HMI → bridge | none |
| 0x02 | STATE | bridge → HMI | daemon state JSON |
| 0x03 | GET_SETTINGS | HMI → bridge | none |
| 0x04 | SETTINGS | bridge → HMI | daemon settings JSON |
| 0x05 | SET_SETTINGS | HMI → bridge | disabled until full settings-document mapping is implemented |
| 0x06 | COMMAND | HMI → bridge | canonical flat command object |
| 0x07 | ACK | bridge → HMI | `{"ack":<request type>,"status":<code>,"msg":"<text>"}` |
| 0x08 | PING | HMI → bridge | none; reply ACK `pong` |

### 3.1 State response

The bridge forwards `GET /api/state` without inventing or reshaping sensor,
fan, alarm or power fields. The HMI must tolerate fields added by later
contract-compatible firmware. Timestamps are UTC epoch seconds.

### 3.2 Settings write safety

`SET_SETTINGS` is intentionally rejected. The canonical settings API requires a
complete versioned document and `base_version`; the current HMI frame decoder
supports a flat scalar map only. A partial HMI write could reset or lose other
settings, so the bridge does not forward it. Read settings remain available via
`GET_SETTINGS`. Do not show a working settings-save button on the HMI until a
full-document, bounded payload and version-conflict UI are implemented and tested.

### 3.3 Command payloads

Commands use the names and flat argument shape from `docs/02_CANONICAL_SHARED_CONTRACT.md`.
Supported examples:

```json
{"cmd":"set_fan_mode","channel":"fan1","value":"MANUAL_ON","duration_s":14400}
{"cmd":"set_light_mode","value":"AUTO"}
{"cmd":"set_feeder","channel":"main_feeder","value":"ON"}
{"cmd":"set_feeder","channel":"feed_line1","value":"OFF"}
{"cmd":"set_feeder","channel":"feed_line2","value":"ON"}
{"cmd":"set_feeder","channel":"feed_line3","value":"OFF"}
{"cmd":"set_feeder","channel":"feed_line4","value":"ON"}
{"cmd":"gen_start"}
{"cmd":"gen_stop"}
{"cmd":"reset_power"}
{"cmd":"ack_alarm","value":"all"}
{"cmd":"mute_alarm","value":60}
{"cmd":"sync_clock","value":1795000000}
```

Fan channels are `fan1` through `fan16`. Fan mode values are `AUTO`,
`MANUAL_ON`, and `MANUAL_OFF`. Manual duration defaults to 14,400 seconds and
is capped at 14,400 seconds by the bridge. Feeder commands are manual-only and
accept exactly `main_feeder`, `feed_line1`, `feed_line2`, `feed_line3`, or
`feed_line4`, with `value` exactly `ON` or `OFF`. No feeder sensors, schedule,
sequence or automatic feeder operation is used. `gen_stop` behavior depends on the
configured generator mode; the default AMF mode rejects it as not applicable.

The HMI cannot send a `source` field. The bridge builds the daemon request and
adds `X-Auth-Token`; the daemon's token configuration maps that credential to
`UART_HMI`.

### 3.4 ACK status codes

| Code | Name | Meaning |
|---|---|---|
| 0 | OK | daemon accepted request |
| 1 | BAD_PAYLOAD | invalid JSON, key or command |
| 2 | OUT_OF_RANGE | value outside supported range |
| 3 | RATE_LIMITED | retry after at least 250 ms |
| 4 | DAEMON_DOWN | loopback daemon unavailable |
| 5 | DAEMON_ERR | daemon returned non-2xx |
| 6 | UNKNOWN_TYPE | unsupported UART message |

## 4. HTTP calls made by the bridge

| HMI request | Daemon request |
|---|---|
| GET_STATE | `GET /api/state` |
| GET_SETTINGS | `GET /api/settings` |
| COMMAND | `POST /api/command` |
| SET_SETTINGS | rejected locally; no HTTP request |

All requests include `X-Auth-Token` from the configured token file. The HTTP
body never contains a client-selected source. See the canonical API and settings
schema for exact response fields and error names.

## 5. Test status and limits

The bridge compiles with `-std=c11 -Wall -Wextra -Wpedantic -Werror` in the
host environment. The historical UART self-test uses an older mock API and is
not evidence that the current bridge has passed an end-to-end UART test. The
physical UART path, touch panel, token installation, daemon token binding and
actual board operation remain unverified. Update the HMI test fixture before
relying on the legacy 50/50 result.
