#!/usr/bin/env bash
# Runs every test suite that does not need hardware (macOS / Linux).
set -euo pipefail
cd "$(dirname "$0")/.."
echo "== generated assets up to date";  python3 tools/build_web.py --check
echo "== native C++ tests";             make -C test/native
echo "== web tests";                    node --test "test/web/*.test.mjs"
echo "== gateway tests";                (cd tools/gateway && python3 -m unittest -q)
if command -v pio >/dev/null; then echo "== firmware build"; pio run -e core2; fi
echo "All test suites passed."
