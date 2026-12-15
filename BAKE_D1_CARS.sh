#!/usr/bin/env bash
# ============================================================================
#  BAKE_D1_CARS.sh -- build the Driver 1 CAR files JERICHO reads, from YOUR
#                    own copy of Driver 1.
#
#  The Linux/macOS twin of BAKE_D1_CARS.bat: same five steps, same guards,
#  same output. Use whichever matches the machine you are on.
#
#  JERICHO does NOT ship Driver 1's content -- it is copyrighted. The seven retail
#  Driver 1 car-data cities (MIAMI, FRISCO, LA, NEWYORK, NEWCASTLE, IVIEW, TRAIN)
#  read files baked OUT of it, so this script makes them from data you already
#  own. If you also have the Euro Demo 43, Beta Miami (BETAMIAMI) comes along.
#
#  WHAT TO DO
#    1. Put your Driver 1 game data in DRIVER/, beside DRIVER2/ -- the same
#       folder layout the game itself uses, so DRIVER/LEVELS/*.LEV is present.
#       For Beta Miami, put the Euro Demo 43 LEVELS and SOUND folders in
#       EURO43/ (its level is EURO43/LEVELS/MIAMI.LEV).
#    2. Run this script once. It writes JERICHO/MODS/carhacks/D1CARS/.
#    3. Play. carhacks offers the cities from then on.
#
#  The baked blobs live INSIDE carhacks: they are its modded level data, not
#  part of your Driver 1 disc, and the game reads them from there. The LEV/LCF
#  are generated and are not part of a release. After the cities are written,
#  Miami's car-select PNGs are encoded into D1CARS/MIAMI.RAW (one page per
#  model, at model * 32768). --portraits-only does that step and leaves an
#  existing bake's LEV/LCF alone.
#
#  Re-run it after updating JERICHO if the game says D1CARS is out of date
#  (bakes from before v0.10.9 lack the D1 wheels and sounds). Re-running is safe.
#
#  NEEDS: Python 3 on PATH (requirements.txt is installed automatically if it is
#  missing); your Driver 2 data in DRIVER2/ (the wheel geometry and ride
#  height are derived from Driver 2's own car files, not guessed).
# ============================================================================
set -eu

HERE=$(cd -- "$(dirname -- "$0")" && pwd)
cd "$HERE"

# --from-game: the game started this (it has closed itself) -- reopen it when the
# bake finishes. A manual run never passes the flag, so it never reopens.
FROM_GAME=0
GAME_EXE=""
PORTRAITS_ONLY=0
while [ $# -gt 0 ]; do
	case "$1" in
		--from-game) FROM_GAME=1; GAME_EXE="${2:-}"; shift 2 ;;
		--portraits-only) PORTRAITS_ONLY=1; shift ;;
		*) shift ;;
	esac
done

reopen_game() {
	if [ "$FROM_GAME" != 1 ]; then return 0; fi
	echo
	echo "  Reopening JERICHO ..."
	# Prefer the exe the game passed (works even when this script is not beside it).
	if [ -n "$GAME_EXE" ] && [ -x "$GAME_EXE" ]; then
		"$GAME_EXE" >/dev/null 2>&1 &
		return 0
	fi
	for exe in "$HERE/JERICHO.exe" "$HERE/JERICHO_dev.exe"; do
		if [ -f "$exe" ] && [ -x "$exe" ]; then
			"$exe" >/dev/null 2>&1 &
			break
		fi
	done
	return 0
}

T="$HERE/JERICHO/MODS/bake/tools/car"
# The dev tree's game folder (src_rebuild/bin/<config>) does not carry the
# data-only bake module, so fall back to the repo's copy three levels up.
# A shipped package has the tools beside the script and takes the first path.
if [ ! -f "$T/bake.py" ] && [ -f "$HERE/../../../JERICHO/MODS/bake/tools/car/bake.py" ]; then
	T="$HERE/../../../JERICHO/MODS/bake/tools/car"
