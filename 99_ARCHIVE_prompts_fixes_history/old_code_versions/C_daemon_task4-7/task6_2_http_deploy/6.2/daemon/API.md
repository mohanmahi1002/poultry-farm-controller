# poultryd HTTP API

Plain HTTP/1.1, JSON only, `Connection: close` on every response. No TLS, no
keep-alive, no chunked bodies: the daemon binds to `127.0.0.1` and the local
cloud agent is the only remote path.

> ASSUMPTION: the Shared Contract was not provided. Endpoint names are taken
> from the task text; port 8080 and the body shapes of status/settings/events
> are **engine-defined** (daemon_api.h of Task 6.1). The examples below show
> the HTTP layer exactly and the engine bodies as an illustration.

Base URL: `http://127.0.0.1:8080` (`bind` and `port` in `/etc/poultryd/daemon.json`).

## Authentication and source identification

A `source` field in a request body is **never trusted** and is ignored. The
source of a command is derived from how the caller authenticated:

| Request | Result | Source |
|---|---|---|
| `X-Auth-Token` equals the configured `token` | allowed | `SRC_CLOUD` (the cloud agent) |
| `X-Auth-Token` present but wrong | **401** (no fallback, even from loopback) | - |
| no token, peer is loopback, `trust_loopback: true` | allowed | `SRC_LOCAL` |
| no token, otherwise | **401** | - |

* The token comparison is constant time.
* `token` empty or `TODO_USER` means token auth is off; with `trust_loopback: false`
  every endpoint except `/api/health` then answers 401 (fail closed).
* `GET /api/health` needs no authentication (the init script and updater use it).
  It must not contain anything sensitive.
* Keep `bind` on `127.0.0.1`. If you bind elsewhere the token is the only protection and there is no TLS.

## Limits

Header 4 KB, body 16 KB, 8 simultaneous connections, 5 s total per connection.
A client that stalls is dropped after 5 s and never blocks the control loop.
If all 8 slots are taken (for example by stalled clients), new clients get an
immediate `503` until a slot frees up (at most 5 s).

## Errors

All errors: `{"ok":false,"error":"<message>"}`.

| Code | Meaning |
|---|---|
| 200 | OK |
| 400 | bad JSON, missing/ill-typed field, bad query value, chunked body |
| 401 | missing or wrong credentials (see above) |
| 404 | unknown path |
| 405 | wrong method for a known path (`Allow` header set) |
| 409 | command rejected by source precedence |
| 413 | body larger than 16 KB (also sent without reading the body) |
| 422 | settings rejected by validation |
| 431 | header larger than 4 KB |
| 500 | engine error |
| 503 | command queue full (`Retry-After: 1`), or no free connection slot |

## Endpoints

Set `T=your-token` for the examples.

### GET /api/health
```
curl -s http://127.0.0.1:8080/api/health
{"ok":true,"version":"v1.2.0","uptime_s":8123}
```
ASSUMPTION: the engine includes `"version"`; `update.sh` relies on it.

### GET /api/status
```
curl -s -H "X-Auth-Token: $T" http://127.0.0.1:8080/api/status
{"mode":"auto","temp_c":23.5,"setpoint_c":24.0,"outputs":{"fan1":false}}
```

### GET /api/settings, PUT /api/settings
```
curl -s -H "X-Auth-Token: $T" http://127.0.0.1:8080/api/settings
{"setpoint_c":24.0}

curl -s -X PUT -H "X-Auth-Token: $T" -H "Content-Type: application/json" \
     -d '{"setpoint_c":26.5}' http://127.0.0.1:8080/api/settings
{"ok":true}

curl -s -X PUT -H "X-Auth-Token: $T" -d '{"setpoint_c":99}' http://127.0.0.1:8080/api/settings
HTTP 422  {"ok":false,"error":"setpoint_c must be a number 10..40"}
```
Non-JSON bodies give 400; semantic validation is the engine's (422).

### POST /api/command
Body fields: `cmd` (string, required, max 23 chars), `channel` (string, optional,
max 31), `value` (number or boolean, optional), `reason` (string, optional,
max 63). Unknown fields are ignored. The engine decides which `cmd` values
need `channel`/`value` and answers 400 if they are missing.
```
curl -s -X POST -H "X-Auth-Token: $T" -H "Content-Type: application/json" \
     -d '{"cmd":"set_output","channel":"fan1","value":true,"reason":"manual"}' \
     http://127.0.0.1:8080/api/command
{"ok":true,"source":"cloud"}

# missing field
curl -s -X POST -H "X-Auth-Token: $T" -d '{"channel":"fan1"}' http://127.0.0.1:8080/api/command
HTTP 400  {"ok":false,"error":"missing required field: cmd"}

# local operator holds the channel
HTTP 409  {"ok":false,"error":"rejected: local operator has precedence"}

# queue full
HTTP 503  {"ok":false,"error":"command queue full"}   (Retry-After: 1)
```
`200` means the command was **accepted into the queue**; the effect shows up in
`/api/status` and `/api/events` on the next tick.

### GET /api/events?since=\<seq\>&max=\<n\>
`since` default 0 (integer >= 0), `max` default 50, capped at 200, must be >= 1.
```
curl -s -H "X-Auth-Token: $T" "http://127.0.0.1:8080/api/events?since=10&max=3"
{"since":10,"max":3,"events":[{"seq":11},{"seq":12},{"seq":13}]}

curl -s -H "X-Auth-Token: $T" "http://127.0.0.1:8080/api/events?max=abc"
HTTP 400  {"ok":false,"error":"max must be an integer >= 1"}
```
