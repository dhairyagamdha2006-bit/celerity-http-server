#!/usr/bin/env bash
#
# Automated benchmark sweep: starts Celerity at several worker counts, runs a
# load test against each with `wrk` (preferred) or `ab`, and prints a table.
# Unlike run_bench.sh this DOES start and stop the server for you.
#
# Usage:
#   ./benchmarks/sweep.sh                  # uses ./build/bin/celerity
#   BIN=./build/bin/celerity PORT=8099 PATH_=/health CONNS=100 DURATION=10 ./benchmarks/sweep.sh
set -uo pipefail

BIN="${BIN:-./build/bin/celerity}"
PORT="${PORT:-8099}"
PUBLIC="${PUBLIC:-public}"
PATH_="${PATH_:-/health}"
CONNS="${CONNS:-100}"
DURATION="${DURATION:-10}"
REQUESTS="${REQUESTS:-200000}"
WORKER_SET="${WORKER_SET:-1 2 4 8}"
URL="http://127.0.0.1:${PORT}${PATH_}"

if [ ! -x "$BIN" ]; then
    echo "server binary not found at $BIN (build first: cmake --build build)" >&2
    exit 1
fi

have_wrk=0
command -v wrk >/dev/null 2>&1 && have_wrk=1

printf "%-8s %-8s %-12s %-11s %-11s\n" "workers" "conns" "req/sec" "avg-lat" "p99-lat"
printf -- "------------------------------------------------------------\n"

for w in $WORKER_SET; do
    "$BIN" --port "$PORT" --public-dir "$PUBLIC" --workers "$w" --log-level warn \
        >/tmp/celerity_sweep.log 2>&1 &
    pid=$!
    sleep 0.6

    if [ "$have_wrk" = "1" ]; then
        out=$(wrk -t4 -c"$CONNS" -d"${DURATION}s" --latency "$URL" 2>/dev/null)
        rps=$(echo "$out" | awk '/Requests\/sec/{print $2}')
        # The stats "Latency" line has a number in $2; the "Latency Distribution"
        # header line has the word "Distribution" — exclude it.
        avg=$(echo "$out" | awk '$1=="Latency" && $2 ~ /[0-9]/{print $2}')
        p99=$(echo "$out" | awk '$1=="99%"{print $2}')
    else
        out=$(ab -k -n "$REQUESTS" -c "$CONNS" "$URL" 2>/dev/null)
        rps=$(echo "$out" | awk '/Requests per second/{print $4}')
        avg=$(echo "$out" | awk '/Time per request.*mean\)/{print $4"ms"; exit}')
        p99=$(echo "$out" | awk '$1=="99%"{print $2"ms"}')
    fi

    printf "%-8s %-8s %-12s %-11s %-11s\n" "$w" "$CONNS" "$rps" "$avg" "$p99"

    kill -TERM "$pid" 2>/dev/null
    wait "$pid" 2>/dev/null
done