fi
LEV="DRIVER/LEVELS"
D2="DRIVER2/LEVELS"
D2ROOT="DRIVER2"
D2MISSIONS="DRIVER2/MISSIONS"
EURO43LEV="EURO43/LEVELS"
VOICES=""
SBK=""
HAVE_D2=0
HAVE_D1=0
# Paths are resolved in Python after Python itself is found (see below).
# Do not depend on a root DRIVER2 junction.
OUT="JERICHO/MODS/carhacks/D1CARS"
CITIES="MIAMI,FRISCO,LA,NEWYORK,NEWCASTLE,IVIEW,TRAIN"
BETA=0
# BAKE_VERSION: bump when the bake gains something the game reads (history at the
# version check below). The game reads the first BAKE_VERSION= in this file.
BAKE_VERSION=14

# JERICHO/CONFIG/rebake.result tells the game how this run ended (ok, failed,
# skipped-no-driver1), so a failed bake is not asked about again on relaunch
# (a failed bake started from the game asks Retry or Skip: see ask_retry).
write_result() {
	mkdir -p "$HERE/JERICHO/CONFIG" 2>/dev/null || true
	printf 'result=%s\nversion=%s\n' "$1" "$BAKE_VERSION" > "$HERE/JERICHO/CONFIG/rebake.result" 2>/dev/null || true
}

# fail "what failed" ["likely cause" ["what to do"]]
fail() {
	echo
	echo "BAKE_D1_CARS: FAILED"
	echo "  What failed : $1"
	if [ -n "${2:-}" ]; then echo "  Likely cause: $2"; fi
	if [ -n "${3:-}" ]; then echo "  What to do  : $3"; fi
	echo
	echo "  Nothing was changed in a way you cannot re-run. Fix the problem above and"
	echo "  run this again. If you ask for help, include everything printed above."
	write_result failed
	if [ "$FROM_GAME" = 1 ]; then ask_retry; fi
	exit 1
}

# The game started this bake and has closed. Leave the error on screen and let
# the player choose. Retry runs the whole bake again (a fresh copy of this script,
# which reopens the game itself when it ends). Skip reopens the game now: with
# rebake.result=failed it does not ask again for this tooling and the Driver 1
# cars are simply not offered (stock cars), so Skip never loops. No answer in
# 60 seconds is Skip, and so is no terminal to answer on (stdin closed or
# /dev/null), since read then fails at once.
ask_retry() {
	echo
	echo "  [R] Retry the bake"
	echo "  [S] Skip: start the game without the custom cars (stock cars)"
	echo "  Skip is chosen by itself in 60 seconds. The game will not ask to bake"
	echo "  again; use Mods - Bake or run this script when you want to try again."
	printf '  Retry or Skip? '
	ANSWER=""
	read -r -t 60 ANSWER || ANSWER=""
	echo
	case "$ANSWER" in
		[Rr]*)
			if [ "$PORTRAITS_ONLY" = 1 ]; then
				exec bash "$HERE/BAKE_D1_CARS.sh" --from-game "$GAME_EXE" --portraits-only
			fi
			exec bash "$HERE/BAKE_D1_CARS.sh" --from-game "$GAME_EXE"
			;;
	esac
	reopen_game
}

# A tool script exited with an error. The tool already printed the real reason
# just above; this adds where in the bake it happened and the usual fixes.
step_fail() {
	fail "the step \"$1\" stopped with an error. The lines just above this say exactly why." \
		"${2:-a game file the bake needs is missing, damaged or not the retail version, or a file in JERICHO/MODS/carhacks/D1CARS is locked or read-only.}" \
		"${3:-check that DRIVER/ and DRIVER2/ hold your full, unmodified game folders (including LEVELS/ and SOUND/), make sure the game is closed, and run this again.}"
}

echo "BAKE_D1_CARS: baking Driver 1 car data into $OUT"
echo

if [ ! -f "$T/bake.py" ]; then
	fail "the bake tools are missing (\"$T/bake.py\" was not found)." \
		"this copy of JERICHO is incomplete, or this script was moved out of the JERICHO folder." \
		"keep BAKE_D1_CARS.sh in the main JERICHO folder (beside the JERICHO/ folder), or re-download JERICHO and try again."
fi

PY=""
for cand in python3 python; do
	if command -v "$cand" >/dev/null 2>&1; then PY="$cand"; break; fi
done
if [ -z "$PY" ]; then
	fail "Python was not found." \
		"Python 3 is not installed, or it is not on your PATH." \
		"install Python 3 (python.org, or: sudo apt install python3 python3-pip), open a new terminal so PATH refreshes, then run this again."
