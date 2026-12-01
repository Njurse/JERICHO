<p align="center">
  <img src="readme_images/brand/banner.png" width="100%" alt="JERICHO: the mod host for REDRIVER2">
</p>

<p align="center">
  <a href="https://github.com/Njurse/JERICHO/releases/latest"><img src="https://img.shields.io/github/v/release/Njurse/JERICHO?style=for-the-badge&labelColor=0B1F1E&color=02B2A6&label=release" alt="Latest release"></a>
  <img src="https://img.shields.io/badge/platform-Windows%20%7C%20Linux-02B2A6?style=for-the-badge&labelColor=0B1F1E" alt="Windows and Linux">
  <img src="https://img.shields.io/badge/SDK%20interface-3-02B2A6?style=for-the-badge&labelColor=0B1F1E" alt="SDK interface 3">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-02B2A6?style=for-the-badge&labelColor=0B1F1E" alt="MIT license"></a>
</p>

<p align="center">
  <a href="#prebuilt-downloads"><img src="https://img.shields.io/badge/%E2%96%B6-Install-0B1F1E?style=for-the-badge&labelColor=02B2A6" alt="Install"></a>
  <a href="#installing-and-enabling-modules"><img src="https://img.shields.io/badge/%E2%96%B6-Modules-0B1F1E?style=for-the-badge&labelColor=02B2A6" alt="Modules"></a>
  <a href="#building-and-running"><img src="https://img.shields.io/badge/%E2%96%B6-Build-0B1F1E?style=for-the-badge&labelColor=02B2A6" alt="Build"></a>
  <a href="src_rebuild/Game/C/JERICHO/docs/HOOKS.md"><img src="https://img.shields.io/badge/%E2%96%B6-HOOKS.md-0B1F1E?style=for-the-badge&labelColor=02B2A6" alt="HOOKS.md"></a>
  <a href="src_rebuild/Game/C/JERICHO/docs/events.md"><img src="https://img.shields.io/badge/%E2%96%B6-events.md-0B1F1E?style=for-the-badge&labelColor=02B2A6" alt="events.md"></a>
</p>

<p align="center"><b>Just an Engine Runtime for In-game Callbacks, Handlers and Opt-ins.</b></p>

JERICHO is a mod host built into a fork of [OpenDriver2/REDRIVER2](REDRIVER2.md),
a source-level reimplementation of Driver 2. It is not a library you drop onto
someone else's build — the call sites live in the engine's own functions, and
this tree carries them.

![The in-game mod manager (Options → JERICHO)](readme_images/jericho_mod_menu_example.png)

*The Mods menu (**Options → JERICHO**): enable, disable and reorder every
installed module, and drop into each module's own page. In-game toggles are
written straight back to `JERICHO/CONFIG/modlist.ini`, and per-module settings
live in `JERICHO/CONFIG/<modid>.ini`.*

