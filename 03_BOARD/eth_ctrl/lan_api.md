# ETH_CTRL local Ethernet HTTP gateway (Fix 9)

`eth_ctrl` is a local LAN gateway. It authenticates clients, applies rate
limits and lockout, and forwards supported requests to the real daemon on
loopback. The daemon token configured for this process binds all writes to
`ETH_CTRL`; clients cannot select their own source.

## 1. Build and run

The current implementation supports the HTTP/JSON API only. A Modbus TCP
server is **not implemented** in this source tree; the old register table below
has therefore been removed from the supported interface. Do not configure a
Modbus client against this version.

Configuration example: `eth/eth_ctrl.conf.example`. It requires distinct
random read-only and read-write keys (minimum 32 characters) and the daemon's
ETH_CTRL token. Store the configuration with permissions 0600. Do not commit
real keys to Git.

```sh
make clean
make
```

The process defaults to loopback bind for safety. Change the bind address only
after confirming the board's LAN interface and firewall policy. Use a trusted
LAN/VLAN; this service is plain HTTP and does not encrypt traffic.

## 2. Authentication and limits

* `X-API-Key` is required on all routes except `GET /health`.
* The read-only key may call GET routes only. The read-write key may call GET,
  PUT and POST routes.
* Keys are compared in constant time and are not logged.
* Five invalid keys from one IP inside 60 seconds cause a 60-second IP lockout.
* Per-client rate limits and write limits apply; requests larger than 2048 bytes
  are rejected. Locked clients receive HTTP 429 after their request is consumed.
* The daemon receives `X-Auth-Token` for the configured ETH_CTRL token. The
  gateway does not put `source` in the body.

## 3. Supported endpoints

Base URL: `http://<controller-ip>:8081` (configure bind and port in the service
configuration).

| Method | Path | Role | Body | Behavior |
|---|---|---|---|---|
| GET | `/health` | none | none | gateway liveness |
| GET | `/api/state` | read | none | forwards daemon state |
| GET | `/api/settings` | read | none | forwards daemon settings |
| PUT | `/api/settings` | write | complete settings document + `base_version` | forwards versioned settings to daemon |
| POST | `/api/command` | write | canonical command body | queues daemon command |
| POST | `/api/ack` | write | canonical alarm ack/mute body | forwards alarm action |

The gateway does not add routes for `/alarms`, `/logs` or `/board`. Use the
cloud backend for those views. Writes are authenticated twice: first at the
LAN gateway and then at the daemon via the token-bound source credential.

### Example requests

```sh
curl -H "X-API-Key: $RO_KEY" http://192.168.1.50:8081/api/state
```

```sh
curl -H "X-API-Key: $RW_KEY" -H "Content-Type: application/json" -X POST -d '{"cmd":"set_feeder","channel":"main_feeder","value":"ON"}' http://192.168.1.50:8081/api/command
```

A settings write must send the full supported document and its current
`base_version`; do not send a scalar patch or invent defaults. If the board-side
schema does not support a setting, the daemon must reject it rather than silently
ignore it.

## 4. Responses and errors

Success bodies are the daemon's contract response (or `{"ok":true,"service":"ETH_CTRL"}`
for `/health`). Errors use the canonical `error` field, for example:

```json
{"ok":false,"error":"unauthorized","msg":"missing or invalid key"}
```

Expected HTTP statuses: 400 invalid payload, 401 missing/wrong key, 403 read-only
key on write, 404 unsupported path, 413 body too large, 429 rate limit/lockout,
502/504 daemon unavailable or timeout. Daemon validation errors are passed through
where possible.

## 5. Verification and known limitations

`python3 eth/tests/test_eth_ctrl.py` exercises the loopback gateway, including
read/write authentication, source spoofing rejection, oversized bodies and
lockout: 9/9 passed in the Fix 9 host test session. The service compiles with
strict C warnings-as-errors. This does not verify the physical Ethernet interface,
network isolation, router/firewall policy, target BusyBox runtime or production
secret provisioning. Modbus TCP, TLS, IPv6 and multi-client concurrency are not
implemented/verified in this release.