fi
if ! "$PY" -c "import sys; sys.exit(0 if sys.version_info[0] >= 3 else 1)" >/dev/null 2>&1; then
	fail "\"$PY\" is Python 2, but the bake needs Python 3." \
		"an old Python 2 is first on your PATH." \
		"install Python 3 and make sure \"python3\" runs it, then run this again."
fi

# Python packages: install every requirements.txt (Pillow, numpy, ...) for
# this Python, then the bake's require_deps.py (or the inline Pillow check)
# as a fallback. A stamp of the file hash makes a rerun a no-op; an already-
# satisfied environment is not failed if pip is offline.
REQS="$HERE/tools/jericho_setup/reqs.py"
DEPS="$T/../require_deps.py"
echo "[deps] checking the Python packages the bake needs ..."
if [ -f "$REQS" ]; then
	"$PY" "$REQS" || fail "could not set up the Python packages in requirements.txt." \
		"no internet connection, pip is missing, or you are not allowed to install packages." \
		"connect to the internet and run this again, or install it by hand: \"$PY\" -m pip install --user --disable-pip-version-check -r requirements.txt"
fi
if [ -f "$DEPS" ]; then
	"$PY" "$DEPS" || fail "could not set up the Python packages the bake needs (Pillow)." \
		"no internet connection, pip is missing, or you are not allowed to install packages." \
		"connect to the internet and run this again, or install it by hand: \"$PY\" -m pip install --user Pillow (Linux: sudo apt install python3-pil)."
elif ! "$PY" -c "import PIL" >/dev/null 2>&1; then
	echo "[deps] Pillow is missing - installing it ..."
	"$PY" -m pip --version >/dev/null 2>&1 || "$PY" -m ensurepip --upgrade || true
	"$PY" -m pip install --user --disable-pip-version-check Pillow \
		|| "$PY" -m pip install --disable-pip-version-check Pillow || true
	"$PY" -c "import PIL" >/dev/null 2>&1 \
		|| fail "could not install the Python package Pillow." \
			"no internet connection, pip is missing, or you are not allowed to install packages." \
			"install it by hand (\"$PY\" -m pip install --user Pillow, or: sudo apt install python3-pil), then run this again."
fi

# Resolve GAMES/<GAME> first, then a root DRIVER2/ / DRIVER/ / EURO43/ folder.
# Python does the existence check so the bake does not depend on a junction.
JER_PATHS="$(mktemp "${TMPDIR:-/tmp}/jer_bake_paths.XXXXXX.sh")"
if [ -f "$HERE/tools/resolve_game_paths.py" ]; then
	"$PY" "$HERE/tools/resolve_game_paths.py" --root "$HERE" --format sh --out "$JER_PATHS" --prepare-write || true
	# shellcheck disable=SC1090
	[ -s "$JER_PATHS" ] && . "$JER_PATHS"
	rm -f "$JER_PATHS"
fi
if [ "$HAVE_D2" != 1 ] && [ -f "$HERE/GAMES/DRIVER2/LEVELS/HAVANA.LEV" ]; then
	D2="$HERE/GAMES/DRIVER2/LEVELS"
	D2ROOT="$HERE/GAMES/DRIVER2"
	D2MISSIONS="$HERE/GAMES/DRIVER2/MISSIONS"
	HAVE_D2=1
fi
if [ "$HAVE_D2" != 1 ] && [ -f "$HERE/DRIVER2/LEVELS/HAVANA.LEV" ]; then
	D2="$HERE/DRIVER2/LEVELS"
	D2ROOT="$HERE/DRIVER2"
	D2MISSIONS="$HERE/DRIVER2/MISSIONS"
	HAVE_D2=1
fi
if [ "$HAVE_D1" != 1 ] && [ -f "$HERE/GAMES/DRIVER/LEVELS/MIAMI.LEV" ]; then
	LEV="$HERE/GAMES/DRIVER/LEVELS"
	HAVE_D1=1
fi
if [ "$HAVE_D1" != 1 ] && [ -f "$HERE/DRIVER/LEVELS/MIAMI.LEV" ]; then
	LEV="$HERE/DRIVER/LEVELS"
	HAVE_D1=1
