#!/usr/bin/env bash
# Guided setup for your Driver game discs. See docs/JERICHO/SETUP_WIZARD.md.
cd -- "$(dirname -- "$0")" || exit 1

# Offer a JERICHO update first (via update_jericho --check / the existing
# downloader). A failed or offline check is a one-line note, never a stop.
if [ -f ./update_jericho.sh ]; then
	rc=0
	./update_jericho.sh --check || rc=$?
	if [ "$rc" -eq 2 ]; then
		printf "A newer or re-cut JERICHO is available. Update now before setup? [Y/N] "
		read -r JER_UPD || JER_UPD=
		case $JER_UPD in
			[Yy]|[Yy][Ee][Ss]) ./update_jericho.sh ;;
			*) echo "Continuing with the current install." ;;
		esac
	fi
fi

for cand in python3 python; do
	if command -v "$cand" >/dev/null 2>&1; then exec "$cand" jericho_setup.py "$@"; fi
done
echo "Python 3 was not found. Install it (python.org, or: sudo apt install python3), then run this again."
exit 1