| I want to… | Start here |
|---|---|
| Install JERICHO | [Prebuilt downloads](#prebuilt-downloads) |
| Install a module | [Installing and enabling modules](#installing-and-enabling-modules) |
| Run a build | [Building and running](#building-and-running) |
| Write an external module | [`HOOKS.md`](src_rebuild/Game/C/JERICHO/docs/HOOKS.md) |
| Look up an event | [`events.md`](src_rebuild/Game/C/JERICHO/docs/events.md) |

<img src="readme_images/brand/rule-01.png" width="100%" alt="">

## Install in 4 steps

More detail: [Prebuilt downloads](#prebuilt-downloads) and the [REDRIVER2 installation wiki](https://github.com/OpenDriver2/REDRIVER2/wiki/Installation-instructions).

1. **Download the right file** from the latest release (Assets section):
   - Windows: `JERICHO_Release_win64.zip`
   - Linux: `JERICHO_Release_linux-x64.tar.gz`
   - Skip anything named `Release_dev` — that's a developer build.
2. **Unpack it into its own folder** (anywhere; nothing gets installed).
3. **Add your own Driver 2 game data.** Copy the `DRIVER2` folder from your Driver 2 (PS1) disc into the JERICHO folder, next to `JERICHO.exe` / `jericho`. JERICHO doesn't include the game data, so it won't run without it.
   - Optional: to get cutscene videos, convert them from your discs with `install/conv.bat` (Windows) or `install/conv.sh` (Linux). To skip them, start the game with `-nofmv`.
4. **Run** `JERICHO.exe` (Windows) or `./jericho` (Linux).

**Updating:** when the game says there's a new version, click *Update JERICHO (Restart)*. You can also run `update_jericho.bat` / `update_jericho.sh` yourself. Updating keeps your `config.ini`, `JERICHO/CONFIG/` and any mods you added.

**Multiplayer:** everybody needs the **same version**. If a server won't let you join, update first (see above) and try again.

**Mods:** turn them on or off under *Options → JERICHO*. The five built-in ones (mp, carhacks, crumple, bake, Pedestrian Hacks) come with the Release download.

<img src="readme_images/brand/rule-02.png" width="100%" alt="">

## Stock means behavioral, not byte-for-byte

A build with no modules runs no mod code. That is the whole of it. It is **not**
an unmodified REDRIVER2 binary: the hook call sites stay compiled in, and the
linker still emits them.

- `jer_fire` returns immediately only when the global handler count is zero.
  Loading any module makes every call site walk the handler table, including
  events nobody subscribed to.
- Disabling a compiled-in module skips its handlers; it does not unlink them.
- Removing an external library and reloading drops its hooks and override slots.

None of these reproduces a byte-for-byte stock executable.

<img src="readme_images/brand/rule-03.png" width="100%" alt="">

## Two ways a module is joined

Both kinds are a folder under `JERICHO/MODS/<id>/` with a `mod.toml`, both
register through the same entry point (`jer_module_<id>_entry`), and both are
toggled from the same Mods menu. What differs is how the module joins the
process.

- **compiled-in** — a module the premake scan builds into the game executable.
  Today this is any `JERICHO/MODS/<id>/` folder whose `mod.toml` does not set
  `runtime = "dll"`.
- **external** — a shared library the host loads at boot. Today this is
  `runtime = "dll"`.

The `runtime = "dll"` key is the current marker; the words this README uses are
**compiled-in** and **external**.

Every mod lives in its own repository; core uses no submodules for them.
[`JERICHO/MODS/mods.json`](JERICHO/MODS/mods.json) lists each one (repo, pinned
commit, branch) and `tools/fetch_mods.py` clones the missing ones. `mp`,
`carhacks` and `crumple` are required to build the game
([JERICHO-Mod-MP](https://github.com/Njurse/JERICHO-Mod-MP),
[JERICHO-Mod-carhacks](https://github.com/Njurse/JERICHO-Mod-carhacks),
[Jericho-Mod-CRUMPLE](https://github.com/Njurse/Jericho-Mod-CRUMPLE)). A fresh
clone needs them explicitly:

```sh
git submodule update --init src_rebuild/PsyCross    # the engine's PSX layer
python tools/fetch_mods.py                          # every mod, or --release
```

`--advance` moves clean checkouts to their branch tips and `--pin` records the
new commits in `mods.json` (review, then commit). The build stops with the exact
command to run if one of the four required mods (mp, carhacks, crumple, bake) is
missing. `bake` (the Driver 1 car toolkit, formerly `d1cars`) is a release mod,
but its Driver 1 data is excluded from the mirror. `gaildrv2` is hibernated at
[JERICHO-Mod-GAIL-DRV2](https://github.com/Njurse/JERICHO-Mod-GAIL-DRV2) and is
not listed.

JERICHO is compiled into the game, so it can see the game's data. An external
module cannot open `player[]` or `car_data[]` itself, because Windows will not
let a separate library import those data globals; it can only do what an event
or a helper already carries across. A compiled-in module may include engine
headers and write those globals. **CRUMPLE is compiled-in for that reason.**
This is a linker limit, not a depth ranking.

Composition, when several modules are active:

- Handlers for one event run in **ascending priority — lower first**.
- The **last writer of a shared out-param wins**, unless a handler returns
  `JER_RESULT_STOP`.
- Two modules on the same out-param **do not merge**.
- `dependencies` means the dependency is **present and enabled**, not
  initialised first.
- `incompatible` is its mirror: naming a mod there disables **this** one while
  that mod is active, and the reason shown on screen names it. A mod marks
  itself, so nothing is ever disabled by a third party's manifest.
- Load order is **`modlist.ini` line order**.

<img src="readme_images/brand/rule-04.png" width="100%" alt="">

## Limits

These are the numbers and behaviours the headers define.

| Limit | Behaviour |
|---|---|
| Event handlers | **256** across every module; registering past that drops the hook and logs it once (module and event) in `JERICHO.log` |
| Override slots | **8**; only `JER_OVERRIDE_SLOT_SIM` (the world step) is named today |
| Module table | fixed (`JER_MAX_MODULES`, 32 slots) |
| External loading | Windows and Linux |
| Emscripten, Android | the loader is a stub, so external modules are ignored; compiled-in modules still build |
| In-game **Compile Mods** | needs the toolchain that built the fork |
| Native code | runs in-process — a bad handler owns the process |

Builds and modules are native code; install them from people you trust, at your
own risk.

<img src="readme_images/brand/rule-05.png" width="100%" alt="">

## Repository layout

```
JERICHO/                         the framework folder (also the runtime data dir)
├── MODS/<id>/                   installed modules, one folder each
│   ├── mod.toml                 metadata: id, name, version, author, runtime, ...
│   ├── <id>.c                   the module source (compiled-in or external)
│   ├── textures/<name>.tga      the module's own art (jer_texture)
│   └── <id>.dll                 compiled external library (built, not committed)
├── CORE/                        JERICHO's own art (the custom menu background)
├── CONFIG/                      modlist.ini, jericho.ini, per-module <id>.ini
└── sdk/                         standalone external-module development kit

src_rebuild/Game/C/JERICHO/      the engine-side SDK
├── include/jericho.h            public API: hooks, events, overrides, module entry
├── include/jer_*.h              math/config/menu/screen/texture/map/... helpers
├── src/jer_*.c                  the runtime (loader, dispatch, config, modlist)
└── docs/                        the engine-side docs
```

[`docs/README.md`](docs/README.md) is the index for the whole documentation set.
The engine-side docs begin at
[`src_rebuild/Game/C/JERICHO/docs/README.md`](src_rebuild/Game/C/JERICHO/docs/README.md),
with [`events.md`](src_rebuild/Game/C/JERICHO/docs/events.md) (the event
reference), [`HOOKS.md`](src_rebuild/Game/C/JERICHO/docs/HOOKS.md) (writing a
module) and [`textures.md`](src_rebuild/Game/C/JERICHO/docs/textures.md) (custom
art) as the entry points.

<img src="readme_images/brand/rule-06.png" width="100%" alt="">

## Writing a module

A module is one C/C++ source file plus a `mod.toml`. The engine calls exactly
one entry point, `jer_module_<id>_entry`, where `<id>` matches both the folder
name and the `mod.toml` id. The whole of a working external module is two files:

`JERICHO/MODS/greet/mod.toml`:

```toml
id = "greet"
name = "Greet"
version = "0.1.0"
author = "You"
description = "Logs a line every 60 frames."
default-enabled = true
runtime = "dll"          # marks this an external module
```

`JERICHO/MODS/greet/greet.c`:

```c
#include "jericho.h"

static int GreetOnFrame(void* userdata, void* args)
{
    static int n = 0;
    JERICHO_CONTEXT* ctx = (JERICHO_CONTEXT*)userdata;
    if ((++n % 60) == 0)
        ctx->jer_log(ctx, "[greet] frame %d", n);
    return JER_RESULT_CONTINUE;
}

JER_MODULE_ENTRY(jer_module_greet_entry)(JERICHO_CONTEXT* ctx)
{
    ctx->jer_register_module(ctx, "greet", "Greet", "0.1.0",
        "You", "Logs a line every 60 frames.", "", JERICHO_SDK_VERSION);
    /* pass ctx as userdata so the handler can log through the API */
    ctx->jer_register_hook(ctx, JER_EVENT_FRAME, GreetOnFrame, ctx, 0);
}
```

The full walkthrough — module anatomy, pause menus, on-screen messages,
logging, boot arguments — is
[`HOOKS.md`](src_rebuild/Game/C/JERICHO/docs/HOOKS.md).

<img src="readme_images/brand/rule-07.png" width="100%" alt="">

## Custom textures and art

A module ships its own art as a 32-bit TGA under `JERICHO/MODS/<id>/textures/`,
loads it with the
[`jer_texture.h`](src_rebuild/Game/C/JERICHO/include/jer_texture.h) API and draws
it; the engine owns the loading, the upload, the page maths, the ordering table
and the draw order. The full write-up — the two targets, the three draw calls
and the traps the API hides — is
[`textures.md`](src_rebuild/Game/C/JERICHO/docs/textures.md).

![The extended VRAM buffer: the base 1 MiB above, the lower half pool (rows 512..1023) below](readme_images/extended_vram_example.png)

<img src="readme_images/brand/rule-08.png" width="100%" alt="">

## Building and running

### Prerequisites (Windows)

- **Visual Studio 2019 or 2022** with the **Desktop development with C++**
  workload (the MSVC x64 toolset and MSBuild).
- **premake 5** — `premake5.exe` at the repo root and in `src_rebuild/`
  (fetched and SHA-256-verified by [`windows_dev_prepare.ps1`](windows_dev_prepare.ps1);
  CI pins the same hashes in `.github/workflows/build.yml`).
- The third-party dependencies (SDL2, OpenAL, libjpeg), pinned to the upstream
  versions (SDL2 `2.30.2`, OpenAL-soft `1.23.1`, libjpeg `jpeg-9d`). Fetch them
  once with [`windows_dev_prepare.ps1`](windows_dev_prepare.ps1).

### Building the game

premake's project script lives in `src_rebuild/` and generates the solution
into `src_rebuild/build/`:

```
cd src_rebuild
premake5.exe vs2019
msbuild build\JERICHO.sln /p:Configuration=Release /p:Platform=x64
```

Helpers (they `cd` into `src_rebuild/` themselves):
[`src_rebuild/build_jericho.bat`](src_rebuild/build_jericho.bat) (**Release** - build
this one) and [`src_rebuild/build_dev.bat`](src_rebuild/build_dev.bat) (`Release_dev`).

- premake **auto-scans `JERICHO/MODS`**: every folder with a `mod.toml` that
  does *not* declare `runtime = "dll"` is compiled into the game — there is no
  mod list to maintain. `--with-mods="crumple,carhacks"` builds a subset;
  `--with-mods=""` gives a zero-module build.
- **Build `Release` unless you specifically want the dev tooling.** It is what
  ships, so it is the build a bug report is about: `Release_dev` adds
  `DEBUG_OPTIONS`, `COLLISION_DEBUG`, `CUTSCENE_RECORDER` and the console, and
  pre-includes modules a release leaves out. A symptom that appears in
  `Release_dev` but not in `Release` is nearly always the dev tooling, so check
  `Release` before reporting one - and expect it to be smaller and quicker to
  load.
- Both builds record the version in their log (`JERICHO <version> ...`) and in
  the boot banner - that is the build record a player can send. `Release_dev`
  *also* stamps it across the frontend menus; a release does not, because
  "Options -> JERICHO" reports it there instead.
- The executable exports its own symbols through the generated
  [`exports.def`](src_rebuild/exports.def). `gen_exports` derives it from a
  **linker map**, so the committed copy matches exactly one configuration - the
  one a developer built last. It is handed to the linker for every
  configuration, so building with a bare `msbuild` against a def from the other
  one fails with `LNK2001`. Both helpers above handle it themselves (link,
  regenerate from that configuration's map, relink, put the committed copy
  back); see the header of
  [`build_config.bat`](src_rebuild/build_config.bat).

### Building external modules

External modules build separately, against the game's import library, into a
shared library (`.dll` on Windows, `.so` on Linux):

```
JERICHO\build_mods.bat
```

Or press **Compile Mods** in the game (Options → JERICHO; shown when a source
tree and the build shim are present, so a shipped package hides it). Either way the script
generates the module solution
([`premake5_mods.lua`](src_rebuild/premake5_mods.lua) → one project per
`runtime = "dll"` folder), builds it against the exported symbols, and copies
the result next to the executable. Reloading the Mods screen activates them.

To build a single module from its own folder, without the game tree:

```
JERICHO\sdk\build_mods.bat mymodule
```

The standalone SDK ([`JERICHO/sdk/`](JERICHO/sdk/)) ships the API headers, the
game import library (`JERICHO.lib`) and the compiler glue, so a module author
needs no game source, no PsyCross and no SDL/OpenAL/JPEG.

> **At build time.** Only `runtime = "dll"` folders become external libraries;
> a folder *without* that key is compiled into the game and needs a full game
> build. An external module that links a game *data* global (`?player@@...`)
> will fail — a separate library cannot import data globals — so keep external
> modules API-only and move game-internal code into a compiled-in module.

### Installing and enabling modules

Drop a module's folder (its `mod.toml`, plus the built library for an external
module) into `JERICHO/MODS/<id>/`, then enable it in-game under
**Options → JERICHO**. The loader scans `JERICHO/MODS` at boot and on every
reload of the Mods screen.

- **Enabled state and load order** live in
  [`JERICHO/CONFIG/modlist.ini`](JERICHO/CONFIG/modlist.ini): line order = load
  order, the value is the enabled flag (`1`/`0`). A module *not* listed there
  follows its `default-enabled` flag from `mod.toml`.
- **Per-module settings** live in `JERICHO/CONFIG/<modid>.ini` (the
  `jer_config.h` store) and can be hand-edited while the game is closed.
- The active modules are listed in **`JERICHO.log`** at boot; how a module
  gets enabled, and the `-nomods` / forced-module switches, are in
  [`module-activation.md`](src_rebuild/Game/C/JERICHO/docs/module-activation.md).

### Prebuilt downloads

Every push to `main` and every `v*` tag is built by GitHub Actions and published
as downloadable archives: a Windows **x64** build and a Linux **x86_64** build,
each in both the clean `Release` configuration and the full `Release_dev` one,
packed with the runtime libraries, the `data/` tree and the `JERICHO/` tree the
runtime reads. See [`docs/CI.md`](docs/CI.md).

To install, unpack an archive into a **new folder** (not inside an existing REDRIVER2
install) and run **`SETUP_JERICHO.bat`** (`SETUP_JERICHO.sh` on Linux). The wizard
takes your own Driver discs (`.cue`/`.iso`) or existing game folders and sets them up
under `GAMES/`; the game data is not redistributed. The game offers to run it by
itself when it finds no game files, and when it finds data in the old hand-copied
`DRIVER2/` layout. See [`docs/JERICHO/SETUP_WIZARD.md`](docs/JERICHO/SETUP_WIZARD.md).
Unpacking over an existing JERICHO folder upgrades it in place and keeps your
`config.ini`. (Executable: `JERICHO.exe` on Windows, `jericho` on Linux.)

**Staying up to date.** At start the game asks GitHub once (in the background,
never holding up boot) whether a newer `vX.Y.Z` release exists, and if so shows
its changes before the main menu with three choices: *Update JERICHO (Restart)*
runs `update_jericho` for you and restarts the game, *Remind me next launch*, or
*Disable update checks* (`update_check=0` in `JERICHO/CONFIG/jericho.ini`; set it
to `1` to turn them back on). The alpha pre-release never counts, and a build past
a release (alpha or your own) compares as that release. Archives ship
`config.default.ini`, never `config.ini`, so unpacking one over an install keeps your
settings; the game creates `config.ini` from the default when there is none.

![The in-game update screen, showing the new release's notes](readme_images/auto_update_service.png)

### Linux and other platforms

- **Linux:** [`linux_dev_prepare.sh`](linux_dev_prepare.sh) fetches premake and
  runs `premake5 gmake2`; then `make config=release_x64` in `src_rebuild/build/`.
- **Multiarch Docker:** [`Dockerfile`](Dockerfile) + [`dockerbuild.sh`](dockerbuild.sh).
- Compiled-in modules build everywhere. External modules load on Windows and
  Linux; on Emscripten and Android the loader is a stub, so external modules are
  ignored (and logged) while compiled-in modules still work.

### Boot arguments and dev tooling

- **Debug boot arguments** (`-level`, `-car`, `-gamemode`, `-nomods`,
  `-testmode`, `-shot`, …) are documented in
  [`HOOKS.md`](src_rebuild/Game/C/JERICHO/docs/HOOKS.md) and printed by
  `JERICHO_dev.exe -help`.
- **`-forceupdatecheck`** (or `update_force=1` in `JERICHO/CONFIG/jericho.ini`) —
  `Release_dev`/Debug builds only: the update check treats this build as 0.0.0, so
  the update screen always appears with the real latest release's notes (even with
  `update_check=0`). *Update JERICHO (Restart)* still works there: it really
  downloads that release (`Release_dev` flavour) and installs it over the folder,
  which the screen says in yellow. A shipping Release ignores both.
- **Repo-wide tools** — release publishing and crash-dump triage — are in
  [`tools/README.md`](tools/README.md); each module ships its own workbench in
  its folder.

<img src="readme_images/brand/rule-09.png" width="100%" alt="">

## Showcase

These modules exist to show what the hook surface can reach. Each is either
compiled-in or external, each is managed from the same Mods menu, and each ships
a fuller `README.md` in its own folder under [`JERICHO/MODS/`](JERICHO/MODS/).

### CRUMPLE (`crumple`) — car deformation *(compiled-in)*

Impact-driven vertex deformation and wheel damage layered on the stock
damaged-model system. [README](JERICHO/MODS/crumple/README.md)

![CRUMPLE deformation after a crash](readme_images/addon_crumple_demonstration.png)

### Caine's Crossfire (`cainescrossfire`) — car combat *(compiled-in)*

Twisted Metal: Black-style arcade handling, a weapon arsenal, mounted crew and a
parametric explosion-FX library, with its own arenas.
[README](JERICHO/MODS/cainescrossfire/README.md)

![Caine's Crossfire car-combat gamemode](readme_images/addon_cainescrossfire_gamemode_example.png)

![Killing an opponent in car combat](readme_images/addon_cainescrossfire_killing_opponent.png)

![A vehicle-mounted special weapon](readme_images/addon_cainescrossfire_vehicle_special_weapon_example.png)

### Car Hacks (`carhacks`) — every vehicle, from any city *(compiled-in)*


Loads another city's vehicles into a level's resident slots — a Chicago school
bus in Havana, a Rio truck in Vegas. carhacks ships with BAKE, a powerful tool
set that converts both retail and beta demo Driver 1 vehicles into the native
Driver 2 LEV format the game expects. [README](JERICHO/MODS/carhacks/README.md)

An import brings the car's whole presentation with it, not just its body:
engine, idle and horn samples come from the source city's bank (Driver 1 cars
use their embedded bank), a car the bake marks as a cop keeps its own siren,
imported wheels wear their own texture, and the cosmetic record keeps the car's
own lightbar pattern plus its headlight, brake-light and indicator positions.

![A cross-city car driven in Chicago](readme_images/addon_carhacks_demonstration_3.png)

![A cross-city car example (Havana)](readme_images/addon_carhacks_2_havana_example.png?v=2)

![Several cities' cars in one level](readme_images/addon_carhacks_demonstration.png)

![A cross-city import placed on the ground, next to the level's own traffic](readme_images/addon_carhacks_demonstration_2.png)

![Driver 1 cars imported into a multiplayer match](readme_images/addon_carhacks_d1cars_multiplayer_demonstration.png)

### Sandbox (`sandbox`) — the whole API surface *(compiled-in)*

A demo package: no-damage, a time-scale world-step override, a map-teleport
cursor and an overlay menu that keeps the world running while it is open.
[README](JERICHO/MODS/sandbox/README.md)

![Sandbox's custom overlay menu](readme_images/addon_sandbox_custom_menu_example.png)

### Driver 2 Parallel Lines (`d2pl`) — on-foot movement + aim pose *(compiled-in)*

Camera-relative on-foot movement, dual-stick/mouse look, an aim arm pose that
points at the camera aim point, a laser sight and a debug pistol.
README in the d2pl repo (optional out-of-tree mod)

### Thrill Driver (`collisiondevil`) — arcade handling *(compiled-in)*

A high-energy arcade handling overhaul that derives every value from existing chassis
stats. [README](JERICHO/MODS/collisiondevil/README.md)

### Alleycat (`Alleycat`) — an A\* AI driver for the player's car *(compiled-in)*

A general-purpose AI driver for the player's car: A\* pathfinding over an
engine occupancy grid, road-graph extraction, joyride, pursuit (follow or ram
another player) and cop-evade behaviors, debug visualization and a control menu.
[README](JERICHO/MODS/Alleycat/README.md)

### Ant Farm (`antfarm`) — a screensaver / idle mode *(compiled-in)*

Turns the game into a passive city observer: input cut, HUD hidden, SFX muted,
cops passive, while a cinematic camera tours the map.
[readme](JERICHO/MODS/antfarm/readme.md)

### Level Hacks (`levelhacks`) — frontend flow *(compiled-in)*

Intercepts take-a-ride after the city confirm and can boot a city's small
multiplayer map in single player. **Off in the shipped profile** — mp owns the
take-a-ride Singleplayer/Multiplayer prompt now, and running both would stack two
prompts on one confirm. [README](JERICHO/MODS/levelhacks/README.md)

### Multiplayer (`mp`) — networking *(compiled-in)*

LAN multiplayer: host/join with UDP discovery, real frontend menus and
synchronized play. [README](JERICHO/MODS/mp/README.md)

![A multiplayer match in progress](readme_images/addon_mp_wow.png)

![A multiplayer session with in-game chat](readme_images/jericho_mp_preview.png)

### Test Mode (`testmode`) — the asset-test harness *(compiled-in)*

Cuts the world down to a quiet backdrop and drops a free orbit camera on a
chosen car or on Tanner. [README](JERICHO/MODS/testmode/README.md)

### Debug Orbit Camera (`debugorbit`) — camera-only inspector *(external)*

Takes the camera over at level start and orbits the player at a fixed radius and
elevation. [README](JERICHO/MODS/debugorbit/README.md)

### Yaris Bounce (`yarisbounce`) — a render-only gimmick *(compiled-in)*

Squash-and-stretch the car body's vertex copy as it drives, drawn without
touching physics or collision. [JERICHO/MODS/yarisbounce/](JERICHO/MODS/yarisbounce/)

### GAILDRV2 (`gaildrv2`) — the machine-learning bridge *(hibernated)*

No longer a submodule of this tree. The bridge lives at
[JERICHO-Mod-GAIL-DRV2](https://github.com/Njurse/JERICHO-Mod-GAIL-DRV2).

### Example (`example`) — the smoke test *(external)*

The minimal reference module: logs at boot and fires a custom event every 60
frames. [README](JERICHO/MODS/example/README.md)

<img src="readme_images/brand/rule-10.png" width="100%" alt="">

## Credits

**JERICHO and this fork — Jaret ([Njurse](https://github.com/Njurse)).**

**Special thanks:** **Commando52Colton** — palette advice, hard-to-find cut beta
assets, help with mission hex structure and vehicle texture paging, the assets
for Hallgarth's Firebird, ongoing help spotting the tiniest graphical bugs, and
high-quality Driver 1 vehicle portraits.

This project stands on **REDRIVER2**, the reverse-engineered Driver 2 rewrite it
is forked from, and the engine underneath is the work of its authors: **SoapyMan**
(lead reverse engineer and programmer), **Fireboyd78** (code refactoring and
improvements), **Krishty** and **someone972** (early format decoding),
**Gh0stBlade** (the HLE emulator base for Psy-Cross), **Ben Lincoln** (*(TDR)* —
This Dust Remembers What It Once Was) and **Stohrendorf** (the symdump utility).
The upstream project and its full history live in [`REDRIVER2.md`](REDRIVER2.md).

This tree tracks **OpenDriver2/REDRIVER2**; the hook sites are tagged
`// JERICHO-HOOK`, and rebasing onto upstream is part of keeping the host honest.

Some bundled modules carry their own authorship in their `mod.toml` / folder
README — see [`JERICHO/MODS/`](JERICHO/MODS/).

**How it was built.** This fork made extensive use of an AI assistant —
**DeepSeek**, driven through the **Reasonix** agent harness — for both engine
**research** (reading the reverse-engineered sources, the level and car-data
formats, the render, VRAM and palette behaviour) and **feature implementation**
(the module host and its hooks, the multiplayer layer, carhacks, and the
Driver 1 tooling). The direction, the judgement calls and the final say are
human, and the assistant was kept honest by measurement: it was run against the
game, and the commits record what was verified rather than assumed. It is
credited plainly because getting to this level took a lot of technical
back-and-forth, and because how the work was made is part of judging it.

<p align="center"><img src="readme_images/brand/rule-end.png" width="100%" alt=""></p>