fi
if [ "$BETA" != 1 ] && [ -f "$HERE/GAMES/EURO43/LEVELS/MIAMI.LEV" ]; then
	EURO43LEV="$HERE/GAMES/EURO43/LEVELS"
	BETA=1
fi
if [ "$BETA" != 1 ] && [ -f "$HERE/GAMES/EURO43/LEVELS/BETAMIAMI.LEV" ]; then
	EURO43LEV="$HERE/GAMES/EURO43/LEVELS"
	BETA=1
fi

# Pictures only. A bank already at the current BAKE_VERSION is missing
# MIAMI.RAW; encoding it does not rebuild the cars and does not need DRIVER/.
if [ "$PORTRAITS_ONLY" = 1 ]; then
	if [ ! -f "$HERE/d1_portraits.py" ]; then
		fail "d1_portraits.py was not found beside this script." \
			"this copy of JERICHO is incomplete, or the script was moved." \
			"re-download JERICHO and keep BAKE_D1_CARS.sh in the main JERICHO folder."
	fi
	"$PY" "$HERE/d1_portraits.py" pack --carhacks "$HERE/JERICHO/MODS/carhacks" --out "$OUT" || step_fail "encoding the car-select pictures" "the car-select PNGs are missing, or D1CARS cannot be written to." "make sure JERICHO/MODS/carhacks/ exists and is not read-only, then run this again."
	write_result ok
	reopen_game
	exit 0
fi

if [ "$HAVE_D2" != 1 ]; then
	fail "the Driver 2 game files were not found (no GAMES/DRIVER2/LEVELS or DRIVER2/LEVELS folder)." \
		"your Driver 2 data is not in GAMES/DRIVER2 (where setup puts it) and there is no DRIVER2 folder beside this script, or it is in a sub-folder. The bake needs it for Driver 2's car measurements and the Jericho ped." \
		"run SETUP_JERICHO and add Driver 2, or copy your Driver 2 game folder so that GAMES/DRIVER2/LEVELS exists with HAVANA.LEV inside, then run this again."
fi
if [ ! -f "$D2/HAVANA.LEV" ]; then
	fail "\"$D2/HAVANA.LEV\" is missing." \
		"the Driver 2 LEVELS folder was found but is incomplete or is not the retail data. The Jericho ped is built from HAVANA.LEV. If you only added disc 2, add disc 1 as well." \
		"run SETUP_JERICHO and add the other Driver 2 disc, or re-copy the full LEVELS folder from your Driver 2 install, then run this again."
fi

# Peds first: DRIVER2/LEVELS/JMPPED.LEV (stock Tanner + Jericho) is built from
# YOUR Driver 2 HAVANA.LEV -- JERICHO does not ship the Jericho model. This
# needs no Driver 1 data, so it runs even when the cars are skipped.
PT="$HERE/JERICHO/MODS/bake/tools/ped"
if [ ! -f "$PT/jmpped_player.py" ] && [ -f "$HERE/../../../JERICHO/MODS/bake/tools/ped/jmpped_player.py" ]; then
	PT="$HERE/../../../JERICHO/MODS/bake/tools/ped"
fi
if [ ! -f "$PT/jmpped_player.py" ]; then
	echo "[peds] no ped tools in this package: the game uses the JMPPED.LEV that ships in the mp mod. Skipping."
else
	echo "[peds] building $D2/JMPPED.LEV from your Driver 2 data ..."
	PEDS=""
	for d in "$HERE/JERICHO/MODS/mp/peds" "$HERE/peds"; do [ -d "$d" ] && PEDS="$d"; done
	"$PY" "$PT/jmpped_player.py" --levels "$D2" ${PEDS:+--characters "$PEDS"} \
		|| step_fail "building the Jericho ped (JMPPED.LEV)" "DRIVER2/LEVELS/HAVANA.LEV is damaged, or DRIVER2/LEVELS is read-only so JMPPED.LEV could not be written." "re-copy HAVANA.LEV from your Driver 2 install, and make sure the DRIVER2/LEVELS folder is writable."
fi
echo

