#!/usr/bin/env bash
# Guided setup for your Driver game discs. See docs/JERICHO/SETUP_WIZARD.md.
cd -- "$(dirname -- "$0")" || exit 1
for cand in python3 python; do
	if command -v "$cand" >/dev/null 2>&1; then exec "$cand" jericho_setup.py "$@"; fi
done
echo "Python 3 was not found. Install it (python.org, or: sudo apt install python3), then run this again."
exit 1
