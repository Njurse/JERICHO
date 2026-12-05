# Game setup wizard and installer — design and plan

Status: **CLI core and tkinter window built; untested on a real disc.**

## Why

JERICHO needs the player's own copy of Driver 2, and now Driver 1 (and later more
Driver games). Today that means copying folders by hand into `DRIVER/`, `DRIVER2/`,
`EURO43/`, then running `BAKE_D1_CARS`. Each new D1 export has risked "run the
launcher again". The setup tool fixes both:

* point it at your disc images (`.cue/.bin` or `.iso`) once;
* it extracts **everything useful** into a `GAMES/` folder, including sounds,
  soundfonts (VAB/VH/VB), music (XA streams and CD audio), FMV, so later features
  read what is already there;
* it records what it did, so it can check the files later and so the bake can tell
  what is available.

Non-goals: shipping any game data; ripping physical discs (users bring images);
converting game formats (the bake and mods still do that); network access.

## Decisions

| Question | Decision | Why |
|---|---|---|
| Language | **Python 3 standard library only** for the core | The bake tooling is already Python; `SETUP_JERICHO` and `BAKE_D1_CARS` find Python and install `requirements.txt` (customtkinter, Pillow, numpy). No new toolchain. Works on 3.8+ (the dev VM is 3.10). |
| GUI toolkit | **CustomTkinter** (tkinter underneath), a thin layer over the same core | Modern dark, rounded widgets and automatic DPI scaling for one small pip package, installed on first run the way the bake installs Pillow; it needs Pillow, which the bake already requires. Plain tkinter looked dated; PySide6/Qt is a ~200 MB download; Electron/.NET is a second toolchain; an in-game menu cannot extract before the game has data. |
| CLI parity | Every GUI action is a CLI subcommand; the GUI shows the equivalent command | One code path, scriptable, testable without a display. |
| Disc reading | Own ISO 9660 reader (about 200 lines) | PS1 discs are plain ISO 9660, so no 7-Zip/xorriso dependency. Reads 2048 (`.iso`), 2352 (`.bin`) and 2336 sectors, and cue sheets with several tracks. |
| Where games live | `GAMES/<DRIVER|DRIVER2|EURO43|DRIVERPC>/` beside `JERICHO/` | One obvious folder users can back up, move or delete. |
| Bake compatibility | `publish` links `DRIVER/`, `DRIVER2/`, `EURO43/` to `GAMES/` | Existing scripts and the game keep working unchanged on day one. A later step makes the bake look in `GAMES/` first and drops the link. |

## Pieces

```
jericho_setup.py            entry point (beside d1_portraits.py); no args = guided prompt
tools/jericho_setup/
  discimage.py              .cue/.bin/.iso reader, sector forms, friendly format errors
  iso9660.py                directory tree, unsafe-name filtering
  profiles.py               which game is this disc (by files, not by file name)
  extract.py                files + CD audio out, SHA-1 per file, path-escape guard
  install.py                add_image(): inspect, identify, space check, extract, merge, manifest
  store.py                  GAMES/ manifests, verify, merge of disc 2, publish to DRIVER/
  folderimport.py           copy/move an existing game folder in
  gui.py                    the tkinter window
  cli.py                    scan | add | import | list | verify | publish | gui | doctor
tools/test_jericho_setup.py synthetic-disc tests (no game data needed)
```

Planned, not built: the `BAKE_D1_CARS` change to read `GAMES/`.

## Folder layout

```
GAMES/
  DRIVER/            Driver 1   (DRIVER2, EURO43, DRIVERPC alike: the game's own folder name)
    game.json        what is installed: discs, every file with size + SHA-1, audio, game_root
    LEVELS/ SOUND/ ...   the disc's files exactly as on the disc, names and capitals untouched
    _AUDIO/          CD audio tracks as track02.wav ... (disc2_track02.wav for a second disc)
    _CONFLICTS/disc2/   same-named files that differ between discs (SYSTEM.CNF); nothing is overwritten
  DRIVER2/           both discs merge into one folder
```

The game's files sit directly in its folder with `game.json` beside them, so
`GAMES/DRIVER/LEVELS/MIAMI.LEV` is exactly the path the bake expects, and `publish` links
`DRIVER/` (beside `JERICHO/`) straight to `GAMES/DRIVER/`. The `_` folders cannot clash
with a disc's own files. `game_root` is the folder inside the game folder that holds
`LEVELS/` (normally empty, i.e. the game folder itself); it is found from the disc
contents because I could not confirm Driver 1's disc layout.

**Raw files.** Mode 2 Form 2 sectors (XA audio, FMV video) cannot be saved as
2048-byte user data without dropping the audio. Such files are written as raw
2352-byte sectors under the same name and flagged `"raw": true`; jpsxdec and xa
decoders read that form. Everything else is plain user data, byte-identical to the
disc. This choice means music is preserved whichever way Driver 1 stores it (XA
streams in the game folder, or Red Book tracks in `_AUDIO/`).

