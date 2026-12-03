#!/usr/bin/env bash
# Kept so existing hooks and docs keep working: the rules for every AI coding
# agent (Cursor, Claude, Copilot, ...) now live in ai_attribution.py, which
# takes the same arguments (no args | <range> | --commit-msg FILE | --pre-push).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
for py in python3 python py; do
  if "$py" -c 'import sys' >/dev/null 2>&1; then
    exec "$py" "$here/ai_attribution.py" "$@"
  fi
done
echo "ai attribution check: python 3 not found" >&2
exit 1