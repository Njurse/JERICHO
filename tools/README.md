# tools/

Repo-wide maintenance tools. Mod-specific tooling lives next to its mod
(`JERICHO/MODS/<mod>/tools/`).

| Tool | What it is for |
| --- | --- |
| `publish_release.ps1` | Build, package and publish a release locally — the offline equivalent of the `windows` + `publish` jobs in `.github/workflows/build.yml` |
| `dmp_fault.py` | Read a minidump and print the exception plus the faulting module and RVA |
| `map_lookup.py` | Turn that RVA into a function name using a build's `.map` file |
| `doccheck.py` | Check the documentation: links resolve, every engine event is in `events.md`, every doc is reachable from `docs/README.md`, and the counted claims match the code |
| `check_release_mods.py` | Assert `JERICHO_RELEASE_MODS` has manifests and that every compiled-in release mod is in the generated Release registry; runtime DLL addons are manifest-only, so they must not be in the table. A release cannot silently omit a named mod |
| `check_mod_api.py` | Keep runtime DLL addons on the host API: refuse engine headers/globals in `runtime = "dll"` modules; `--gap` prints the direct-engine use of compiled-in modules |
| `check_host_api_abi.py` | Lock `jer_host_api.h` to append-only growth: a field or function may not be removed, renamed, reordered or retyped; new entries must be appended |
| `fetch_mods.py` | Clone the mods listed in `JERICHO/MODS/mods.json` (each its own repo; no submodules). `--release`, `--status`, `--update`, `--advance`, `--pin`; never touches a dirty checkout |
| `ci/ai_attribution.py` | Strip or detect attribution to any AI coding agent (Claude, Cursor, Copilot, Codex, Gemini, Aider, ...) in a commit's author, committer, trailers and message. Used by `.github/workflows/ai-attribution.yml`, `.githooks/` and `install_hooks.py`; `ci/test_ai_attribution.py` is its self-test; `ci/no_cursor_attribution.sh` is the old entry point, now a wrapper |
| `install_hooks.py` | Install the strip `commit-msg` and checking `pre-push` hooks into a clone (`--all-mods` for the mod repos); Windows and Linux |

## Fetching mods and updating their pins

Every mod under `JERICHO/MODS` that has its own repository is listed in
`JERICHO/MODS/mods.json` (repo, pinned `ref`, `branch`) and ignored by core's
`.gitignore`. Core uses no submodules for mods.

```sh
python tools/fetch_mods.py              # clone what is missing, at the pins
python tools/fetch_mods.py --advance    # clean checkouts -> their branch tips
python tools/fetch_mods.py --pin        # record each checkout's HEAD in mods.json
```

Review the `mods.json` diff and commit it: a pin is a reviewed change. Pushing a
mod repo on its own does not alter what JERICHO builds. A checkout with modified
tracked files is skipped, never reset.

## Checking the documentation

```bash
python tools/doccheck.py
```

It exits non-zero on any failure and prints every one it finds, not just the first.

Documentation here drifts in three ways, and all three have had to be caught by hand at
least once: a relative link to a file that moved or never existed; a claim that is really a
**number** whose source of truth is code (a slot count, a guest-city ceiling, the size of
the roster) parting company with it; and a doc that nothing links to. So it checks:

- every relative link in every tracked `.md` resolves;
- every `JER_EVENT_*` the engine declares appears in the SDK's `events.md`;
- every doc under a mod's folder is reachable from `docs/README.md`, by resolving the
  index's links rather than by matching names - matching names would pass every `README.md`
  in the repo and mean nothing;
- the counted claims agree with the code they describe: `MAX_CAR_RESIDENT_MODELS` in
  `dr2limits.h` vs the number `PROFILES.md` states (and that `AI.md` does not restate it),
  the guest-city ceiling derived from `cars.h` vs `PROFILES.md`, and the number of
  vehicle-profile JSON files vs the count the docs advertise.

**Only tracked files are read.** That is deliberate: `bin/Release` and `bin/Release_dev`
carry untracked mirror copies of the docs from the last build, so anything walking the
filesystem matches stale text and reports a corrected claim as uncorrected.

When a counted claim changes *intentionally*, change the code's value and the doc together
- that is the point of the check. `doccheck.py` has been verified in both directions: it
passes on the tree, and reverting a claim (say `MAX_CAR_RESIDENT_MODELS` in `PROFILES.md`)
makes it fail by name.

## Publishing a release without Actions

`publish_release.ps1` exists because GitHub Actions can refuse to run for
reasons that have nothing to do with this repo — an account billing lock
means every job comes back with `steps: []`, `runner_id: 0` in about two
seconds and the annotation *"The job was not started because your account is
locked due to a billing issue."* When that happens no runner starts, so the
`publish` job never runs and no release is ever produced. This script does
the same work on your own machine.

### Prerequisites

- Visual Studio with the **C++ workload** (MSBuild + the v142/v143 toolset).
  The script finds MSBuild through `vswhere`.
- The dependencies premake expects under `src_rebuild/dependencies/`:
  `SDL2-2.30.2`, `openal-soft-1.23.1-bin`, `jpeg-9d`.