## Existing folders (import)

Each game is optional and asked for on its own (Driver 2, Driver 1, Euro Demo 43),
as a disc image **or** a folder you already have.

* `import <folder>` copies any folder that holds `LEVELS/` (for example a REDRIVER2
  install's `DRIVER2/`) into `GAMES/`; the original is left alone. `--move` moves it.
* `import` with no folder moves a hand-copied `DRIVER/`, `DRIVER2/` or `EURO43/`
  beside `JERICHO/` into `GAMES/` and links the old name back, so nothing else
  changes. Files are hashed after the copy and the original is removed only after
  that; it stops with an error rather than overwrite a game already in `GAMES/`.

## Shipping it, and how the game offers it

* **Packaged at the build root.** `SETUP_JERICHO.bat/.sh`, `jericho_setup.py`,
  `tools/jericho_setup/*.py` and `JERICHO/CORE/wizard/` (logo, panels, box art; not
  `originals/`) are copied into the release package beside the exe by
  `tools/publish_release.ps1` and both packaging steps of `.github/workflows/build.yml`.
* **No game files** (`main.c`, the "verify installation" check): instead of only
  "Cannot initialize REDRIVER2", a **Run setup wizard / Close** box starts
  `SETUP_JERICHO` and exits. If the launcher is not there, the old message shows.
* **Old layout** (`DRIVER2/LEVELS/HAVANA.LEV` or `DRIVER/LEVELS/MIAMI.LEV` with no
  `GAMES/<GAME>/game.json`): on a normal launch (no command-line arguments) a box
  says to run the wizard to migrate to the new structure, with **Run setup wizard /
  Later / Don't remind me** (the last writes `JERICHO/CONFIG/setup_migrate.declined`).
  The wizard's "Move my DRIVER2 folder here" does the migration.
* **Recommendation, in the boxes, the wizard's splash and the README:** if JERICHO was
  installed inside an existing REDRIVER2 folder, download it fresh into a new folder.
* The `main.c` change is not compiled or run here (Windows build); its helper
  functions were syntax-checked against a stub of the SDL calls.

## Identifying games

By the files on the disc (`profiles.py`): Driver 1 = `LEVELS/` with MIAMI, FRISCO,
NEWYORK, LA; Euro Demo 43 = MIAMI without FRISCO; Driver 2 = any of HAVANA, CHICAGO,
VEGAS, RIO (so disc 2 is accepted on its own). The product code from `SYSTEM.CNF` is a second opinion: Driver 1 SLUS-00842, Driver 2
SLUS-01161 (disc 1) and SLUS-01318 (disc 2), Euro Demo 43 SCED-01153. It names the
disc in the Driver 2 card, and a disc added under the wrong game is refused with
"this is a Driver 2 disc, not Driver 1". `--game` overrides detection.

### Driver 2 languages

Every Driver 2 release is accepted, because detection is by level files, which are
the same in all of them. `profiles.py` `D2_RELEASES` also knows the product code of
each release (US SLUS-01161/01318; PAL SLES-02993/12993 English, 02994/12994 French,
02995/12995 German, 02996/12996 Italian, 02997/12997 Spanish) and `add` records which
one was installed, in the engine's own language codes (`LanguageNames` in
`src_rebuild/Game/dr2locale.c`): `game.json` gets `"release": {"serial", "region",
"language", "language_id"}` and each disc entry gets `region` and `language`.
`language_id` is the value of `[game] languageId` in `config.ini` for that language;
setup does not change `config.ini`. `list` and the GUI card show it. Adding a disc of
a different language than the installed one is refused (`--force` merges anyway). A
disc with an unknown product code is still installed; it is recorded without a release.
A folder import reads `SYSTEM.CNF` from the folder if it has one.

## How it hooks into the bake

1. `jericho_setup.py publish` makes `DRIVER/` (and `DRIVER2/`, `EURO43/`) appear
   beside the exe: a directory junction on Windows (`mklink /J`, no admin rights),
   a symlink elsewhere, a copy with `--copy` or if linking fails. It never touches
   a folder the user filled in themselves.
2. `BAKE_D1_CARS.bat/.sh` change (next step): if `DRIVER\LEVELS` is missing, run
   `python jericho_setup.py publish --quiet` when `GAMES\driver1\game.json` exists;
   if neither exists, print "Run SETUP_JERICHO first" in place of the current
   copy-your-folder instructions. `rebake.result` and `BAKE_VERSION` stay as they are.
3. `game.json` records `setup_version`, so a future tool can say "this install
   predates music extraction, run `add --force`" instead of silently lacking assets.

## The window (CustomTkinter)

Graphite background, teal for identity, buttons and progress, white for headings,
condensed uppercase headings (Bahnschrift Condensed where Windows has it) over the
normal UI font, and large cinematic panels. Content packs are **not** part of this
version. Pictures live in `JERICHO/CORE/wizard/` and are replaced by overwriting the
file; a missing one falls back to plain text:

