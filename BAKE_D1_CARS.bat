@echo off
rem ============================================================================
rem  BAKE_D1_CARS.bat -- build the Driver 1 CAR files JERICHO reads, from YOUR
rem                     own copy of Driver 1.
rem
rem  JERICHO does NOT ship Driver 1's content -- it is copyrighted. The seven retail
rem  Driver 1 car-data cities (MIAMI, FRISCO, LA, NEWYORK, NEWCASTLE, IVIEW, TRAIN)
rem  read files baked OUT of it, so this script makes them from data you already
rem  own. If you also have the Euro Demo 43, Beta Miami (BETAMIAMI) comes along.
rem
rem  WHAT TO DO
rem    1. Put your Driver 1 game data in DRIVER\, beside DRIVER2\ -- the same
rem       folder layout the game itself uses, so DRIVER\LEVELS\*.LEV is present.
rem       For Beta Miami, put the Euro Demo 43 LEVELS and SOUND folders in
rem       EURO43\ (its level is EURO43\LEVELS\MIAMI.LEV).
rem    2. Run this script once. It writes JERICHO\MODS\carhacks\D1CARS\.
rem    3. Play. carhacks offers the cities from then on.
rem
rem  The baked blobs live INSIDE carhacks: they are its modded level data, not
rem  part of your Driver 1 disc, and the game reads them from there. The LEV/LCF
rem  are generated and are not part of a release. After the cities are written,
rem  Miami's car-select PNGs are encoded into D1CARS\MIAMI.RAW. --portraits-only
rem  does that step and leaves an existing bake's LEV/LCF alone.
rem
rem  Re-run it after updating JERICHO if the game says D1CARS is out of date
rem  (bakes from before v0.10.9 lack the D1 wheels and sounds). Re-running is safe.
rem
rem  NEEDS: Python 3 on PATH (requirements.txt is installed automatically if
rem  packages are missing); your Driver 2 data in DRIVER2\ (the wheel geometry and ride
rem  height are derived from Driver 2's own car files, not guessed).
rem ============================================================================
setlocal
cd /d "%~dp0"

rem --from-game: the game started this (it has closed itself) -- reopen it when the
rem bake finishes. A manual run never passes the flag, so it never reopens.
set "FROM_GAME="
set "GAME_EXE="
set "PORTRAITS_ONLY="
if /i "%~1"=="--from-game" set "FROM_GAME=1"
if /i "%~1"=="--from-game" set "GAME_EXE=%~2"
if /i "%~1"=="--portraits-only" set "PORTRAITS_ONLY=1"
if /i "%~3"=="--portraits-only" set "PORTRAITS_ONLY=1"

set "T=%~dp0JERICHO\MODS\bake\tools\car"
rem The dev tree's game folder (src_rebuild\bin\<config>) does not carry the
rem data-only bake module, so fall back to the repo's copy three levels up.
rem A shipped package has the tools beside the script and takes the first path.
if not exist "%T%\bake.py" if exist "%~dp0..\..\..\JERICHO\MODS\bake\tools\car\bake.py" set "T=%~dp0..\..\..\JERICHO\MODS\bake\tools\car"
set "LEV=DRIVER\LEVELS"
set "D2=DRIVER2\LEVELS"
set "D2ROOT=DRIVER2"
set "D2MISSIONS=DRIVER2\MISSIONS"
set "EURO43LEV=EURO43\LEVELS"
set "HAVE_D2="
set "HAVE_D1="
rem Paths are resolved in Python after Python itself is found (see below).
rem Do not depend on a root DRIVER2 junction or on `if exist` with a relative
rem path: both can fail when a leftover folder is in the way, files are
rem read-only, or the install path is non-ASCII.
set "OUT=JERICHO\MODS\carhacks\D1CARS"
set "CITIES=MIAMI,FRISCO,LA,NEWYORK,NEWCASTLE,IVIEW,TRAIN"
set "BETA=0"
set "VOICES="
set "SBK="
rem BAKE_VERSION: bump when the bake gains something the game reads (history at the
rem version check below). The game reads the first BAKE_VERSION= in this file.
set "BAKE_VERSION=14"
rem JERICHO\CONFIG\rebake.result tells the game how this run ended (ok, failed,
rem skipped-no-driver1), so a failed bake is not asked about again on relaunch
rem (a failed bake started from the game asks Retry or Skip: see :ask_retry).
set "RESULT=ok"
set "STEP=a step of the bake - the lines just above this say which one"
set "CAUSE=a game file the bake needs is missing or damaged or is not the retail version, or a file in JERICHO\MODS\carhacks\D1CARS is locked or read-only."
set "TODO=check that DRIVER\ and DRIVER2\ hold your full unmodified game folders including LEVELS and SOUND, close the game, then run this again."

echo BAKE_D1_CARS: baking Driver 1 car data into %OUT%
echo.

if not exist "%T%\bake.py" (
	set "STEP=the bake tools are missing - %T%\bake.py was not found"
	set "CAUSE=this copy of JERICHO is incomplete, or this script was moved out of the JERICHO folder."
	set "TODO=keep BAKE_D1_CARS.bat in the main JERICHO folder beside the JERICHO subfolder, or re-download JERICHO and try again."
	goto :fail
)

rem Bundled interpreter (release packages ship jericho_py.exe): no system Python or pip needed.
set "BUNDLED="
if defined JERICHO_PY if exist "%JERICHO_PY%" set PY="%JERICHO_PY%"& set "BUNDLED=1"
if not defined BUNDLED if exist "%~dp0jericho_py.exe" set PY="%~dp0jericho_py.exe"& set "BUNDLED=1"
if defined BUNDLED goto :py_ready

set "PY=python"
%PY% --version >nul 2>nul
if errorlevel 1 set "PY=py -3"
%PY% --version >nul 2>nul
if errorlevel 1 (
	set "STEP=Python was not found"
	set "CAUSE=Python 3 is not installed, or it was installed without Add python.exe to PATH."
	set "TODO=install Python 3 from python.org and tick Add python.exe to PATH in the installer, close this window, then run this again."
	goto :fail
)

rem Python packages: install every requirements.txt (Pillow, numpy, ...) for
rem this Python, then the bake's require_deps.py (or the inline Pillow check)
rem as a fallback. A stamp of the file hash makes a rerun a no-op; an already-
rem satisfied environment is not failed if pip is offline.
set "REQS=%~dp0tools\jericho_setup\reqs.py"
set "DEPS=%T%\..\require_deps.py"
echo [deps] checking the Python packages the bake needs ...
set "STEP=setting up the Python packages in requirements.txt"
set "CAUSE=no internet connection, pip is missing, or you are not allowed to install packages."
set "TODO=connect to the internet and run this again, or install it by hand: open a Command Prompt and type  python -m pip install --user --disable-pip-version-check -r requirements.txt"
if exist "%REQS%" (
	%PY% "%REQS%" || goto :fail
)
if exist "%DEPS%" (
	%PY% "%DEPS%" || goto :fail
) else (
	call :inline_deps || goto :fail
)


:py_ready
rem Resolve GAMES\<GAME> first, then a root DRIVER2\ / DRIVER\ / EURO43\ folder.
rem Python does the existence check so cmd `if exist` is not the gate.
set "JER_PATHS=%TEMP%\jer_bake_paths_%RANDOM%.cmd"
if exist "%~dp0tools\resolve_game_paths.py" (
	%PY% "%~dp0tools\resolve_game_paths.py" --root "%~dp0." --format bat --out "%JER_PATHS%" --prepare-write
	if exist "%JER_PATHS%" call "%JER_PATHS%"
	if exist "%JER_PATHS%" del "%JER_PATHS%" >nul 2>nul
)
if not "%HAVE_D2%"=="1" if exist "%~dp0GAMES\DRIVER2\LEVELS\HAVANA.LEV" (
	set "D2=%~dp0GAMES\DRIVER2\LEVELS"
	set "D2ROOT=%~dp0GAMES\DRIVER2"
	set "D2MISSIONS=%~dp0GAMES\DRIVER2\MISSIONS"
	set "HAVE_D2=1"
)
if not "%HAVE_D2%"=="1" if exist "%~dp0DRIVER2\LEVELS\HAVANA.LEV" (
	set "D2=%~dp0DRIVER2\LEVELS"
	set "D2ROOT=%~dp0DRIVER2"
	set "D2MISSIONS=%~dp0DRIVER2\MISSIONS"
	set "HAVE_D2=1"
)
if not "%HAVE_D1%"=="1" if exist "%~dp0GAMES\DRIVER\LEVELS\MIAMI.LEV" (
	set "LEV=%~dp0GAMES\DRIVER\LEVELS"
	set "HAVE_D1=1"
)
if not "%HAVE_D1%"=="1" if exist "%~dp0DRIVER\LEVELS\MIAMI.LEV" (
	set "LEV=%~dp0DRIVER\LEVELS"
	set "HAVE_D1=1"
)
if not "%BETA%"=="1" if exist "%~dp0GAMES\EURO43\LEVELS\MIAMI.LEV" (
	set "EURO43LEV=%~dp0GAMES\EURO43\LEVELS"
	set "BETA=1"
)
if not "%BETA%"=="1" if exist "%~dp0GAMES\EURO43\LEVELS\BETAMIAMI.LEV" (
	set "EURO43LEV=%~dp0GAMES\EURO43\LEVELS"
	set "BETA=1"
)

rem Pictures only. An existing bake is missing MIAMI.RAW. Do not rebuild the cars.
if "%PORTRAITS_ONLY%"=="1" (
	if not exist "%~dp0d1_portraits.py" (
		set "STEP=d1_portraits.py was not found beside this script"
		set "CAUSE=this copy of JERICHO is incomplete, or the script was moved."
		set "TODO=re-download JERICHO and keep BAKE_D1_CARS.bat in the main JERICHO folder."
		goto :fail
	)
	set "STEP=encoding the car-select pictures"
	set "CAUSE=the car-select PNGs are missing, or %OUT% cannot be written to."
	set "TODO=make sure JERICHO\MODS\carhacks exists and is not read-only, then run this again."
	%PY% "%~dp0d1_portraits.py" pack --carhacks "%~dp0JERICHO\MODS\carhacks" --out "%OUT%" || goto :fail
	echo BAKE_D1_CARS: car-select pictures written. The cars were not rebuilt.
	goto :finish
)

if not "%HAVE_D2%"=="1" (
	set "STEP=the Driver 2 game files were not found - there is no GAMES\DRIVER2\LEVELS or DRIVER2\LEVELS folder"
	set "CAUSE=your Driver 2 data is not in GAMES\DRIVER2 (where setup puts it) and there is no DRIVER2 folder beside this script, or it is one folder too deep. The bake needs it for Driver 2 car measurements and the Jericho ped."
	set "TODO=run SETUP_JERICHO and add Driver 2, or copy your Driver 2 game folder so that GAMES\DRIVER2\LEVELS exists with HAVANA.LEV inside, then run this again."
	goto :fail
)
if not exist "%D2%\HAVANA.LEV" (
	set "STEP=%D2%\HAVANA.LEV is missing"
	set "CAUSE=the Driver 2 LEVELS folder was found but is incomplete or is not the retail data. The Jericho ped is built from HAVANA.LEV. If you only added disc 2, add disc 1 as well."
	set "TODO=run SETUP_JERICHO and add the other Driver 2 disc, or re-copy the full LEVELS folder from your Driver 2 install, then run this again."
	goto :fail
)

rem Peds first: DRIVER2\LEVELS\JMPPED.LEV (stock Tanner + Jericho) is built from
rem YOUR Driver 2 HAVANA.LEV -- JERICHO does not ship the Jericho model. This
rem needs no Driver 1 data, so it runs even when the cars are skipped.
set "PT=%~dp0JERICHO\MODS\bake\tools\ped"
if not exist "%PT%\jmpped_player.py" if exist "%~dp0..\..\..\JERICHO\MODS\bake\tools\ped\jmpped_player.py" set "PT=%~dp0..\..\..\JERICHO\MODS\bake\tools\ped"
if not exist "%PT%\jmpped_player.py" (
	echo [peds] no ped tools in this package: the game uses the JMPPED.LEV that ships in the mp mod. Skipping.
	goto :peds_done
)
echo [peds] building %D2%\JMPPED.LEV from your Driver 2 data ...
set "STEP=building the Jericho ped (JMPPED.LEV)"
set "CAUSE=DRIVER2\LEVELS\HAVANA.LEV is damaged, or DRIVER2\LEVELS is read-only so JMPPED.LEV could not be written."
set "TODO=re-copy HAVANA.LEV from your Driver 2 install and make sure the DRIVER2\LEVELS folder is not read-only."
set "PEDS="
if exist "%~dp0JERICHO\MODS\mp\peds" set "PEDS=--characters "%~dp0JERICHO\MODS\mp\peds""
if exist "%~dp0peds" set "PEDS=--characters "%~dp0peds""
%PY% "%PT%\jmpped_player.py" --levels "%D2%" %PEDS% || goto :fail
:peds_done
echo.

rem Vegas MP 2 and 3 (the cut Ghost Town / North Las Vegas maps): four small
rem mission files built from YOUR DRIVER2\MISSIONS\MISSIONS.BLK. Driver 2 data
rem only, and not fatal: without them the game simply does not offer those maps.
set "MT=%~dp0JERICHO\MODS\mp\tools"
if not exist "%MT%\make_vegas_arenas.py" if exist "%~dp0..\..\..\JERICHO\MODS\mp\tools\make_vegas_arenas.py" set "MT=%~dp0..\..\..\JERICHO\MODS\mp\tools"
echo [vegas] building Vegas MP 2 and 3 from your Driver 2 missions ...
if exist "%MT%\make_vegas_arenas.py" (
	%PY% "%MT%\make_vegas_arenas.py" --missions "%D2MISSIONS%" || echo   ^(Vegas MP 2/3 not built -- those two maps stay hidden^)
) else (
	echo   ^(no make_vegas_arenas.py in this package -- Vegas MP 2/3 stay hidden^)
)
echo.

rem Say plainly whether the four Vegas map files exist now. When they are missing
rem the game lists those maps as "content not installed".
set "VEGAS_MISSING="
for %%M in (M942 M943 M1382 M1383) do if not exist "%D2MISSIONS%\%%M.D2MS" call set "VEGAS_MISSING=%%VEGAS_MISSING%% %%M.D2MS"
if not defined VEGAS_MISSING (
	echo   Vegas map files: all four present ^(M942, M943, M1382, M1383^).
) else (
	echo   WARNING: these Vegas map files are missing from %D2MISSIONS%:%VEGAS_MISSING%
	echo   The game lists those maps as "content not installed" until they exist.
	if not exist "%D2MISSIONS%\MISSIONS.BLK" (
		echo   Likely cause: %D2MISSIONS%\MISSIONS.BLK is missing, so there is nothing to build them from.
		echo   What to do  : copy the MISSIONS folder from your Driver 2 install into GAMES\DRIVER2 ^(or DRIVER2^), then run this again.
	) else (
		echo   Likely cause: the Vegas step above did not run or failed ^(read its message^), or %D2MISSIONS% is read-only or incomplete.
		echo   What to do  : make %D2MISSIONS% writable, then run this again. The cars are not affected.
	)
)
echo.

rem The game reads DRIVER2\ beside the exe, not GAMES\DRIVER2. When that is a separate
rem real folder (a hand-copied or copied-in Driver 2, or setup in copy mode) the files
rem built above would be invisible to it and the game would ask to bake at every launch.
rem Copy them across. Through a junction they are already there (xcopy skips them).
if exist "%~dp0DRIVER2\LEVELS\" if exist "%D2%\JMPPED.LEV" xcopy /y /d "%D2%\JMPPED.LEV" "%~dp0DRIVER2\LEVELS\" >nul 2>nul
if exist "%~dp0DRIVER2\MISSIONS\" for %%M in (M942 M943 M1382 M1383) do if exist "%D2MISSIONS%\%%M.D2MS" xcopy /y /d "%D2MISSIONS%\%%M.D2MS" "%~dp0DRIVER2\MISSIONS\" >nul 2>nul
echo.
rem Driver 1 PC cars (PC CARS 1, PC CARS 2, PC TRAFFIC, PC NEWCASTLE): built from YOUR
rem Driver (PC) install, which SETUP_JERICHO keeps in GAMES\DRIVERPC. Independent of the
rem PS1 Driver 1 cars below, so it runs (or is skipped with a message) either way. A
rem failure is reported at the end, after the PS1 cars are done.
set "PC_FAILED="
if exist "%~dp0d1_pc_bake.py" (
	echo [pc] building the Driver 1 PC cars from your Driver ^(PC^) install ...
	%PY% "%~dp0d1_pc_bake.py" --version %BAKE_VERSION% --d2 "%D2%" || set "PC_FAILED=1"
) else (
	echo   ^(no d1_pc_bake.py in this package -- the Driver 1 PC cars are not built^)
)
echo.

rem The path resolver leaves LEV empty when it finds no Driver 1 data at all.
if not defined LEV (
	echo   The Driver 1 path is not set ^(no Driver 1 game data found^) -- skipping the Driver 1 cars.
	echo   Put your Driver 1 game data in DRIVER\ or GAMES\DRIVER\ ^(so LEVELS\MIAMI.LEV exists^)
	echo   and re-run to bake them.
	set "RESULT=skipped-no-driver1"
	goto :finish
)
if not exist "%LEV%\MIAMI.LEV" (
	if not exist "%LEV%" (
		echo   No "%LEV%" -- skipping the Driver 1 cars. Put your Driver 1 game data
		echo   in DRIVER\ or GAMES\DRIVER\ ^(so LEVELS\MIAMI.LEV exists^) and re-run to bake them.
		set "RESULT=skipped-no-driver1"
		goto :finish
	)
	set "STEP=%LEV% has no MIAMI.LEV"
	set "CAUSE=DRIVER\LEVELS is a leftover folder from setup (often only FLAT.LEV) and GAMES\DRIVER\LEVELS was not used, or only part of Driver 1 was copied."
	set "TODO=run SETUP_JERICHO and add your Driver 1 folder again, or check that GAMES\DRIVER\LEVELS\MIAMI.LEV exists, then run this again."
	goto :fail
)

rem Euro Demo 43 is optional. Detect it once, and let the player see that we found
rem it: Beta Miami only exists in that leaked beta build.
if "%BETA%"=="1" (
	echo   * Euro Demo 43 detected in %EURO43LEV% -- Beta Miami is joining the garage.
	echo.
) else if exist "EURO43\LEVELS\MIAMI.LEV" (
	set "BETA=1"
	set "EURO43LEV=EURO43\LEVELS"
	echo   * Euro Demo 43 detected in EURO43\ -- Beta Miami is joining the garage.
	echo.
) else if exist "EURO43\LEVELS\BETAMIAMI.LEV" (
	set "BETA=1"
	set "EURO43LEV=EURO43\LEVELS"
	echo   * Euro Demo 43 detected in EURO43\ ^(renamed BETAMIAMI.LEV^) -- Beta Miami is joining the garage.
	echo.
) else (
	echo   ^(no EURO43\LEVELS\MIAMI.LEV or GAMES\EURO43\LEVELS -- Beta Miami stays parked; baking the seven retail cities^)
	echo.
)
if "%BETA%"=="1" set "CITIES=%CITIES%,BETAMIAMI"
rem Tell the bake tools where Beta Miami's level really is: GAMES\DRIVER\DRIVER\LEVELS and
rem GAMES\EURO43\LEVELS are not "..\..\EURO43\LEVELS" of each other. (They also search for it.)
if "%BETA%"=="1" if defined EURO43LEV set "JERICHO_EURO43_LEVELS=%EURO43LEV%"

dir /b "%LEV%\*.LEV" >nul 2>nul
if errorlevel 1 (
	set "STEP=%LEV% has no .LEV files in it"
	set "CAUSE=the Driver 1 data was copied into the wrong place, one folder too deep (DRIVER\DRIVER\LEVELS), or only part of the game was copied."
	set "TODO=make sure the files sit directly in DRIVER\LEVELS (MIAMI.LEV, FRISCO.LEV, LA.LEV, NEWYORK.LEV and so on), then run this again."
	goto :fail
)

rem BAKE_VERSION: bump when the bake gains something the game reads. 8 moved the
rem output into carhacks and made the EURO-43 beta read the demo's MIAMI.LEV;
rem 9 retuned the beta engine/idle loop rates, which are stamped into the bank;
rem 10 also builds DRIVER2\LEVELS\JMPPED.LEV (Jericho) from the player's game;
rem 11 writes unused body-colour CLUT rows into LUMP_PALLET (civ slots 1..5).
rem 12 drops the stray extra traffic palette: a body colour's page CLUT is now lump palette 0.
rem 13 PC cars: new PC CARS 1/2 split (10/7), no see-through holes, darker blacks, Newcastle wheels from
rem Miami; iView offers 4 cars; Beta Miami has 8; pack order is pinned in cities.ini.
rem 14 also builds and checks the Driver (PC) banks (PC CARS 1/2, PC TRAFFIC, PC NEWCASTLE) with
rem their car-select pictures, from GAMES\DRIVERPC (d1_pc_bake.py).
rem A bank from 10 or earlier still has only the colours the source lump named.
rem (BAKE_VERSION itself is set at the top of the script.)
set "HAVE_VERSION="
if exist "%OUT%\BAKE_VERSION" set /p HAVE_VERSION=<"%OUT%\BAKE_VERSION"
if exist "%OUT%" if not "%HAVE_VERSION%"=="%BAKE_VERSION%" (
	echo Your existing %OUT% is from an older bake ^(extra body colours were left out of the palette, or an earlier wheels/sound/layout bake^) -- rebuilding it.
	echo.
)
if not exist "%OUT%" if exist "DRIVER\D1CARS" (
	echo Found your old bake in DRIVER\D1CARS -- rebuilding it inside carhacks,
	echo where the game now reads it.
	echo.
)

if not exist "%OUT%" mkdir "%OUT%" 2>nul
2>nul >"%OUT%\.write_test" echo test
if errorlevel 1 (
	set "STEP=cannot write to %OUT%"
	set "CAUSE=the folder is read-only, or JERICHO is installed somewhere your account may not write to such as Program Files."
	set "TODO=move JERICHO to a normal folder such as Documents or C:\Games, or run this as administrator, then run it again."
	goto :fail
)
del "%OUT%\.write_test" >nul 2>nul

rem The pool first: every distinct traffic shape in your Driver 1 levels.
echo [1/5] reading Driver 1's car shapes ...
set "STEP=[1/5] reading Driver 1's car shapes"
set "CAUSE=the .LEV files in DRIVER\LEVELS are damaged or are not the retail Driver 1 files."
set "TODO=re-copy DRIVER\LEVELS from your Driver 1 disc or install."
%PY% "%T%\d1pool.py" --levels "%LEV%" || goto :fail

rem One blob per city -- each is a complete small "level" holding that city's cars,
rem their palette and their texture pages.
echo [2/5] baking one blob per city ...
for %%C in (MIAMI FRISCO LA NEWYORK NEWCASTLE IVIEW TRAIN) do (
	set "STEP=[2/5] baking the %%C car blob"
	set "CAUSE=DRIVER\LEVELS\%%C.LEV is missing or damaged or is not the retail file, or Pillow is broken."
	set "TODO=check that DRIVER\LEVELS\%%C.LEV exists, and re-copy it from your Driver 1 disc if unsure."
	%PY% "%T%\bake.py" --pool "%T%\out\pool.json" --levels "%LEV%" --city %%C --out "%OUT%" || goto :fail
)
if "%BETA%"=="1" (
	set "STEP=[2/5] baking Beta Miami"
	set "CAUSE=the Euro Demo 43 MIAMI.LEV was not found where the line above names it, or it is damaged or is not the Euro Demo 43 file."
	set "TODO=re-copy EURO43\LEVELS, or delete the EURO43 folder to skip Beta Miami."
	%PY% "%T%\bake.py" --pool "%T%\out\pool.json" --levels "%LEV%" --city BETAMIAMI --out "%OUT%" || goto :fail
)

rem The cosmetics: a .LCF per city, carrying the per-car wheel placement. Driver 2's
rem own files are the donor, so these describe YOUR copy's proportions.
echo [3/5] writing the car cosmetics ...
set "STEP=[3/5] writing the car cosmetics"
set "CAUSE=Driver 2 car files in DRIVER2\LEVELS could not be read - the wheel placement is measured from them."
set "TODO=re-copy DRIVER2\LEVELS from your Driver 2 install."
%PY% "%T%\cosmetics1.py" --levels "%LEV%" --donor "%D2%" --cities "%CITIES%" --write "%OUT%" || goto :fail

rem The sounds: Driver 1's engine/idle/horn, from YOUR DRIVER\SOUND\VOICES.BLK,
rem patched into each freshly baked city. BETAMIAMI uses the Euro-43 beta's own
rem SOUND.SBK when it is present (pitched-down traffic idle + acceleration loop).
echo [4/5] adding the car sounds ...
set "STEP=[4/5] adding the car sounds"
set "CAUSE=DRIVER\SOUND\VOICES.BLK or EURO43\SOUND\SOUND.SBK is damaged or is not the retail file."
set "TODO=re-copy DRIVER\SOUND from your Driver 1 disc, or remove VOICES.BLK to bake without Driver 1 sounds."
rem VOICES and SBK come from tools\resolve_game_paths.py (the SOUND folder beside the LEVELS
rem folder it found, at any nesting). Without it, look beside the LEVELS folder and then in
rem the old root DRIVER\ and EURO43\ folders. Never assume DRIVER\SOUND under this folder.
if not defined VOICES if exist "%LEV%\..\SOUND\VOICES.BLK" set "VOICES=%LEV%\..\SOUND\VOICES.BLK"
if not defined VOICES if exist "DRIVER\SOUND\VOICES.BLK" set "VOICES=DRIVER\SOUND\VOICES.BLK"
if not defined SBK if defined EURO43LEV if exist "%EURO43LEV%\..\SOUND\SOUND.SBK" set "SBK=%EURO43LEV%\..\SOUND\SOUND.SBK"
if not defined SBK if exist "EURO43\SOUND\SOUND.SBK" set "SBK=EURO43\SOUND\SOUND.SBK"
set "HORNS="
if defined VOICES set "HORNS=--horns "%VOICES%""
if defined VOICES (
	for %%C in (MIAMI FRISCO LA NEWYORK NEWCASTLE IVIEW TRAIN) do (
		%PY% "%T%\add_car_sounds.py" --lev "%OUT%\%%C.LEV" --voices "%VOICES%" --city %%C || goto :fail
	)
) else (
	echo   ^(no Driver 1 VOICES.BLK found beside "%LEV%" or in DRIVER\SOUND -- Driver 1 cars will use the host city's sounds^)
)

if "%BETA%"=="1" (
	if defined SBK (
		%PY% "%T%\add_car_sounds.py" --lev "%OUT%\BETAMIAMI.LEV" --voices "%SBK%" %HORNS% --city BETAMIAMI || goto :fail
	) else if defined VOICES (
		%PY% "%T%\add_car_sounds.py" --lev "%OUT%\BETAMIAMI.LEV" --voices "%VOICES%" --city BETAMIAMI || goto :fail
	) else (
		echo   ^(no Euro 43 SOUND.SBK or Driver 1 VOICES.BLK found -- BETAMIAMI will use the host city's sounds^)
	)
)

rem Beta Miami is a runtime BANK, not one of the seven compile-time rows. The engine
rem registers it automatically from the baked file; this cities.ini row is also
rem written for older builds and to pin the slot. Add it idempotently if we baked it.
if "%BETA%"=="1" (
	echo [5/5] registering Beta Miami with the city registry ...
	set "STEP=[5/5] registering Beta Miami"
	set "CAUSE=JERICHO\CONFIG\cities.ini cannot be written."
	set "TODO=make sure JERICHO\CONFIG is writable and the game is closed."
	call :register_beta
	if errorlevel 1 goto :fail
) else (
	echo [5/5] no Euro Demo 43 -- nothing to register for Beta Miami.
)

>"%OUT%\BAKE_VERSION" echo %BAKE_VERSION%

rem Sibling MIAMI.RAW. The menu reads page model*0x8000 of that file first.
if exist "%~dp0d1_portraits.py" (
	set "STEP=encoding the car-select pictures"
	set "CAUSE=the car-select PNGs are missing, or %OUT% cannot be written to."
	set "TODO=make sure JERICHO\MODS\carhacks exists and is not read-only, then run this again."
	%PY% "%~dp0d1_portraits.py" pack --carhacks "%~dp0JERICHO\MODS\carhacks" --out "%OUT%" || goto :fail
)

echo.
echo BAKE_D1_CARS: done. %OUT% now holds:
dir /b "%OUT%"
echo.
if "%BETA%"=="1" if exist "%OUT%\BETAMIAMI.LEV" (
	echo   Beta Miami is in. Go enjoy your favorite Yellow Buick GSX.
) else (
	echo   Start the game and the seven retail Driver 1 cities will be offered.
	echo   ^(Put the Euro Demo 43's LEVELS and SOUND in EURO43\ and re-run for Beta Miami.^)
)
:finish
if defined PC_FAILED (
	set "STEP=building the Driver 1 PC cars (PC CARS 1/2, PC TRAFFIC, PC NEWCASTLE)"
	set "CAUSE=the Driver (PC) files in GAMES\DRIVERPC are incomplete, or JERICHO\MODS\pcdriver1cars is read-only. The Driver 1 PS1 cars above did build."
	set "TODO=read the [pc] lines above, re-add Driver (PC) in SETUP_JERICHO if needed, then run this again."
	set "PC_FAILED="
	goto :fail
)
call :write_result
if "%FROM_GAME%"=="1" goto :reopen
pause
exit /b 0

rem Called from the [5/5] step, as a LABEL so %REG% is expanded after it is set.
rem Inside the caller's parenthesised block it was expanded when the block was
rem parsed, still empty, and Python was handed the install folder as its script.
:register_beta
set "REG="
if exist "%~dp0d1city_register.py" set "REG=%~dp0d1city_register.py"
if not defined REG if exist "%~dp0tools\d1city_register.py" set "REG=%~dp0tools\d1city_register.py"
if not defined REG if exist "%~dp0..\..\..\tools\d1city_register.py" set "REG=%~dp0..\..\..\tools\d1city_register.py"
if not defined REG (
	echo   ^(no d1city_register.py -- Beta Miami is baked, but add its row to
	echo    JERICHO\CONFIG\cities.ini by hand to have the game offer it^)
	exit /b 0
)
if not exist "%OUT%\BETAMIAMI.LEV" exit /b 0
%PY% "%REG%" --install "%~dp0."
if errorlevel 1 exit /b 1
exit /b 0

:fail
echo.
echo BAKE_D1_CARS: FAILED
echo   What failed : %STEP%
echo   Likely cause: %CAUSE%
echo   What to do  : %TODO%
echo.
echo   Nothing was changed in a way you cannot re-run. Fix the problem above and
echo   run this again. If you ask for help, include everything printed above.
set "RESULT=failed"
call :write_result
if "%FROM_GAME%"=="1" goto :ask_retry
pause
exit /b 1

rem The game started this bake and has closed. Leave the error on screen and let
rem the player choose. Retry runs the whole bake again (a fresh copy of this script,
rem which reopens the game itself when it ends). Skip reopens the game now: with
rem rebake.result=failed it does not ask again for this tooling and the Driver 1
rem cars are simply not offered (stock cars), so Skip never loops. No answer in
rem 60 seconds is Skip, as the old 30 second wait was.
:ask_retry
echo.
echo   [R] Retry the bake
echo   [S] Skip: start the game without the custom cars ^(stock cars^)
echo   Skip is chosen by itself in 60 seconds. The game will not ask to bake
echo   again; use Mods - Bake or run this script when you want to try again.
choice /c RS /n /t 60 /d S /m "  Retry or Skip? "
if errorlevel 2 goto :reopen
if "%PORTRAITS_ONLY%"=="1" call "%~f0" --from-game "%GAME_EXE%" --portraits-only
if not "%PORTRAITS_ONLY%"=="1" call "%~f0" --from-game "%GAME_EXE%"
exit /b

rem Fallback when require_deps.py is not in this package: the same Pillow check
rem and install (--user first, plain for a virtual environment), done inline.
:inline_deps
%PY% -c "import PIL" >nul 2>nul && exit /b 0
echo [deps] Pillow is missing - installing it ...
%PY% -m pip --version >nul 2>nul || %PY% -m ensurepip --upgrade
%PY% -m pip install --user --disable-pip-version-check Pillow || %PY% -m pip install --disable-pip-version-check Pillow
%PY% -c "import PIL" >nul 2>nul && exit /b 0
set "STEP=could not install the Python package Pillow automatically"
set "CAUSE=no internet connection, pip is missing, or you are not allowed to install packages."
set "TODO=open a Command Prompt, type  %PY% -m pip install --user Pillow  then run this again."
exit /b 1

rem How this run ended, for the game's startup bake question (jer_rebake.c).
:write_result
if not exist "%~dp0JERICHO\CONFIG" mkdir "%~dp0JERICHO\CONFIG" 2>nul
>"%~dp0JERICHO\CONFIG\rebake.result" (
	echo result=%RESULT%
	echo version=%BAKE_VERSION%
)
exit /b 0

rem Called when the game started this bake: bring the game back up rather than
rem leave the player on a closed install. The first exe found wins.
:reopen
rem Prefer the exe the game passed (works even when this script is not beside it).
if not "%GAME_EXE%"=="" (
	if exist "%GAME_EXE%" (
		start "" "%GAME_EXE%"
		exit /b 0
	)
)
if exist "%~dp0JERICHO.exe" (
	start "" "%~dp0JERICHO.exe"
	exit /b 0
)
if exist "%~dp0JERICHO_dev.exe" start "" "%~dp0JERICHO_dev.exe"
exit /b 0