# Vegas MP 2 and 3 (the cut Ghost Town / North Las Vegas maps): four small mission
# files built from YOUR DRIVER2/MISSIONS/MISSIONS.BLK. Driver 2 data only, and not
# fatal: without them the game simply does not offer those maps.
MT="$HERE/JERICHO/MODS/mp/tools"
if [ ! -f "$MT/make_vegas_arenas.py" ] && [ -f "$HERE/../../../JERICHO/MODS/mp/tools/make_vegas_arenas.py" ]; then
	MT="$HERE/../../../JERICHO/MODS/mp/tools"
fi
echo "[vegas] building Vegas MP 2 and 3 from your Driver 2 missions ..."
if [ -f "$MT/make_vegas_arenas.py" ]; then
	"$PY" "$MT/make_vegas_arenas.py" --missions "$D2MISSIONS" || echo "  (Vegas MP 2/3 not built -- those two maps stay hidden)"
else
	echo "  (no make_vegas_arenas.py in this package -- Vegas MP 2/3 stay hidden)"
fi
# Report plainly whether the four Vegas map files exist now. Missing files are the
# reason the game's map list shows those maps as "content not installed".
VEGAS_MISSING=""
for m in M942 M943 M1382 M1383; do
	if [ ! -f "$D2MISSIONS/$m.D2MS" ]; then VEGAS_MISSING="$VEGAS_MISSING $m.D2MS"; fi
done
if [ -z "$VEGAS_MISSING" ]; then
	echo "  Vegas map files: all four present (M942, M943, M1382, M1383)."
else
	echo
	echo "  WARNING: these Vegas map files are missing from $D2MISSIONS:$VEGAS_MISSING"
	echo "  The game lists those maps as \"content not installed\" until they exist."
	if [ ! -f "$D2MISSIONS/MISSIONS.BLK" ]; then
		echo "  Likely cause: $D2MISSIONS/MISSIONS.BLK is missing, so there is nothing to build them from."
		echo "  What to do  : copy the MISSIONS folder from your Driver 2 install into GAMES/DRIVER2 (or DRIVER2/), then run this again."
	else
		echo "  Likely cause: the Vegas step above did not run or failed (read its message), or $D2MISSIONS is read-only or incomplete."
		echo "  What to do  : make $D2MISSIONS writable, then run this again. The cars are not affected."
	fi
fi
echo

# The game reads DRIVER2/ beside the exe, not GAMES/DRIVER2. When that is a separate real
# folder (hand-copied, copied in, or setup in copy mode) what was built above would be
# invisible to it and the game would ask to bake at every launch: copy it across. Through
# a link it is the same file already, so only copy when the two really differ.
if [ -d "$HERE/DRIVER2/LEVELS" ] && [ "$(cd "$HERE/DRIVER2/LEVELS" && pwd -P)" != "$(cd "$D2" 2>/dev/null && pwd -P)" ]; then
	[ -f "$D2/JMPPED.LEV" ] && cp -f "$D2/JMPPED.LEV" "$HERE/DRIVER2/LEVELS/" 2>/dev/null
	if [ -d "$HERE/DRIVER2/MISSIONS" ]; then
		for m in M942 M943 M1382 M1383; do
			[ -f "$D2MISSIONS/$m.D2MS" ] && cp -f "$D2MISSIONS/$m.D2MS" "$HERE/DRIVER2/MISSIONS/" 2>/dev/null
		done
	fi
fi

# Driver 1 PC cars (PC CARS 1, PC CARS 2, PC TRAFFIC, PC NEWCASTLE): built from YOUR
# Driver (PC) install, which SETUP_JERICHO keeps in GAMES/DRIVERPC. Independent of the
# PS1 Driver 1 cars below, so it runs (or is skipped with a message) either way. A
# failure is reported at the end, after the PS1 cars are done.
PC_FAILED=""
if [ -f "$HERE/d1_pc_bake.py" ]; then
	echo "[pc] building the Driver 1 PC cars from your Driver (PC) install ..."
	"$PY" "$HERE/d1_pc_bake.py" --version "$BAKE_VERSION" --d2 "$D2" || PC_FAILED=1
else
	echo "  (no d1_pc_bake.py in this package -- the Driver 1 PC cars are not built)"
