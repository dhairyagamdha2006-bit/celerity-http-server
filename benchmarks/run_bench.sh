#!/usr/bin/env bash
#
# Celerity benchmark driver.
#
# Loads an already-running Celerity instance with either `wrk` (preferred, gives
# latency percentiles) or `ab` (ApacheBench, fallback). It does NOT start the
# server for you — run the server first, e.g.:
#
#     ./build/bin/celerity --port 8080 --public-dir public --workers 4 --log-level warn
#
# then in another terminal:
#
#     ./benchmarks/run_bench.sh                       # defaults
#     URL=http://127.0.0.1:8080/style.css ./benchmarks/run_bench.sh
#     DURATION=30 CONNS=200 THREADS=8 ./benchmarks/run_bench.sh
#
# Environment variables:
#   URL        target URL              (default http://127.0.0.1:8080/health)
#   CONNS      concurrent connections  (default 100)
#   THREADS    wrk threads             (default 4)
#   DURATION   seconds (wrk)           (default 15)
#   REQUESTS   total requests (ab)     (default 200000)
#   KEEPALIVE  1 to reuse connections  (default 1)
set -euo pipefail

URL="${URL:-http://127.0.0.1:8080/health}"
CONNS="${CONNS:-100}"
THREADS="${THREADS:-4}"
DURATION="${DURATION:-15}"
REQUESTS="${REQUESTS:-200000}"
KEEPALIVE="${KEEPALIVE:-1}"

echo "Target:       $URL"
echo "Connections:  $CONNS"
echo "Keep-alive:   $KEEPALIVE"
echo

if command -v wrk >/dev/null 2>&1; then
    echo "Using wrk (threads=$THREADS, duration=${DURATION}s)"
    echo "-----------------------------------------------------"
    wrk -t"$THREADS" -c"$CONNS" -d"${DURATION}s" --latency "$URL"
elif command -v ab >/dev/null 2>&1; then
    echo "Using ab (requests=$REQUESTS)"
    echo "-----------------------------------------------------"
    KA_FLAG=""
    [ "$KEEPALIVE" = "1" ] && KA_FLAG="-k"
    ab $KA_FLAG -n "$REQUESTS" -c "$CONNS" "$URL"
else
    echo "ERROR: neither 'wrk' nor 'ab' is installed." >&2
    echo "  macOS:  brew install wrk     (ab ships with macOS)" >&2
    echo "  Debian: apt-get install wrk  OR  apt-get install apache2-utils" >&2
    exit 1
fi