- A GitHub token with the **`repo`** scope, in `GH_TOKEN`:
  create one at https://github.com/settings/tokens

```powershell
$env:GH_TOKEN = 'ghp_...'
```

### Use

```powershell
# build + package only; print what would be published, publish nothing
powershell -ExecutionPolicy Bypass -File tools/publish_release.ps1 -DryRun

# refresh the rolling 'alpha' pre-release from the current build
powershell -ExecutionPolicy Bypass -File tools/publish_release.ps1 -Publish

# a permanent release from a tag
powershell -ExecutionPolicy Bypass -File tools/publish_release.ps1 -Tag v1.2.0 -Publish

# re-publish without rebuilding
powershell -ExecutionPolicy Bypass -File tools/publish_release.ps1 -Publish -SkipBuild
```

Artifacts land in `dist/` as `JERICHO_Release_win64.zip` and
`JERICHO_Release_dev_win64.zip`. Each holds the exe, the runtime DLLs
(`SDL2.dll`, `OpenAL32.dll`, `soft_oal.dll`), the `JERICHO/` module tree and
the `data/` runtime tree. **The FMV videos are deliberately not shipped** —
they are 1.5 GB of the 1.6 GB build and `-nofmv` is supported.

`-Publish` attaches the zips to the release, replacing any asset of the same
name, which is what the rolling `alpha` needs on every refresh.

### What it cannot do

Only the **Windows x64** half of a release. There is no Linux toolchain
here, so `JERICHO_Release_linux-x64.tar.gz` can only come from CI. The two paths
are complementary — a release simply carries whatever it got, because the
`publish` job runs when *either* platform built.

### Note on `exports.def`

Both this script and CI link each configuration twice:

1. link against a throwaway empty `exports.def` — this is what writes the
   `.map` file;
2. regenerate `exports.def` from that map with `gen_exports`, then relink
   (incremental, only the exe relinks).

`exports.def` is generated from a linker map, so any committed copy is stale
by construction, and the linker is handed it for *every* configuration and
platform. Linking against a stale one fails with hundreds of `LNK2001`s —
that is the bug that used to make the Windows CI job fail every time.

## The CI build path

`.github/workflows/build.yml` builds the `Release` configuration for
`windows-2022` and `ubuntu-22.04`, uploads it as a workflow artifact, refreshes
the rolling `alpha` pre-release on every push to `main`, and publishes a
permanent release for any `v*` tag.

Three things about it are deliberate, and each is easy to undo by accident.

### Mods come from a manifest, not submodules

`actions/checkout` runs with `submodules: false`. A following step fetches the
engine's one submodule and then the release mods from `JERICHO/MODS/mods.json`:

```bash
git submodule update --init --depth=1 src_rebuild/PsyCross
python tools/fetch_mods.py --release --depth 1
```

`submodules: recursive` used to walk every `.gitmodules` entry, and a single
unfetchable one failed the whole checkout before any build step ran. That is how
both platforms once failed at step 2 with
`fatal: repository 'https://github.com/Njurse/gailredriver2.git/' not found`.
`gaildrv2` is hibernated at https://github.com/Njurse/JERICHO-Mod-GAIL-DRV2.
`JERICHO/MODS/bake` is fetched as a release mod; its folder is still dropped from
the mirror by `JER_MIRROR_EXCLUDE` (so its Driver 1 data never ships) and the
packaging step pulls its bake tools. The rule to keep: listing a mod in
`mods.json` must not be able to break the build by itself. Mark it `release` only
when a release build genuinely needs it.

The release mods are built at the commit `mods.json` pins;
`tools/publish_release.ps1` advances each to the tip of its manifest `branch`
(bake tracks `betamiami`, the rest `main`) before it builds. `fetch_mods.py --pin`
records the new commits for review; commit `mods.json` to change what CI ships.

### Each configuration links twice

See the note on `exports.def` above. This is why the Windows job can produce an
exe but a naive `msbuild` cannot.

### The Windows job builds x64

A Win32 link cannot work with the `exports.def` mechanism at all — x86 decorates
every C++ name differently, leaving ~981 unresolved `LNK2001`s — and every dev
build target is x64. The job's name said `(Win32)` until 0.9.0; it was only ever
a label.

### Switching architecture locally

CI builds x64 only, so it never meets this. Locally, `lib/%{cfg.buildcfg}` is
**shared between architectures**: `premake_libjpeg.lua` sends the jpeg static
library to `lib/<cfg>/jpeg.lib`, while the objects *are* separated
(`dependencies/jpeg-9d/obj/x64` beside `obj/x86`). So one Win32 build overwrites
the x64 library at that same path, and the next x64 link fails with:

```text
lib\Release\jpeg.lib : warning LNK4272: library machine type 'x86' conflicts with target machine type 'x64'
VideoPlayer.obj : error LNK2019: unresolved external symbol jpeg_std_error ...
..\bin\Release\JERICHO.exe : fatal error LNK1120: 8 unresolved externals
```