* `logo.png` header logo (transparent, white; currently a labelled placeholder),
* `panels/splash_panel.png` splash (1600x700) and `panels/side_panel.png` (480x1120),
  both labelled placeholders that say what art belongs there,
* `boxart/driver2.png`, `driver1.png`, `euro43.png` (`driverpc.png` for later).

* **Games**: one card per game, each optional (Driver 2, Driver 1, Euro Demo 43) with
  box art. Buttons: Add disc image, Use a folder, Move my DRIVER2 folder
  here (only if one sits beside JERICHO/), Verify. Driver 2's card shows disc 1 and
  disc 2 separately, from the disc serials.
* **Steps**: games, then a first-time bake page (runs `BAKE_D1_CARS` and streams its output; **Bake now** or
  **Skip**; Cancel stops it), then a finished page with a "Start JERICHO when I click Finish" box
  (launches `JERICHO.exe` / `JERICHO_dev.exe` beside the folder if found).
  A second box picks the updated (tabbed) or original pause menu; on Finish it writes
  `tabbed_pause=1|0` to `JERICHO/CONFIG/jericho.ini`, the key the in-game JERICHO Settings toggle uses.
* **Details** pane (hidden until asked, or until something fails) lists every action
  with its command-line equivalent. Progress bar and Cancel at the bottom; work runs
  on a background thread and Cancel keeps nothing half-written.
* Pillow shows JPG/WebP pictures. The launcher and the window install `requirements.txt`
  (customtkinter, Pillow, numpy) once; a rerun is a no-op. Without Pillow only PNG/GIF pictures show.
* No tkinter or customtkinter (install fails): a one-line explanation, then the same job in
  the text prompt (`--text` forces it).
* Layout fits any window: game cards sit in a scrolling list, and the window is sized to the
  screen (scaling-aware) so nothing is cut off.
* The game should launch the wizard itself when it finds no game data (not built yet).
* A Driver (PC) card is not built: the PC release has no PlayStation serial and its
  file layout is not known to this tool yet. `driverpc.webp` boxart is already in place.

## Error messages

Every failure is a `SetupError(what, cause, todo)` printed in the same three-line
shape as BAKE_D1_CARS. Implemented and tested cases: file not found; a folder given
instead of a file (names the .cue inside it); `.chd/.ecm/.pbp/.mdf/.nrg/.cdi/.zip/.7z/.rar`
(says how to convert or unpack it); cue whose `.bin` is missing or renamed (names the
single .bin it found); cue pointing at WAV/MP3 files; random or non-PS1 file;
truncated image; unknown disc (lists what is on it); disc already added; not enough
free space (computed up front, with a 5% + 64 MB margin); write failure (disk full,
read-only, path too long); another program holding the file.

## Safety

* Names read from a disc are untrusted: unsafe names (`..`, `/`, `\`, `:`, control
  characters) are skipped and reported, and every write is checked to stay inside
  the game folder.
* Cue sheets can contain absolute paths from the author's PC; only the file name
  (and a safe sub-path) is used, looked up beside the cue, case-insensitively.
* Extraction goes to `GAMES/.incoming-<pid>/` and is merged at the end; the
  manifest is written atomically. A crash or Ctrl-C leaves no half-installed game.
* No network access anywhere.

## What was verified, and what was not

Verified (18 tests, `python tools/test_jericho_setup.py`): synthetic Mode 2 `.bin/.cue`
with a CD audio track, plain `.iso`, bare `.bin`; byte-exact extraction with SHA-1;
WAV length; Form 2 raw files; two-disc merge with SYSTEM.CNF conflict; re-add and
`--force`; unknown disc; truncated image; cue path tricks; verify catches damage;
publish link and refusal over an existing folder; CLI end to end.

**Not verified: no real Driver disc image was available.** So: the exact Driver 1/2
file layout, the Driver 1 and Euro Demo level file names other than those the repo's
scripts already use, where Driver 1 keeps music (XA vs CD audio), real XA/STR sector
variety (my synthetic disc covers the Form 2 switch only), SYSTEM.CNF variants,
Windows junction creation, tkinter. The first run on a real disc should be
`python jericho_setup.py scan <folder>` then `add`; send me the printed output if
anything looks off, and I will adjust the profiles.

## Plan

1. **Done (this change):** core, CLI, tkinter window, tests, this doc.
2. Review with real discs; fix profiles; confirm what Driver 1 ships (music, VAB banks).
3. `BAKE_D1_CARS` reads `GAMES/` (publish step), docs links, `.gitignore` for `GAMES/`.
4. Window polish after real-disc testing; the game launching the wizard when it has no data.
5. A `jericho_setup` check in `doccheck`/CI using the synthetic-disc tests.
6. Later: more Driver games as extra profiles; export steps (soundfont/music conversion)
   consume `GAMES/` with no re-extraction.

## Open

* Driver (PC): its folder layout, so the tool can recognise it.