fi
echo
pc_check() {
	if [ -n "$PC_FAILED" ]; then
		fail "building the Driver 1 PC cars (PC CARS 1/2, PC TRAFFIC, PC NEWCASTLE)." \
			"the Driver (PC) files in GAMES/DRIVERPC are incomplete, or JERICHO/MODS/pcdriver1cars is read-only. The Driver 1 PS1 cars above did build." \
			"read the [pc] lines above, re-add Driver (PC) in SETUP_JERICHO if needed, then run this again."
	fi
}

if [ -z "$LEV" ] || [ ! -f "$LEV/MIAMI.LEV" ]; then
	if [ -z "$LEV" ] || [ ! -d "$LEV" ]; then
		if [ -z "$LEV" ]; then
			echo "  The Driver 1 path is not set (no Driver 1 game data found) -- skipping the Driver 1 cars."
		else
			echo "  No \"$LEV\" -- skipping the Driver 1 cars."
		fi
		echo "  Put your Driver 1 game data in DRIVER/ or GAMES/DRIVER/ (so LEVELS/MIAMI.LEV"
		echo "  exists) and re-run to bake them."
		pc_check
		write_result skipped-no-driver1
		reopen_game
		exit 0
	fi
	fail "\"$LEV\" has no MIAMI.LEV." \
		"DRIVER/LEVELS is a leftover folder from setup (often only FLAT.LEV), or only part of Driver 1 was copied." \
		"run SETUP_JERICHO and add your Driver 1 folder again, or check that GAMES/DRIVER/LEVELS/MIAMI.LEV exists, then run this again."
fi

# Euro Demo 43 is optional. Detect it once, and let the player see that we found
# it: Beta Miami only exists in that leaked beta build.
if [ "$BETA" = 1 ]; then
	echo "  * Euro Demo 43 detected in $EURO43LEV -- Beta Miami is joining the garage."
	echo
elif [ -f "EURO43/LEVELS/MIAMI.LEV" ]; then
	BETA=1
	EURO43LEV="EURO43/LEVELS"
	echo "  * Euro Demo 43 detected in EURO43/ -- Beta Miami is joining the garage."
	echo
elif [ -f "EURO43/LEVELS/BETAMIAMI.LEV" ]; then
	BETA=1
	EURO43LEV="EURO43/LEVELS"
	echo "  * Euro Demo 43 detected in EURO43/ (renamed BETAMIAMI.LEV) -- Beta Miami is joining the garage."
	echo
else
	echo "  (no EURO43/LEVELS/MIAMI.LEV or GAMES/EURO43/LEVELS -- Beta Miami stays parked; baking the seven retail cities)"
	echo
fi
if [ "$BETA" = 1 ]; then
	CITIES="$CITIES,BETAMIAMI"
	# Tell the bake tools where Beta Miami's level really is: GAMES/DRIVER/DRIVER/LEVELS and
	# GAMES/EURO43/LEVELS are not "../../EURO43/LEVELS" of each other. (They also search for it.)
	export JERICHO_EURO43_LEVELS="$EURO43LEV"
fi

# BAKE_VERSION: bump when the bake gains something the game reads. 8 moved the
# output into carhacks and made the EURO-43 beta read the demo's MIAMI.LEV;
# 9 retuned the beta engine/idle loop rates, which are stamped into the bank;
# 10 also builds DRIVER2/LEVELS/JMPPED.LEV (Jericho) from the player's game;
# 11 writes unused body-colour CLUT rows into LUMP_PALLET (civ slots 1..5).
# 12 drops the stray extra traffic palette: a body colour's page CLUT is now lump palette 0.
# 13 PC cars: new PC CARS 1/2 split (10/7), no see-through holes, darker blacks, Newcastle wheels from
# Miami; iView offers 4 cars; Beta Miami has 8; pack order is pinned in cities.ini.
# 14 also builds and checks the Driver (PC) banks (PC CARS 1/2, PC TRAFFIC, PC NEWCASTLE) with
# their car-select pictures, from GAMES/DRIVERPC (d1_pc_bake.py).
# A bank from 10 or earlier still has only the colours the source lump named.
# (BAKE_VERSION itself is set at the top of the script.)
if [ -d "$OUT" ] && [ "$(cat "$OUT/BAKE_VERSION" 2>/dev/null)" != "$BAKE_VERSION" ]; then
	echo "Your existing $OUT is from an older bake (extra body colours were left out of the palette, or an earlier wheels/sound/layout bake) -- rebuilding it."
	echo