Delete the poisoned artifact and rebuild. `*.lib` is gitignored, so this is
always local-only and never something CI can hit:

```bash
rm -f src_rebuild/lib/Release/*.lib
```

It is also why a 0-byte `bin/<cfg>/JERICHO.exe` can sit in the tree looking
like a mystery: the link failed, and the empty file is what the linker left
behind.

## The release profile

A release **contains** exactly five modules: `carhacks`, `crumple`, `mp` and
`pedhacks` compiled in, and `bake` as a runtime addon (`bake.dll`/`bake.so`). That is
a **build** property, not just an activation one —
`JERICHO_RELEASE_MODS` (near the top of `src_rebuild/premake5.lua`) names the set,
and the Release configuration applies it in three places so they cannot drift:

- the generated registry (`JERICHO/gen/jer_registry.c`) carries a second table
  under `#ifdef JERICHO_RELEASE_MODS`, so a release registers only the four
  compiled-in ones (bake is a runtime addon, so it has no registry entry);
- the link set is per configuration — Dev/`Release_dev` link every module,
  `Release` links just those four;
- a Release-only mirror pass drops the other `JERICHO/MODS/<id>` folders from
  `bin/Release`, and a Release-only post-build DELETES the mirrored
  `CONFIG/modlist.ini`, so a release cannot replace a player's own module toggles;
  with no modlist each module runs from its `mod.toml` `default-enabled`, which the
  generated registry bakes in (carhacks, mp and pedhacks on, crumple off; bake's
  manifest says off).

`gaildrv2` and `bake` are additionally dropped from every mirror
(`JER_MIRROR_EXCLUDE` in `src_rebuild/premake5.lua`). `gaildrv2` is not a
submodule of this tree; the exclude key stays so a local checkout at that path
is not mirrored. `bake` is fetched as a release mod, but its folder is dropped
and the mirror restores only its `mod.toml`; the addon build and packaging then
add `bake.dll`/`bake.so` and the bake tools, so a released tree carries the
module without any Driver 1 data. The baked Driver 1 car data lives in
`JERICHO/MODS/carhacks/D1CARS` (carhacks owns it); a generated folder is stripped
from every mirror too (`JER_MIRROR_STRIP`), because it is derived from the player's
own copyrighted Driver 1 files. `MIAMI.RAW` is written there by the bake from
the PNGs under `assets/portraits`, and it is stripped with the rest of the folder.

A **dev** build is unchanged: it compiles and mirrors every installed module, and
the repo's own `JERICHO/CONFIG/modlist.ini` pins every installed module
explicitly — the shipped ones (and crumple) on, the rest off, so nothing runs
unannounced (absence used to mean "silently on"). Local development is free to
differ; the frontend's Options → JERICHO rewrites the file on toggle.

So a locally built `Release` and a CI `Release` agree (five modules; `gaildrv2`
is not in this tree); it is `Release_dev` that differs, carrying every module
that is present.

### Where a deep module's compiled output lives

Inside the module's own folder, not in `bin/<cfg>`:

```text
JERICHO/MODS/<id>/lib/<config>/<platform>/mod_<id>.lib
JERICHO/MODS/<id>/obj/<config>/<platform>/
```

Scoped by configuration *and* platform, because the file is called
`mod_<id>.lib` in every one of them: a single shared path lets one
configuration's library be linked into another's build — which it did, and it
only failed loudly because `Release_dev` and `Release` disagree about the C
runtime. `bin/<cfg>` never separated x86 from x64 either, which is the other half
of the same trap. The post-build mirror that copies `JERICHO/` next to the exe
drops `lib/`, `obj/` and the linker/debug artefacts on the way through, so a
shipped tree carries a module's source and its manifest but no build output. A
runtime addon's `<id>.dll` is game data and no rule there touches it.

## The version

`JERICHO_BUILD_VERSION` is chosen in `premake5.lua` (`jer_version_defines`) and
stamped into the generated project. Re-run premake after a commit or tag — a
rebuild alone keeps the previous string.

An exact `v*` tag on HEAD wins: premake strips the leading `v`, so the binary
and the boot log say `0.14.0`, not `v0.14.0`. Off the tag, the build reports
`JERICHO_BASE_VERSION` in `premake5.lua` (`0.14.3`) — this line — not `0.14.0`
from the previous release. Release tags are spelled `v0.9.0` because the
workflow triggers on `v*` — the repo's older REDRIVER2 tags carry no prefix
at all.

The string is hashed into mp's build identity (`gameBuild` in `mp_proto.h`), so
two peers on different builds refuse each other. That is the point of bumping it.

To cut one:

```bash
git tag -a v0.9.0 -m "JERICHO 0.9.0"
git push origin v0.9.0
```

Before tagging, the `## vX.Y.Z` section in `CHANGELOG.md` must open with a short
plain paragraph that summarises every change in that release. The sections below
it hold the details. That first paragraph is what a player should be able to
read to know what the release contains.

Watch the tag land *after* the fixes it should contain: the tag triggers a
permanent, public release, not a rebuild of a previous one.

