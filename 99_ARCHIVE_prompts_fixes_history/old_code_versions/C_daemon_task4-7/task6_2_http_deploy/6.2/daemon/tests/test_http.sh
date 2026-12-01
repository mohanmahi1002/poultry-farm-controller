#!/bin/sh
# tests/test_http.sh - HTTP server tests on the PC (Task 6.2)
# Needs: curl, python3, a built tests/build/test_http_server (make test-http).
# Exit 0 = all pass.
BIN=${BIN:-build/pc/test_http_server}
P1=${P1:-18080}      # token only
P2=${P2:-18081}      # token + trust_loopback
TOKEN=secret-token-123
DIR=$(dirname "$0")
PASS=0; FAIL=0
TMP=$(mktemp -d)
trap 'kill $S1 $S2 2>/dev/null; rm -rf "$TMP"' EXIT

ok()   { PASS=$((PASS+1)); echo "ok   - $1"; }
bad()  { FAIL=$((FAIL+1)); echo "FAIL - $1 ($2)"; }
code() { # code <curl args...> -> http status
    curl -s -o "$TMP/body" -w '%{http_code}' --max-time 8 "$@"
}
expect() { # expect <name> <want> <curl args...>
    n=$1; w=$2; shift 2
    g=$(code "$@")
    [ "$g" = "$w" ] && ok "$n" || bad "$n" "want $w got $g: $(cat "$TMP/body" 2>/dev/null | head -c 120)"
}
has() { grep -q "$2" "$TMP/body" && ok "$1" || bad "$1" "body lacks $2: $(head -c 120 "$TMP/body")"; }

$BIN --port $P1 --token $TOKEN 2>"$TMP/s1.err" >"$TMP/s1.out" & S1=$!
$BIN --port $P2 --token $TOKEN --trust-loopback 2>"$TMP/s2.err" >"$TMP/s2.out" & S2=$!
i=0
while [ $i -lt 50 ]; do
    curl -sf -o /dev/null http://127.0.0.1:$P1/api/health && curl -sf -o /dev/null http://127.0.0.1:$P2/api/health && break
    i=$((i+1)); sleep 0.1
done
U=http://127.0.0.1:$P1
V=http://127.0.0.1:$P2
H="X-Auth-Token: $TOKEN"
J="Content-Type: application/json"

# --- health, auth -----------------------------------------------------------
expect "health open (no token)"          200 $U/api/health
has    "health has version"              '"version"'
expect "status without token -> 401"     401 $U/api/status
expect "status wrong token -> 401"       401 -H "X-Auth-Token: nope" $U/api/status
expect "wrong token on trusted loopback still 401" 401 -H "X-Auth-Token: nope" $V/api/status
expect "status with token"               200 -H "$H" $U/api/status
has    "status body"                     '"temp_c"'
expect "trust_loopback: status no token" 200 $V/api/status

# --- command ----------------------------------------------------------------
expect "cmd ok"                          200 -H "$H" -H "$J" -d '{"cmd":"set_output","channel":"fan1","value":true,"extra":[1,{"a":2}]}' $U/api/command
has    "cmd src=cloud from token"        '"source":"cloud"'
expect "cmd body source field ignored"   200 -H "$H" -H "$J" -d '{"cmd":"arm","source":"local"}' $U/api/command
has    "still cloud"                     '"source":"cloud"'
expect "cmd loopback no token -> local"  200 -H "$J" -d '{"cmd":"arm","source":"cloud"}' $V/api/command
has    "src=local"                       '"source":"local"'
expect "cmd no token, no trust -> 401"   401 -H "$J" -d '{"cmd":"arm"}' $U/api/command
expect "cmd bad JSON"                    400 -H "$H" -H "$J" -d '{"cmd":' $U/api/command
expect "cmd not an object"               400 -H "$H" -H "$J" -d '[1,2]' $U/api/command
expect "cmd empty body"                  400 -H "$H" -X POST $U/api/command
expect "cmd missing cmd"                 400 -H "$H" -H "$J" -d '{"channel":"fan1"}' $U/api/command
has    "clear message"                   'missing required field: cmd'
expect "cmd wrong type value"            400 -H "$H" -H "$J" -d '{"cmd":"x","value":"hot"}' $U/api/command
expect "cmd engine invalid"              400 -H "$H" -H "$J" -d '{"cmd":"bogus"}' $U/api/command
expect "cmd precedence -> 409"           409 -H "$H" -H "$J" -d '{"cmd":"set_output","channel":"local_only","value":1}' $U/api/command
expect "cmd queue full -> 503"           503 -H "$H" -H "$J" -d '{"cmd":"set_output","channel":"full","value":1}' $U/api/command