elif [ ! -d "$OUT" ] && [ -d "DRIVER/D1CARS" ]; then
	echo "Found your old bake in DRIVER/D1CARS -- rebuilding it inside carhacks, where the game now reads it."
	echo
fi

if ! mkdir -p "$OUT" 2>/dev/null || ! ( : > "$OUT/.write_test" ) 2>/dev/null; then
	fail "cannot write to \"$OUT\"." \
		"the folder is read-only, or JERICHO is installed somewhere your account may not write to." \
		"move JERICHO to a normal folder (for example your home folder), or fix the folder's permissions, then run this again."
fi
rm -f "$OUT/.write_test"

# The pool first: every distinct traffic shape in your Driver 1 levels.
echo "[1/5] reading Driver 1's car shapes ..."
"$PY" "$T/d1pool.py" --levels "$LEV" || step_fail "[1/5] reading Driver 1's car shapes" "the .LEV files in DRIVER/LEVELS are damaged or are not the retail Driver 1 files." "re-copy DRIVER/LEVELS from your Driver 1 disc or install."

# One blob per city -- each is a complete small "level" holding that city's
# cars, their palette and their texture pages.
echo "[2/5] baking one blob per city ..."
for C in MIAMI FRISCO LA NEWYORK NEWCASTLE IVIEW TRAIN; do
	"$PY" "$T/bake.py" --pool "$T/out/pool.json" --levels "$LEV" --city "$C" --out "$OUT" || step_fail "[2/5] baking the $C car blob" "DRIVER/LEVELS/$C.LEV is missing, damaged, or not the retail file; or Pillow is broken." "check that DRIVER/LEVELS/$C.LEV exists and re-copy it from your Driver 1 disc if unsure."
done
if [ "$BETA" = 1 ]; then
	"$PY" "$T/bake.py" --pool "$T/out/pool.json" --levels "$LEV" --city BETAMIAMI --out "$OUT" || step_fail "[2/5] baking Beta Miami" "the Euro Demo 43 MIAMI.LEV was not found where the line above names it, or it is damaged or is not the Euro Demo 43 file." "re-copy EURO43/LEVELS, or delete the EURO43 folder to skip Beta Miami."
fi

# The cosmetics: a .LCF per city, carrying the per-car wheel placement. Driver
# 2's own files are the donor, so these describe YOUR copy's proportions.
echo "[3/5] writing the car cosmetics ..."
"$PY" "$T/cosmetics1.py" --levels "$LEV" --donor "$D2" --cities "$CITIES" --write "$OUT" || step_fail "[3/5] writing the car cosmetics" "Driver 2's car files in DRIVER2/LEVELS could not be read (the wheel placement is measured from them)." "re-copy DRIVER2/LEVELS from your Driver 2 install."

# The sounds: Driver 1's engine/idle/horn, from YOUR DRIVER/SOUND/VOICES.BLK,
# patched into each freshly baked city. BETAMIAMI uses the Euro-43 beta's own
# SOUND.SBK when it is present (pitched-down traffic idle + acceleration loop).
echo "[4/5] adding the car sounds ..."
# VOICES and SBK come from tools/resolve_game_paths.py (the SOUND folder beside the LEVELS
# folder it found, at any nesting). Without it, look beside the LEVELS folder and then in
# the old root DRIVER/ and EURO43/ folders. Never assume DRIVER/SOUND under this folder.
[ -z "$VOICES" ] && [ -f "$LEV/../SOUND/VOICES.BLK" ] && VOICES="$LEV/../SOUND/VOICES.BLK"
[ -z "$VOICES" ] && [ -f "DRIVER/SOUND/VOICES.BLK" ] && VOICES="DRIVER/SOUND/VOICES.BLK"
[ -z "$SBK" ] && [ -f "$EURO43LEV/../SOUND/SOUND.SBK" ] && SBK="$EURO43LEV/../SOUND/SOUND.SBK"
[ -z "$SBK" ] && [ -f "EURO43/SOUND/SOUND.SBK" ] && SBK="EURO43/SOUND/SOUND.SBK"
if [ -n "$VOICES" ]; then
	for C in MIAMI FRISCO LA NEWYORK NEWCASTLE IVIEW TRAIN; do
		"$PY" "$T/add_car_sounds.py" --lev "$OUT/$C.LEV" --voices "$VOICES" --city "$C" || step_fail "[4/5] adding the $C car sounds" "$VOICES is damaged or not the retail file." "re-copy DRIVER/SOUND from your Driver 1 disc, or remove VOICES.BLK to bake without Driver 1 sounds."
	done
