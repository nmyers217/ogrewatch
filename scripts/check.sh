#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
echo "=== 1. Build static musl C11 binary ==="
make -C "$ROOT/c" clean all

echo "=== 2. Verify static ELF & size ==="
file "$ROOT/bin/ogrewatch" | grep -q "statically linked"
ls -lh "$ROOT/bin/ogrewatch"

echo "=== 3. Verify JSON outputs ==="
"$ROOT/bin/ogrewatch" status --json | jq -e '.gpus | length >= 1' >/dev/null
DOC_JSON="$("$ROOT/bin/ogrewatch" doctor --json --fast || true)"
printf '%s\n' "$DOC_JSON" | jq -e '.checks | length >= 6' >/dev/null
echo "JSON outputs valid."

echo "=== 4. Validate Omarchy plugin manifest & QML ==="
omarchy plugin validate "$ROOT"
echo "ALL CHECKS PASSED."
