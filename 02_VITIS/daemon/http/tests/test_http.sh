#!/bin/sh
# test_http.sh - HTTP API tests against the REAL engine: `poultryd --sim --foreground` (Fix 4).
# There is no mock engine any more. Needs: curl, python3, a built poultryd.
#   BIN=<path to poultryd>   SIM=<folder with io_map.json + vsensor_ramp.json>   (daemon/Makefile `test-http` sets both)
# Exit 0 = all pass.
BIN=${BIN:-./poultryd}
SIM=${SIM:-daemon/main/sim}
# Allocate ephemeral loopback ports by default; explicit P1..P5 overrides remain supported.
if [ -z "${P1:-}${P2:-}${P3:-}${P4:-}${P5:-}" ]; then
    PORTS=$(python3 -c 'import socket; p=[]
while len(p)<5:
 s=socket.socket(); s.bind(("127.0.0.1",0)); n=s.getsockname()[1]; s.close()
 if n not in p: p.append(n)
print(" ".join(map(str,p)))')
    set -- $PORTS
    P1=$1; P2=$2; P3=$3; P4=$4; P5=$5
else
    P1=${P1:-18080}; P2=${P2:-18081}; P3=${P3:-18082}; P4=${P4:-18083}; P5=${P5:-18084}
fi
DIR=$(cd "$(dirname "$0")" && pwd)
PASS=0; FAIL=0
TMP=$(mktemp -d)
BIN=$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")
SIM=$(cd "$SIM" && pwd)
PIDS=""
cleanup() {
    # Each server is started under setsid. Kill its whole process group so a
    # timed-out/aborted test never leaves a daemon holding the fixed test ports.
    for p in $PIDS; do kill -TERM "$p" 2>/dev/null || true; kill -TERM -- "-$p" 2>/dev/null || true; done
    sleep 0.1
    for p in $PIDS; do kill -KILL "$p" 2>/dev/null || true; kill -KILL -- "-$p" 2>/dev/null || true; done
    rm -rf "$TMP"
}
trap cleanup EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM

TC=cloud-token-0123456789
TH=hmi-token-0123456789ab
TE=eth-token-0123456789ab
ok()   { PASS=$((PASS+1)); echo "ok   - $1"; }
bad()  { FAIL=$((FAIL+1)); echo "FAIL - $1 ($2)"; }
code() { curl -s -o "$TMP/body" -w '%{http_code}' --max-time 8 "$@"; }
expect() { n=$1; w=$2; shift 2; g=$(code "$@"); [ "$g" = "$w" ] && ok "$n" || bad "$n" "want $w got $g: $(head -c 160 "$TMP/body" 2>/dev/null)"; }
has()  { grep -q "$2" "$TMP/body" && ok "$1" || bad "$1" "body lacks $2: $(head -c 160 "$TMP/body")"; }
# chk <name> <python expression on d = parsed body of the last request>
chk()  { python3 - "$TMP/body" "$2" <<'PY' && ok "$1" || bad "$1" "$(head -c 200 "$TMP/body")"
import json, sys
d = json.load(open(sys.argv[1]))
sys.exit(0 if eval(sys.argv[2]) else 1)
PY
}
jval() { python3 -c "import json,sys; d=json.load(open('$TMP/body')); print($1)"; }

mkcfg() { # mkcfg <dir> <port> <more http members, starting with a comma>
    mkdir -p "$1/data"
    cat > "$1/c.json" <<EOF
{"data_dir":"$1/data","http":{"bind":"127.0.0.1","port":$2$3},
 "io":{"map":"$SIM/io_map.json"},"sim":{"script":"$SIM/vsensor_ramp.json"},
 "sensors":{"control":"sim1","max_age_s":30},"tz_offset_min":330}
EOF
}
start() { # start <dir> -> pid in $LASTPID
    ( setsid "$BIN" --sim --foreground --config "$1/c.json" >"$1/out" 2>"$1/err" </dev/null & echo $! > "$1/pid" )
    LASTPID=$(cat "$1/pid"); PIDS="$PIDS $LASTPID"
}
wait_up() { i=0; while [ $i -lt 60 ]; do curl -sf -o /dev/null --max-time 1 "http://127.0.0.1:$1/api/health" && return 0; i=$((i+1)); sleep 0.1; done; return 1; }
stop_wait() { kill -TERM $1 2>/dev/null; i=0; while kill -0 $1 2>/dev/null && [ $i -lt 50 ]; do i=$((i+1)); sleep 0.1; done; }
poll_state() { # poll_state <url> <want> <hdr> -> waits up to 6 s for state==want
    i=0; while [ $i -lt 30 ]; do
        curl -s --max-time 3 -H "$3" "$1" > "$TMP/body"
        [ "$(jval "d['state']" 2>/dev/null)" = "$2" ] && return 0
        i=$((i+1)); sleep 0.2
    done; return 1
}

mkcfg "$TMP/s1" $P1 ",\"token_cloud\":\"$TC\",\"token_hmi\":\"$TH\",\"token_eth\":\"$TE\""
mkcfg "$TMP/s2" $P2 ",\"token\":\"$TC\",\"trust_loopback\":true"
mkcfg "$TMP/s3" $P3 ",\"token_cloud\":\"same-token-0123456789\",\"token_hmi\":\"same-token-0123456789\""
start "$TMP/s1"; S1=$LASTPID
start "$TMP/s2"; S2=$LASTPID
start "$TMP/s3"; S3=$LASTPID
wait_up $P1 || echo "server 1 did not start: $(cat "$TMP/s1/err")"
wait_up $P2 || echo "server 2 did not start: $(cat "$TMP/s2/err")"
sleep 1.5      # let a few engine ticks run
U=http://127.0.0.1:$P1
V=http://127.0.0.1:$P2
HC="X-Auth-Token: $TC"; HH="X-Auth-Token: $TH"; HE="X-Auth-Token: $TE"
J="Content-Type: application/json"

# --- health ------------------------------------------------------------------
expect "health open (no token)"          200 $U/api/health
chk    "health has the contract keys"    "all(k in d for k in ('ok','version','uptime_s','tick_age_ms','boot_count','clock_ok','settings_version'))"
chk    "health: engine ticking (tick_age_ms < 1500, ok)" "d['ok'] is True and d['tick_age_ms'] < 1500 and d['ticks'] >= 1"
chk    "health version is a string (update.sh needs it)" "isinstance(d['version'], str) and d['version']"
expect "POST health -> 405"              405 -X POST $U/api/health
chk    "405 body has error + msg"        "d['ok'] is False and d['error']=='method_not_allowed' and 'msg' in d"

# --- auth and source ---------------------------------------------------------
expect "status without token -> 401"     401 $U/api/status
chk    "401 body: ok false, error unauthorized, msg" "d['ok'] is False and d['error']=='unauthorized' and d['msg']"
expect "status wrong token -> 401"       401 -H "X-Auth-Token: nope" $U/api/status
expect "wrong token on trusted loopback still 401" 401 -H "X-Auth-Token: nope" $V/api/status
expect "cloud token -> 200"              200 -H "$HC" $U/api/status
expect "hmi token -> 200"                200 -H "$HH" $U/api/status
expect "eth token -> 200"                200 -H "$HE" $U/api/status
expect "token of server 1 is wrong on server 2 (only cloud token there)" 401 -H "$HH" $V/api/status
expect "trust_loopback: no token -> 200" 200 $V/api/status
expect "old single key http.token works as cloud token" 200 -H "$HC" $V/api/status
expect "unknown path 404 (before auth)" 404 $U/api/nothing
chk    "404 body"                        "d['error']=='not_found'"
expect "duplicate tokens: HTTP refuses to run (port closed)" 000 --max-time 2 http://127.0.0.1:$P3/api/health
kill -0 $S3 2>/dev/null && ok "duplicate tokens: the control loop keeps running" || bad "duplicate tokens" "daemon died"
sleep 1
grep -rq HTTP_AUTH_FAIL "$TMP/s3/data" && ok "duplicate tokens: HTTP_AUTH_FAIL in the event log" || bad "event log" "no HTTP_AUTH_FAIL"

# --- state / status ----------------------------------------------------------
expect "GET /api/state"                  200 -H "$HC" $U/api/state
chk    "state has engine keys + contract D keys already available (buzzer, alarm_relay since 5b, power since 5c, feeders since manual-feeder revision)" "all(k in d for k in ('mode','outputs','phase','alarms','ts','settings_version','target_c','buzzer','alarm_relay','power','feeders'))"
cp "$TMP/body" "$TMP/state.json"
expect "GET /api/status (alias)"         200 -H "$HC" $U/api/status
python3 - "$TMP/state.json" "$TMP/body" <<'PY' && ok "state and status have the same keys" || bad "state vs status" "keys differ"
import json, sys
a = json.load(open(sys.argv[1])); b = json.load(open(sys.argv[2]))
sys.exit(0 if set(a) == set(b) else 1)
PY
expect "POST state -> 405"               405 -H "$HC" -X POST $U/api/state

# --- commands: contract C ----------------------------------------------------
expect "cmd set_fan_mode MANUAL_ON -> 202" 202 -H "$HC" -H "$J" -d '{"id":"C1","cmd":"set_fan_mode","channel":"fan1","value":"MANUAL_ON","duration_s":120}' $U/api/command
chk    "202 body: queued, id, source ONLINE_WEB" "d['ok'] and d['id']=='C1' and d['state']=='queued' and d['source']=='ONLINE_WEB'"
poll_state $U/api/command/C1 applied "$HC" && ok "GET /api/command/C1 becomes applied" || bad "command poll" "$(cat "$TMP/body")"
chk    "applied_at is an epoch number"   "isinstance(d['applied_at'], int) and d['applied_at'] > 1500000000"
expect "status after the tick: manual, fan1 ON" 200 -H "$HC" $U/api/status
chk    "mode manual, fan1 true"          "d['mode']=='manual' and d['outputs']['fans'][0] is True and d['mode_source']=='ONLINE_WEB'"
expect "body source field is ignored"    202 -H "$HC" -H "$J" -d '{"id":"C2","cmd":"set_fan_mode","channel":"fan2","value":"MANUAL_ON","source":"UART_HMI"}' $U/api/command
chk    "still ONLINE_WEB"                "d['source']=='ONLINE_WEB'"
expect "no id given: daemon makes one"   202 -H "$HC" -H "$J" -d '{"cmd":"set_fan_mode","channel":"fan3","value":"MANUAL_ON"}' $U/api/command
GEN=$(jval "d['id']")
poll_state $U/api/command/$GEN applied "$HC" && ok "generated id $GEN can be polled" || bad "generated id poll" "$(cat "$TMP/body")"
# duplicate id: never executed twice
expect "same id again (different body) -> 202 duplicate" 202 -H "$HC" -H "$J" -d '{"id":"C1","cmd":"set_fan_mode","channel":"fan1","value":"MANUAL_OFF"}' $U/api/command
chk    "duplicate:true and state applied" "d['duplicate'] is True and d['state']=='applied'"
sleep 1.3
expect "fan1 still ON: the duplicate did not run" 200 -H "$HC" $U/api/status
chk    "fan1 true"                       "d['outputs']['fans'][0] is True"
# back to AUTO for one fan
expect "set_fan_mode AUTO for fan1"      202 -H "$HC" -H "$J" -d '{"id":"C5","cmd":"set_fan_mode","channel":"fan1","value":"AUTO"}' $U/api/command
poll_state $U/api/command/C5 applied "$HC" && ok "AUTO command applied" || bad "AUTO" "$(cat "$TMP/body")"
expect "fan2 and fan3 are still held"   200 -H "$HC" $U/api/status
chk    "mode still manual, 2 overrides left" "d['mode']=='manual' and d['overrides']==2"
expect "AUTO for fan2"                   202 -H "$HC" -H "$J" -d '{"id":"C6","cmd":"set_fan_mode","channel":"fan2","value":"AUTO"}' $U/api/command
expect "AUTO for fan3"                   202 -H "$HC" -H "$J" -d '{"id":"C7","cmd":"set_fan_mode","channel":"fan3","value":"AUTO"}' $U/api/command
poll_state $U/api/command/C7 applied "$HC" || true
sleep 1.3
expect "last override cleared: mode AUTO again" 200 -H "$HC" $U/api/status
chk    "mode auto, 0 overrides"          "d['mode']=='auto' and d['overrides']==0"
# lights
expect "set_light_mode ON"               202 -H "$HC" -H "$J" -d '{"id":"L1","cmd":"set_light_mode","value":"ON"}' $U/api/command
poll_state $U/api/command/L1 applied "$HC" && ok "light command applied" || bad "light" "$(cat "$TMP/body")"
expect "status: light on"                200 -H "$HC" $U/api/status
chk    "light true"                      "d['outputs']['light'] is True"
expect "set_light_mode AUTO"             202 -H "$HC" -H "$J" -d '{"id":"L2","cmd":"set_light_mode","value":"AUTO"}' $U/api/command
sleep 1.3
# precedence: local (HMI / Ethernet token) beats cloud
expect "ETH token command -> source ETH_CTRL" 202 -H "$HE" -H "$J" -d '{"id":"E1","cmd":"set_fan_mode","channel":"fan4","value":"MANUAL_OFF"}' $U/api/command
chk    "source ETH_CTRL"                 "d['source']=='ETH_CTRL'"
poll_state $U/api/command/E1 applied "$HE" || true
expect "cloud command while local holds -> 409" 409 -H "$HC" -H "$J" -d '{"id":"E2","cmd":"set_fan_mode","channel":"fan4","value":"MANUAL_ON"}' $U/api/command
chk    "409 body: rejected_precedence, state rejected" "d['error']=='rejected_precedence' and d['state']=='rejected' and d['id']=='E2'"
expect "the rejected id can be polled"   200 -H "$HC" $U/api/command/E2
chk    "state rejected + msg"            "d['state']=='rejected' and d['msg']"
expect "HMI token (same rank) may replace" 202 -H "$HH" -H "$J" -d '{"id":"E3","cmd":"set_fan_mode","channel":"fan4","value":"MANUAL_ON"}' $U/api/command
chk    "source UART_HMI"                 "d['source']=='UART_HMI'"
expect "HMI clears fan4"                 202 -H "$HH" -H "$J" -d '{"id":"E4","cmd":"set_fan_mode","channel":"fan4","value":"AUTO"}' $U/api/command
sleep 1.3
# trusted loopback caller
expect "loopback no token -> LOCAL_AUTO" 202 -H "$J" -d '{"id":"T1","cmd":"set_light_mode","value":"OFF"}' $V/api/command
chk    "source LOCAL_AUTO"               "d['source']=='LOCAL_AUTO'"
expect "no token, no trust -> 401"       401 -H "$J" -d '{"cmd":"set_light_mode","value":"ON"}' $U/api/command
# ack
expect "POST /api/ack all"               202 -H "$HC" -H "$J" -d '{"alarm":"all"}' $U/api/ack
chk    "ack queued"                      "d['ok'] and d['state']=='queued'"
expect "ack with mute_min 10"            202 -H "$HC" -H "$J" -d '{"alarm":"all","mute_min":10}' $U/api/ack
chk    "mute requested (Fix 5g-1)"       "d['mute']=='requested' and d['state']=='queued'"
expect "ack with mute_min 2000 -> 400"   400 -H "$HC" -H "$J" -d '{"alarm":"all","mute_min":2000}' $U/api/ack
expect "ack with mute_min 1.5 -> 400"    400 -H "$HC" -H "$J" -d '{"alarm":"all","mute_min":1.5}' $U/api/ack
expect "ack with mute_min -1 -> 400"     400 -H "$HC" -H "$J" -d '{"alarm":"all","mute_min":-1}' $U/api/ack
# mute_alarm (Fix 5g-1)
expect "mute_alarm without value"        202 -H "$HC" -H "$J" -d '{"cmd":"mute_alarm"}' $U/api/command
chk    "mute_alarm queued"               "d['ok'] and d['state']=='queued'"
expect "mute_alarm value 5 (number)"     202 -H "$HC" -H "$J" -d '{"cmd":"mute_alarm","value":5}' $U/api/command
expect "mute_alarm value \"5\" (text)"   202 -H "$HC" -H "$J" -d '{"cmd":"mute_alarm","value":"5"}' $U/api/command
expect "mute_alarm value 1440"           202 -H "$HC" -H "$J" -d '{"cmd":"mute_alarm","value":1440}' $U/api/command
expect "mute_alarm value 1441 -> 400"    400 -H "$HC" -H "$J" -d '{"cmd":"mute_alarm","value":1441}' $U/api/command
chk    "invalid_command"                 "d['error']=='invalid_command'"
expect "mute_alarm value -1 -> 400"      400 -H "$HC" -H "$J" -d '{"cmd":"mute_alarm","value":-1}' $U/api/command
expect "mute_alarm value 2.5 -> 400"     400 -H "$HC" -H "$J" -d '{"cmd":"mute_alarm","value":2.5}' $U/api/command
expect "mute_alarm value abc -> 400"     400 -H "$HC" -H "$J" -d '{"cmd":"mute_alarm","value":"abc"}' $U/api/command
# per-alarm ack (Fix 5g-5): a known id is accepted; with that alarm not active it is REFUSED by the engine (reported, never kept waiting)
expect "ack of one known alarm id"       202 -H "$HC" -H "$J" -d '{"id":"AK1","alarm":"sensor_lost"}' $U/api/ack
chk    "ack one alarm queued"            "d['ok'] and d['state']=='queued'"
sleep 1.5
expect "ack one alarm, not active: poll" 200 -H "$HC" $U/api/command/AK1
chk    "refused: rejected"               "d['state']=='rejected'"
expect "ack unknown alarm id -> 400"     400 -H "$HC" -H "$J" -d '{"alarm":"no_such_alarm"}' $U/api/ack
chk    "invalid_command"                 "d['error']=='invalid_command' and 'alarms[]' in d['msg']"
expect "ack_alarm value = alarm id"      202 -H "$HC" -H "$J" -d '{"id":"AK2","cmd":"ack_alarm","value":"grid_fail"}' $U/api/command
expect "ack_alarm value unknown -> 400"  400 -H "$HC" -H "$J" -d '{"cmd":"ack_alarm","value":"nope"}' $U/api/command
chk    "invalid_command (cmd)"           "d['error']=='invalid_command'"
expect "ack alarm id + mute_min"         202 -H "$HC" -H "$J" -d '{"alarm":"sensor_lost","mute_min":5}' $U/api/ack
expect "ack alarm id wrong type -> 400"  400 -H "$HC" -H "$J" -d '{"alarm":5}' $U/api/ack
expect "state: contract-D keys of 5g-5"  200 -H "$HC" $U/api/state
chk    "alarms is the contract-D list"   "isinstance(d['alarms'], list)"
chk    "old alarms object is alarm_summary" "set(d['alarm_summary'])=={'active','unacked','mask'}"
chk    "clock{ok,synced,source,offset_s}" "set(d['clock'])=={'ok','synced','source','offset_s'} and d['clock']['source'] in ('system','rtc','unsynced')"
chk    "board{...} keys"                 "set(d['board'])=={'device_id','firmware','daemon','agent','uptime_s','free_mem_kb','boot_count'} and d['board']['daemon']=='0.1.0' and d['board']['agent'] is None"
chk    "five manual feeder controls exposed at boot" "d['feeders']['enabled'] and len(d['feeders']['items'])==5 and all(not x['on'] for x in d['feeders']['items'])"
expect "state: contract-D shape of 5g-6" 200 -H "$HC" $U/api/state
chk    "fans[16]{id,installed,role,mode,desired,commanded,next_change_s,manual_until}" "len(d['fans'])==16 and [f['id'] for f in d['fans']]==list(range(1,17)) and all(set(f)=={'id','installed','role','mode','desired','commanded','next_change_s','manual_until'} for f in d['fans']) and all(f['role'] in ('CYCLE','TEMP') and f['mode'] in ('AUTO','MANUAL_ON','MANUAL_OFF') for f in d['fans'])"
chk    "not-installed fans: off, no timer"  "all((not f['desired'] and not f['commanded'] and f['next_change_s'] is None) for f in d['fans'] if not f['installed'])"
chk    "phase is NORMAL|CRITICAL|FALLBACK"  "d['phase'] in ('NORMAL','CRITICAL','FALLBACK')"
chk    "stage is a number, cmd_source is a string" "isinstance(d['stage'],int) and isinstance(d['cmd_source'],str)"
chk    "ts_ist is IST: UTC + 5:30"          "__import__('datetime').datetime.strptime(d['ts_ist'],'%Y-%m-%d %H:%M:%S') - __import__('datetime').datetime.utcfromtimestamp(d['ts']) == __import__('datetime').timedelta(hours=5,minutes=30)"
chk    "pad{on,reason}, heater{on}, lights{on,mode}" "set(d['pad'])=={'on','reason'} and set(d['heater'])=={'on'} and set(d['lights'])=={'on','mode'} and d['lights']['mode'] in ('AUTO','MANUAL')"
chk    "sensor{temp,rh,valid,age_s,sensors[]}" "set(d['sensor'])=={'temp','rh','valid','age_s','sensors'} and all(set(x)=={'name','temp','rh','valid'} for x in d['sensor']['sensors'])"
chk    "net{...} keys, all null (no network layer in the daemon)" "d['net']=={'eth0':None,'ip':None,'gw':None,'dhcp':None,'internet':None,'cloud_ok':None}"
chk    "buzzer{on,muted,muted_until}"       "set(d['buzzer'])=={'on','muted','muted_until'}"
chk    "older keys still there"             "all(k in d for k in ('outputs','sensors','control','masks','alarm_summary','eff_target_dC'))"
expect "ack_alarm as a command"          202 -H "$HC" -H "$J" -d '{"cmd":"ack_alarm","value":"all"}' $U/api/command
expect "GET ack -> 405"                  405 -H "$HC" $U/api/ack
# MASTER FIX default mode is amf: engine stop is not a board command.
expect "gen_stop -> 409 not_applicable_amf" 409 -H "$HC" -H "$J" -d '{"cmd":"gen_stop"}' $U/api/command
chk    "409 body explains AMF ownership" "d['error']=='not_applicable_amf' and 'AMF' in d['msg']"
# sync_clock (Fix 5g-2). In --sim the host clock is never changed: accepted, then reported as rejected with a message.
expect "sync_clock number"               202 -H "$HC" -H "$J" -d '{"id":"S1","cmd":"sync_clock","value":1900000000}' $U/api/command
chk    "sync_clock queued"               "d['ok'] and d['state']=='queued'"
sleep 1.5
expect "sync_clock in sim: poll"         200 -H "$HC" $U/api/command/S1
chk    "sim: not applied, says why"      "d['state']=='rejected' and 'events' in d['msg']"
expect "sync_clock numeric text"         202 -H "$HC" -H "$J" -d '{"cmd":"sync_clock","value":"1900000000"}' $U/api/command
expect "sync_clock no value -> 400"      400 -H "$HC" -H "$J" -d '{"cmd":"sync_clock"}' $U/api/command
chk    "invalid_command"                 "d['error']=='invalid_command'"
expect "sync_clock 1000 -> 400"          400 -H "$HC" -H "$J" -d '{"cmd":"sync_clock","value":1000}' $U/api/command
expect "sync_clock 2025-01-01 minus 1 -> 400" 400 -H "$HC" -H "$J" -d '{"cmd":"sync_clock","value":1735689599}' $U/api/command
expect "sync_clock year 2100 -> 400"     400 -H "$HC" -H "$J" -d '{"cmd":"sync_clock","value":4102444800}' $U/api/command
expect "sync_clock fraction -> 400"      400 -H "$HC" -H "$J" -d '{"cmd":"sync_clock","value":1900000000.5}' $U/api/command
expect "sync_clock text -> 400"          400 -H "$HC" -H "$J" -d '{"cmd":"sync_clock","value":"now"}' $U/api/command
expect "sync_clock true -> 400"          400 -H "$HC" -H "$J" -d '{"cmd":"sync_clock","value":true}' $U/api/command
expect "sync_clock unauthenticated -> 401" 401 -H "$J" -d '{"cmd":"sync_clock","value":1900000000}' $U/api/command
# Five independent manual feeder outputs; no schedule, sensors or automatic sequence.
expect "main feeder ON"                  202 -H "$HC" -H "$J" -d '{"id":"F1","cmd":"set_feeder","channel":"main_feeder","value":"ON"}' $U/api/command
poll_state $U/api/command/F1 applied "$HC" && ok "main feeder ON applied" || bad "main feeder poll" "$(cat "$TMP/body")"
expect "status: main feeder ON"          200 -H "$HC" $U/api/status
chk    "main feeder latched ON"          "next(x for x in d['feeders']['items'] if x['id']=='main_feeder')['on'] is True"
expect "feeder line 4 OFF"               202 -H "$HC" -H "$J" -d '{"id":"F2","cmd":"set_feeder","channel":"feed_line4","value":"OFF"}' $U/api/command
poll_state $U/api/command/F2 applied "$HC" && ok "feeder line 4 OFF applied" || bad "feeder line 4 poll" "$(cat "$TMP/body")"
expect "unknown feeder channel -> 400"   400 -H "$HC" -H "$J" -d '{"cmd":"set_feeder","channel":"feed_line5","value":"ON"}' $U/api/command
expect "bad feeder state -> 400"         400 -H "$HC" -H "$J" -d '{"cmd":"set_feeder","channel":"main_feeder","value":"AUTO"}' $U/api/command
expect "legacy feed_start rejected"      400 -H "$HC" -H "$J" -d '{"cmd":"feed_start"}' $U/api/command
expect "feeder command from HMI token"   202 -H "$HH" -H "$J" -d '{"cmd":"set_feeder","channel":"feed_line1","value":"ON"}' $U/api/command
expect "feeder command unauthenticated"  401 -H "$J" -d '{"cmd":"set_feeder","channel":"feed_line1","value":"OFF"}' $U/api/command

# gen_start (generator TEST RUN) and reset_power (Fix 5g-4). The sim io map has the 5 ATS channels, the ATS is in GRID.
expect "gen_start 10 s"                  202 -H "$HC" -H "$J" -d '{"id":"G1","cmd":"gen_start","duration_s":10}' $U/api/command
chk    "gen_start queued"                "d['ok'] and d['state']=='queued'"
poll_state $U/api/command/G1 applied "$HC" && ok "gen_start applied" || bad "gen_start poll" "$(cat "$TMP/body")"
expect "status: test run active"         200 -H "$HC" $U/api/status
chk    "power.gen_start true, time left 1..10, still GRID, EB closed, GEN open" "d['power']['gen_start'] is True and 0 < d['power']['gen_test_left_s'] <= 10 and d['power']['state']=='GRID' and d['power']['eb_closed'] is True and d['power']['gen_closed'] is False"
expect "gen_start 2 s replaces the first" 202 -H "$HC" -H "$J" -d '{"id":"G2","cmd":"gen_start","duration_s":2}' $U/api/command
sleep 5
expect "status: test run over"           200 -H "$HC" $U/api/status
chk    "run request dropped by itself, time left 0, EB still closed" "d['power']['gen_start'] is False and d['power']['gen_test_left_s']==0 and d['power']['eb_closed'] is True and d['power']['gen_closed'] is False"
expect "events: POWER_GEN_TEST logged"   200 -H "$HC" "$U/api/events?since=0&max=200"
chk    "POWER_GEN_TEST and POWER_GEN_STOP present" "any(e['code']=='POWER_GEN_TEST' for e in d['events']) and any(e['code']=='POWER_GEN_STOP' for e in d['events'])"
expect "gen_start without duration"      202 -H "$HC" -H "$J" -d '{"cmd":"gen_start"}' $U/api/command
expect "gen_start duration_s -5 -> 400"  400 -H "$HC" -H "$J" -d '{"cmd":"gen_start","duration_s":-5}' $U/api/command
expect "gen_start hold:true -> 400"      400 -H "$HC" -H "$J" -d '{"cmd":"gen_start","hold":true}' $U/api/command
expect "gen_start from the HMI token"    202 -H "$HH" -H "$J" -d '{"cmd":"gen_start","duration_s":1}' $U/api/command
expect "gen_start unauthenticated -> 401" 401 -H "$J" -d '{"cmd":"gen_start"}' $U/api/command
expect "reset_power on a healthy ATS"    202 -H "$HC" -H "$J" -d '{"id":"R1","cmd":"reset_power"}' $U/api/command
sleep 1.5
expect "reset_power poll"                200 -H "$HC" $U/api/command/R1
chk    "refused: nothing to reset"       "d['state']=='rejected'"
expect "reset_power unauthenticated -> 401" 401 -H "$J" -d '{"cmd":"reset_power"}' $U/api/command
# bad commands
expect "unknown cmd -> 400"              400 -H "$HC" -H "$J" -d '{"cmd":"bogus"}' $U/api/command
chk    "unknown_command"                 "d['error']=='unknown_command'"
expect "old stub name set_output -> 400" 400 -H "$HC" -H "$J" -d '{"cmd":"set_output","channel":"fan1","value":true}' $U/api/command
expect "fan17 -> 400"                    400 -H "$HC" -H "$J" -d '{"cmd":"set_fan_mode","channel":"fan17","value":"AUTO"}' $U/api/command
expect "fan0 -> 400"                     400 -H "$HC" -H "$J" -d '{"cmd":"set_fan_mode","channel":"fan0","value":"AUTO"}' $U/api/command
expect "fan9 above fan_count (4) -> 400" 400 -H "$HC" -H "$J" -d '{"cmd":"set_fan_mode","channel":"fan9","value":"AUTO"}' $U/api/command
chk    "engine says invalid_command"     "d['error']=='invalid_command'"
expect "bad channel text -> 400"         400 -H "$HC" -H "$J" -d '{"cmd":"set_fan_mode","channel":"pad","value":"AUTO"}' $U/api/command
expect "bad value text -> 400"           400 -H "$HC" -H "$J" -d '{"cmd":"set_fan_mode","channel":"fan1","value":"ON"}' $U/api/command
expect "value of wrong type -> 400"      400 -H "$HC" -H "$J" -d '{"cmd":"set_fan_mode","channel":"fan1","value":[1]}' $U/api/command
expect "hold:true -> 400"                400 -H "$HC" -H "$J" -d '{"cmd":"set_fan_mode","channel":"fan1","value":"MANUAL_ON","hold":true}' $U/api/command
chk    "hold_not_supported"              "d['error']=='hold_not_supported'"
expect "negative duration_s -> 400"      400 -H "$HC" -H "$J" -d '{"cmd":"set_fan_mode","channel":"fan1","value":"MANUAL_ON","duration_s":-5}' $U/api/command
expect "bad id characters -> 400"        400 -H "$HC" -H "$J" -d '{"id":"a b","cmd":"set_light_mode","value":"AUTO"}' $U/api/command
expect "cmd missing -> 400"              400 -H "$HC" -H "$J" -d '{"channel":"fan1"}' $U/api/command
has    "clear message"                   'missing required field: cmd'
expect "bad JSON -> 400"                 400 -H "$HC" -H "$J" -d '{"cmd":' $U/api/command
chk    "invalid_json"                    "d['error']=='invalid_json'"
expect "not an object -> 400"            400 -H "$HC" -H "$J" -d '[1,2]' $U/api/command
expect "empty body -> 400"               400 -H "$HC" -X POST $U/api/command
expect "GET /api/command -> 405"         405 -H "$HC" $U/api/command
expect "unknown command id -> 404"       404 -H "$HC" $U/api/command/nothing-here
chk    "unknown_id"                      "d['error']=='unknown_id'"
expect "bad command id in path -> 400"   400 -H "$HC" "$U/api/command/bad%21"
expect "POST /api/command/x -> 405"      405 -H "$HC" -X POST $U/api/command/C1
expect "command poll needs a token"      401 $U/api/command/C1
# queue full: 17+ commands inside one tick
python3 - $P1 "$TE" > "$TMP/flood" <<'PY'
import http.client, sys, json
port, tok = int(sys.argv[1]), sys.argv[2]
codes = []
for i in range(40):
    c = http.client.HTTPConnection("127.0.0.1", port, timeout=5)
    c.request("POST", "/api/command", json.dumps({"id": "F%d" % i, "cmd": "set_light_mode", "value": "ON"}), {"X-Auth-Token": tok})
    r = c.getresponse(); r.read(); codes.append((r.status, r.getheader("Retry-After")))
    c.close()
print(sum(1 for s, _ in codes if s == 503), sum(1 for s, _ in codes if s == 202), all(h == "1" for s, h in codes if s == 503))
PY
set -- $(cat "$TMP/flood")
[ "$1" -ge 1 ] && [ "$3" = True ] && ok "queue full -> 503 with Retry-After: 1 ($1 refused, $2 queued)" || bad "queue full" "$(cat "$TMP/flood")"
sleep 1.5
expect "engine recovers after the flood" 202 -H "$HE" -H "$J" -d '{"id":"F-end","cmd":"set_light_mode","value":"AUTO"}' $U/api/command

# --- settings ----------------------------------------------------------------
expect "settings GET"                    200 -H "$HC" $U/api/settings
chk    "settings carry version and the per-fan block" "'version' in d and len(d['fans'])>=1 and 'light_prog' in d"
BEFORE=$(jval "d['critical_c']")
VER=$(jval "d['version']")
expect "PUT without base_version -> 422" 422 -H "$HC" -H "$J" -X PUT -d '{"target_c":26.5}' $U/api/settings
chk    "base_version_required + current version" "d['error']=='base_version_required' and d['version']==$VER and d['msg']"
expect "PUT with base_version"           200 -H "$HC" -H "$J" -X PUT -d "{\"base_version\":$VER,\"target_c\":26.5}" $U/api/settings
chk    "200 body: ok, version+1, applied_at, clamped" "d['ok'] and d['version']==$VER+1 and d['applied_at']>1500000000 and d['clamped']==[]"
expect "settings reflect the PUT"        200 -H "$HC" $U/api/settings
chk    "target 26.5, version +1, others untouched" "d['target_c']==26.5 and d['version']==$VER+1 and d['critical_c']==$BEFORE"
VER=$((VER+1))
expect "PUT with the stale base -> 409"  409 -H "$HC" -H "$J" -X PUT -d "{\"base_version\":$((VER-1)),\"target_c\":27.0}" $U/api/settings
chk    "stale_version names the current one" "d['error']=='stale_version' and d['version']==$VER"
expect "PUT clamps and reports"          200 -H "$HC" -H "$J" -X PUT -d "{\"base_version\":$VER,\"manual_max_s\":99999999}" $U/api/settings
chk    "clamped lists manual_max_s"      "'manual_max_s' in d['clamped'] and d['version']==$VER+1"
VER=$((VER+1))
expect "PUT invalid (target above critical) -> 422" 422 -H "$HC" -H "$J" -X PUT -d "{\"base_version\":$VER,\"target_c\":30,\"critical_c\":25}" $U/api/settings
chk    "invalid_settings"                "d['error']=='invalid_settings' and d['msg']"
expect "after the refusal nothing changed" 200 -H "$HC" $U/api/settings
chk    "version and target unchanged"    "d['version']==$VER and d['target_c']==26.5"
expect "PUT bad JSON -> 400"             400 -H "$HC" -H "$J" -X PUT -d '{target' $U/api/settings
expect "PUT with legacy name 'version' as the base" 200 -H "$HC" -H "$J" -X PUT -d "{\"version\":$VER,\"target_c\":26.0}" $U/api/settings
VER=$((VER+1))
expect "PUT by the HMI token"            200 -H "$HH" -H "$J" -X PUT -d "{\"base_version\":$VER,\"target_c\":25.5}" $U/api/settings
VER=$((VER+1))
expect "PUT by ETH token with spoofed source -> 200" 200 -H "$HE" -H "$J" -X PUT -d "{\"base_version\":$VER,\"target_c\":25.0,\"source\":\"UART_HMI\"}" $U/api/settings
expect "DELETE settings -> 405"          405 -H "$HC" -X DELETE $U/api/settings
expect "settings without token -> 401"   401 $U/api/settings

# --- events ------------------------------------------------------------------
expect "events default"                  200 -H "$HC" "$U/api/events"
chk    "events keys: ok epoch oldest_seq last_seq events" "d['ok'] and d['epoch']==1 and d['oldest_seq']==1 and d['last_seq']>=5 and len(d['events'])>=5"
chk    "every event has seq ts kind"     "all(set(('seq','ts','kind')) <= set(e) for e in d['events']) and all(e['ts']>1500000000 for e in d['events'])"
chk    "seq ascending, last_seq >= max seq" "[e['seq'] for e in d['events']]==sorted(e['seq'] for e in d['events']) and d['last_seq']>=d['events'][-1]['seq']"
chk    "kinds are from the contract list" "all(e['kind'] in ('telemetry','alarm','power','feed','config','command','boot','health') for e in d['events'])"
chk    "boot, config and command kinds all appear" "{'boot','config','command'} <= {e['kind'] for e in d['events']}"
expect "events since=2 max=2"            200 -H "$HC" "$U/api/events?since=2&max=2"
chk    "starts at seq 3, at most 2"      "len(d['events'])==2 and d['events'][0]['seq']==3"
expect "events max=100000 is capped (200)" 200 -H "$HC" "$U/api/events?max=100000"
chk    "at most 200 events"              "d['ok'] and 5 <= len(d['events']) <= 200"
expect "events since beyond the end"     200 -H "$HC" "$U/api/events?since=999999"
chk    "empty list, last_seq still there" "d['events']==[] and d['last_seq']<999999"
expect "events bad max"                  400 -H "$HC" "$U/api/events?max=abc"
chk    "bad_query"                       "d['error']=='bad_query'"
expect "events max=0"                    400 -H "$HC" "$U/api/events?max=0"
expect "events negative since"           400 -H "$HC" "$U/api/events?since=-1"
expect "events need a token"             401 "$U/api/events"
expect "events: POST -> 405"             405 -H "$HC" -X POST "$U/api/events"
expect "all events, to look for the PUT sources" 200 -H "$HC" "$U/api/events?max=200"
chk    "settings PUT by cloud logged as ONLINE_WEB (source 1)" "any(e['code']=='SETTINGS_PUT' and 'source 1' in e['text'] for e in d['events'])"
chk    "settings PUT by HMI logged as UART_HMI (source 2)" "any(e['code']=='SETTINGS_PUT' and 'source 2' in e['text'] for e in d['events'])"
chk    "settings PUT by ETH logged as ETH_CTRL (source 3), caller source ignored" "[e for e in d['events'] if e['code']=='SETTINGS_PUT'][-1]['text'].endswith('source 3')"

# --- routing / methods -------------------------------------------------------
expect "DELETE status 405"               405 -H "$HC" -X DELETE $U/api/status
expect "POST status 405"                 405 -H "$HC" -X POST $U/api/status

# --- limits ------------------------------------------------------------------
python3 -c "print('{\"cmd\":\"x\",\"reason\":\"' + 'a'*20000 + '\"}')" > "$TMP/big.json"
expect "oversize body -> 413"            413 -H "$HC" -H "$J" -H 'Expect:' --data-binary @"$TMP/big.json" $U/api/command
chk    "body_too_large"                  "d['error']=='body_too_large'"
# A complete settings document has the same strict request-size guard.
python3 -c "print('{\"base_version\":1,\"notes\":\"' + 'b'*20000 + '\"}')" > "$TMP/big-settings.json"
expect "oversize settings document -> 413" 413 -H "$HC" -H "$J" -H 'Expect:' --data-binary @"$TMP/big-settings.json" $U/api/settings
chk    "settings body_too_large"          "d['error']=='body_too_large'"
BIGH=$(python3 -c "print('a'*5000)")
expect "oversize header -> 431"          431 -H "$HC" -H "X-Big: $BIGH" $U/api/status
expect "chunked rejected -> 400"         400 -H "$HC" -H "$J" -H 'Transfer-Encoding: chunked' -d '{"cmd":"x"}' $U/api/command

# --- 20 rapid / 20 concurrent --------------------------------------------------
bad_n=0; i=0
while [ $i -lt 20 ]; do g=$(code -H "$HC" $U/api/status); [ "$g" = 200 ] || bad_n=$((bad_n+1)); i=$((i+1)); done
[ $bad_n -eq 0 ] && ok "20 rapid requests all 200" || bad "20 rapid requests" "$bad_n failed"
i=0; : > "$TMP/conc"
while [ $i -lt 20 ]; do
    ( g=$(curl -s -o /dev/null -w '%{http_code}' --max-time 8 -H "$HC" $U/api/status); echo $g >> "$TMP/conc" ) &
    i=$((i+1))
done
wait $! 2>/dev/null; sleep 1.5
bad_n=$(grep -vc '^200$\|^503$' "$TMP/conc")
[ "$bad_n" = 0 ] && [ "$(wc -l < "$TMP/conc")" -eq 20 ] && ok "20 concurrent: only 200/503, none lost" || bad "20 concurrent" "$(sort "$TMP/conc" | uniq -c | tr '\n' ' ')"

# --- stalled clients -----------------------------------------------------------
python3 "$DIR/stall.py" $P1 4 7 > "$TMP/stallA" &
SA=$!; sleep 0.5
bad_n=0; i=0
while [ $i -lt 10 ]; do g=$(code -H "$HC" $U/api/status); [ "$g" = 200 ] || bad_n=$((bad_n+1)); i=$((i+1)); done
[ $bad_n -eq 0 ] && ok "4 stalled clients: 10 requests still served" || bad "stall serve" "$bad_n failed"
wait $SA
n=$(grep -c 'closed_after=[45]\.' "$TMP/stallA")
[ "$n" -eq 4 ] && ok "stalled clients dropped at ~5 s" || bad "stall drop" "$(tr '\n' ' ' < "$TMP/stallA")"
python3 "$DIR/stall.py" $P1 8 7 > "$TMP/stallB" &
SB=$!; sleep 1.0  # allow the event loop to accept all eight partial requests
g=$(code -H "$HC" $U/api/status)
[ "$g" = 503 ] && ok "8 stalled fill the table: 9th client gets 503 (not a hang)" || bad "table full" "got $g"
chk    "503 body: too_many_clients"      "d['error']=='too_many_clients'"
wait $SB
sleep 0.3
expect "service recovers after the drop" 200 -H "$HC" $U/api/status

# --- the control loop was not disturbed by any of this -------------------------
curl -s --max-time 3 $U/api/health > "$TMP/body"
chk    "engine loop: no late tick, lag max < 200 ms after all the stress" "d['late_ticks']==0 and d['loop_lag_max_ms']<200 and d['unhealthy_ticks']==0"
curl -s --max-time 3 -H "$HC" "$U/api/events?max=200" > "$TMP/body"
chk    "no TICK_LATE event"              "not any(e['code']=='TICK_LATE' for e in d['events'])"

# --- epoch: restart keeps it, a wiped log changes it ---------------------------
mkcfg "$TMP/s4" $P4 ",\"token\":\"$TC\""
start "$TMP/s4"; S4=$LASTPID
wait_up $P4; sleep 1.2
curl -s --max-time 3 -H "$HC" "http://127.0.0.1:$P4/api/events" > "$TMP/body"
chk    "fresh data dir: epoch 1"         "d['epoch']==1"
L1=$(jval "d['last_seq']")
stop_wait $S4
start "$TMP/s4"; S4=$LASTPID
wait_up $P4; sleep 1.2
curl -s --max-time 3 -H "$HC" "http://127.0.0.1:$P4/api/events" > "$TMP/body"
chk    "after a restart: epoch still 1, seq continues" "d['epoch']==1 and d['last_seq']>$L1 and d['oldest_seq']==1"
stop_wait $S4
rm -f "$TMP"/s4/data/events* "$TMP"/s4/data/*.sqlite* 2>/dev/null
start "$TMP/s4"; S4=$LASTPID
wait_up $P4; sleep 1.2
curl -s --max-time 3 -H "$HC" "http://127.0.0.1:$P4/api/events" > "$TMP/body"
chk    "log wiped: epoch changes to 2 and seq starts again" "d['epoch']==2 and d['oldest_seq']<=2 and d['last_seq']<$L1+20"
stop_wait $S4

# --- Fix 5f: 16 fans through the whole HTTP path (27-channel sim map) ----------
P5=${P5:-18084}
mkcfg "$TMP/s5" $P5 ",\"token\":\"$TC\""
start "$TMP/s5"; S5=$LASTPID
wait_up $P5; sleep 1.2
W=http://127.0.0.1:$P5
expect "16f: state with the default 4 fans" 200 -H "$HC" $W/api/state
chk    "16f: 4 fans at start" "len(d['outputs']['fans'])==4"
expect "16f: settings, to get the version" 200 -H "$HC" $W/api/settings
V5=$(jval "d['version']")
expect "16f: PUT fan_count 16 -> 200" 200 -H "$HC" -H "$J" -X PUT -d "{\"base_version\":$V5,\"fan_count\":16}" $W/api/settings
chk    "16f: version +1, nothing clamped" "d['ok'] is True and d['version']==$V5+1 and not d.get('clamped')"
sleep 1.5
expect "16f: state after the PUT" 200 -H "$HC" $W/api/state
chk    "16f: state has 16 fans" "len(d['outputs']['fans'])==16"
expect "16f: settings after the PUT" 200 -H "$HC" $W/api/settings
chk    "16f: settings say fan_count 16" "d['fan_count']==16"
V5=$(jval "d['version']")
expect "16f: PUT fan_count 17 -> 200 (clamped)" 200 -H "$HC" -H "$J" -X PUT -d "{\"base_version\":$V5,\"fan_count\":17}" $W/api/settings
chk    "16f: 17 clamped to 16 and reported" "'fan_count' in d['clamped']"
expect "16f: command on fan16 accepted (202 queued)" 202 -H "$HC" -H "$J" -d '{"cmd":"set_fan_mode","channel":"fan16","value":"AUTO"}' $W/api/command
expect "16f: fan17 does not exist -> 400" 400 -H "$HC" -H "$J" -d '{"cmd":"set_fan_mode","channel":"fan17","value":"AUTO"}' $W/api/command
expect "16f: health still ok" 200 $W/api/health
chk    "16f: health ok, engine ticking" "d['ok'] is True and d['tick_age_ms']<3000"
stop_wait $S5

# --- clean shutdown ------------------------------------------------------------
stop_wait $S1; stop_wait $S2; stop_wait $S3
echo "passed=$PASS failed=$FAIL"
[ $FAIL -eq 0 ]