else
	echo "  (no Driver 1 VOICES.BLK found beside $LEV or in DRIVER/SOUND -- Driver 1 cars will use the host city's sounds)"
fi
if [ "$BETA" = 1 ]; then
	if [ -n "$SBK" ]; then
		if [ -n "$VOICES" ]; then
			"$PY" "$T/add_car_sounds.py" --lev "$OUT/BETAMIAMI.LEV" --voices "$SBK" --horns "$VOICES" --city BETAMIAMI || step_fail "[4/5] adding the Beta Miami sounds" "$SBK (or $VOICES) is damaged." "re-copy EURO43/SOUND, or delete the EURO43 folder to skip Beta Miami."
		else
			"$PY" "$T/add_car_sounds.py" --lev "$OUT/BETAMIAMI.LEV" --voices "$SBK" --city BETAMIAMI || step_fail "[4/5] adding the Beta Miami sounds" "$SBK is damaged." "re-copy EURO43/SOUND, or delete the EURO43 folder to skip Beta Miami."
		fi
	elif [ -n "$VOICES" ]; then
		"$PY" "$T/add_car_sounds.py" --lev "$OUT/BETAMIAMI.LEV" --voices "$VOICES" --city BETAMIAMI || step_fail "[4/5] adding the Beta Miami sounds" "$VOICES is damaged." "re-copy DRIVER/SOUND, or delete the EURO43 folder to skip Beta Miami."
	else
		echo "  (no Euro 43 SOUND.SBK or Driver 1 VOICES.BLK found -- BETAMIAMI will use the host city's sounds)"
	fi
fi

# Beta Miami is a runtime BANK, not one of the seven compile-time rows. The engine
# registers it automatically from the baked file; this cities.ini row is also
# written for older builds and to pin the slot. Add it idempotently if we baked it.
if [ "$BETA" = 1 ]; then
	echo "[5/5] registering Beta Miami with the city registry ..."
	REG=""
	for cand in "$HERE/d1city_register.py" "$HERE/tools/d1city_register.py" "$HERE/../../../tools/d1city_register.py"; do
		if [ -f "$cand" ]; then REG="$cand"; break; fi
	done
	if [ -n "$REG" ]; then
		"$PY" "$REG" --install "$HERE" || step_fail "[5/5] registering Beta Miami" "JERICHO/CONFIG/cities.ini cannot be written." "make sure JERICHO/CONFIG is writable and the game is closed."
	else
		echo "  (no d1city_register.py -- Beta Miami is baked, but add its row to"
		echo "   JERICHO/CONFIG/cities.ini by hand to have the game offer it)"
	fi
else
	echo "[5/5] no Euro Demo 43 -- nothing to register for Beta Miami."
fi

echo "$BAKE_VERSION" > "$OUT/BAKE_VERSION"

# Sibling MIAMI.RAW. The menu reads page model*0x8000 of that file first.
# Encoding does not rewrite the LEV just written above.
if [ -f "$HERE/d1_portraits.py" ]; then
	"$PY" "$HERE/d1_portraits.py" pack --carhacks "$HERE/JERICHO/MODS/carhacks" --out "$OUT" || step_fail "encoding the car-select pictures" "the car-select PNGs are missing, or D1CARS cannot be written to." "make sure JERICHO/MODS/carhacks/ exists and is not read-only, then run this again."
fi

echo
echo "BAKE_D1_CARS: done. $OUT now holds:"
ls -1 "$OUT"
echo
if [ "$BETA" = 1 ] && [ -f "$OUT/BETAMIAMI.LEV" ]; then
	echo "  Beta Miami is in. Go enjoy your favorite Yellow Buick GSX."
else
	echo "  Start the game and the seven retail Driver 1 cities will be offered."
	echo "  (Put the Euro Demo 43's LEVELS and SOUND in EURO43/ and re-run for Beta Miami.)"
fi
pc_check
write_result ok
reopen_game