# --- settings ---------------------------------------------------------------
expect "settings GET"                    200 -H "$H" $U/api/settings
expect "settings PUT ok"                 200 -H "$H" -H "$J" -X PUT -d '{"setpoint_c":26.5}' $U/api/settings
expect "settings reflect PUT"            200 -H "$H" $U/api/settings
has    "setpoint now 26.5"               '26.5'
expect "settings PUT invalid -> 422"     422 -H "$H" -H "$J" -X PUT -d '{"setpoint_c":99}' $U/api/settings
expect "settings PUT bad JSON -> 400"    400 -H "$H" -H "$J" -X PUT -d '{setpoint' $U/api/settings

# --- events -----------------------------------------------------------------
expect "events default"                  200 -H "$H" "$U/api/events"
expect "events since/max"                200 -H "$H" "$U/api/events?since=10&max=3"
has    "events first seq 11"             '"seq":11'
expect "events max capped"               200 -H "$H" "$U/api/events?max=100000"
has    "events cap 200 in echo"          '"max":200'
expect "events bad max"                  400 -H "$H" "$U/api/events?max=abc"
expect "events negative since"           400 -H "$H" "$U/api/events?since=-1"

# --- routing / methods ------------------------------------------------------
expect "unknown path 404"                404 -H "$H" $U/api/nothing
expect "DELETE status 405"               405 -H "$H" -X DELETE $U/api/status
expect "POST status 405"                 405 -H "$H" -X POST $U/api/status
expect "GET command 405"                 405 -H "$H" $U/api/command
expect "POST health 405"                 405 -X POST $U/api/health

# --- limits -----------------------------------------------------------------
python3 -c "print('{\"cmd\":\"x\",\"reason\":\"' + 'a'*20000 + '\"}')" > "$TMP/big.json"
expect "oversize body -> 413"            413 -H "$H" -H "$J" -H 'Expect:' --data-binary @"$TMP/big.json" $U/api/command
BIGH=$(python3 -c "print('a'*5000)")
expect "oversize header -> 431"          431 -H "$H" -H "X-Big: $BIGH" $U/api/status
expect "chunked rejected -> 400"         400 -H "$H" -H "$J" -H 'Transfer-Encoding: chunked' -d '{"cmd":"x"}' $U/api/command

# --- 20 rapid requests ------------------------------------------------------
bad_n=0; i=0
while [ $i -lt 20 ]; do
    g=$(code -H "$H" $U/api/status); [ "$g" = 200 ] || bad_n=$((bad_n+1)); i=$((i+1))
done
[ $bad_n -eq 0 ] && ok "20 rapid requests all 200" || bad "20 rapid requests" "$bad_n failed"
# 20 concurrent
i=0; : > "$TMP/conc"
while [ $i -lt 20 ]; do
    ( g=$(curl -s -o /dev/null -w '%{http_code}' --max-time 8 -H "$H" $U/api/status); echo $g >> "$TMP/conc" ) &
    i=$((i+1))
done
wait $! 2>/dev/null; sleep 1
bad_n=$(grep -vc '^200$\|^503$' "$TMP/conc")
[ "$bad_n" = 0 ] && [ "$(wc -l < "$TMP/conc")" -eq 20 ] && ok "20 concurrent: only 200/503, none lost" || bad "20 concurrent" "$(sort "$TMP/conc" | uniq -c | tr '\n' ' ')"

# --- stalled clients --------------------------------------------------------
python3 "$DIR/stall.py" $P1 4 7 > "$TMP/stallA" &
SA=$!; sleep 0.5
bad_n=0; i=0
while [ $i -lt 10 ]; do
    g=$(code -H "$H" $U/api/status); [ "$g" = 200 ] || bad_n=$((bad_n+1)); i=$((i+1))
done
[ $bad_n -eq 0 ] && ok "4 stalled clients: 10 requests still served" || bad "stall serve" "$bad_n failed"
wait $SA
n=$(grep -c 'closed_after=[45]\.' "$TMP/stallA")
[ "$n" -eq 4 ] && ok "stalled clients dropped at ~5 s" || bad "stall drop" "$(cat "$TMP/stallA" | tr '\n' ' ')"

python3 "$DIR/stall.py" $P1 8 7 > "$TMP/stallB" &
SB=$!; sleep 0.5
g=$(code -H "$H" $U/api/status)
[ "$g" = 503 ] && ok "8 stalled fill the table: 9th client gets 503 (not a hang)" || bad "table full" "got $g"
wait $SB
sleep 0.3
expect "service recovers after drop"     200 -H "$H" $U/api/status

# --- loop lag ---------------------------------------------------------------
kill -TERM $S1 $S2; wait $S1 $S2 2>/dev/null
for f in s1 s2; do
    line=$(grep LOOPLAG "$TMP/$f.out")
    svc=$(echo "$line" | sed 's/.*max_service_ms=//'); gap=$(echo "$line" | sed 's/.*max_gap_ms=\([0-9]*\).*/\1/')
    [ -n "$line" ] && [ "$svc" -lt 50 ] && [ "$gap" -lt 60 ] && ok "$f loop lag: $line" || bad "$f loop lag" "$line"
done

echo "passed=$PASS failed=$FAIL"
[ $FAIL -eq 0 ]
