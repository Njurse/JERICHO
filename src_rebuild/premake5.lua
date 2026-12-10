-- premake5.lua

require "premake_modules/usage"
require "premake_modules/emscripten"
require "premake_modules/vscode"

IS_ANDROID = (_ACTION == "androidndk")

------------------------------------------

newoption {
   trigger     = "raspberry-pi",
   description = "adds specific define for compiling on Raspberry Pi"
}

-- JERICHO module model:
--   * Deep mods (source-level patches of game internals — crumple, d2pl,
--     sandbox, antfarm, levelhacks) are COMPILED IN: premake auto-scans
--     JERICHO/MODS (a folder counts when it has a mod.toml WITHOUT
--     runtime = "dll") and links each into the game. MSVC cannot import
--     game data globals into a DLL without dllimport, so these cannot be
--     external plugins.
--   * API addons (mod.toml declares runtime = "dll") are built separately
--     by premake5_mods.lua into DLLs and loaded by the runtime loader
--     (jer_loader.c) — the game exe is never rebuilt for them.
-- No mod list is maintained anywhere: both pipelines auto-scan.
require "premake_modules/jericho_mods"

-- ---------------------------------------------------------------------------
-- A mod that is not there must never turn into a smaller game.
--
-- mp, carhacks, crumple and bake are their own repositories, listed in
-- JERICHO/MODS/mods.json. When one is not fetched, its folder
-- is missing or empty, jericho_scan_mods() simply returns fewer ids, and the
-- build succeeds -- with a registry, a mirror and an exe that quietly lack a
-- chunk of the game. That is a hard error here instead, naming the command
-- that fixes it. gaildrv2 is not on this list: it is no longer a submodule
-- (hibernated). bake (formerly d1cars) is a release mod the core suite needs,
-- so it is required.
--
-- jer_required_mods.h repeats the check at COMPILE time, so an IDE or msbuild
-- run that skips premake still cannot produce a smaller game.
local JERICHO_REQUIRED_MODS = { "mp", "carhacks", "crumple", "bake" }

for _, req in ipairs(JERICHO_REQUIRED_MODS) do
	local path = string.format("../JERICHO/MODS/%s/mod.toml", req)
	local manifest = io.open(path, "r")

	if not manifest then
		error(string.format(
			"%s is its own repository and was not fetched; run:\n" ..
			"    python tools/fetch_mods.py %s\n" ..
			"the game does not build without it (a missing mod must not silently " ..
			"build a smaller game)", req, req), 0)
	end

	manifest:close()
end

-- Deep (compiled-in) modules: every installed mod that is NOT a DLL addon
-- and NOT a data pack.
JERICHO_COMPILED_MODS = {}
-- Optional out-of-tree mods: their own repos, not part of the superproject and
-- NOT compiled even when the folder is present, unless opted in with
-- JERICHO_WITH_<ID>=1 (e.g. JERICHO_WITH_D2PL=1). d2pl is not release-ready.
-- Re-add later as an entry in JERICHO/MODS/mods.json.
JERICHO_OPTIONAL_MODS = { d2pl = true }

local function jericho_optional_enabled(id)
	-- default ON when the mod folder is installed (dev tree); JERICHO_WITH_<ID>=0 opts out.
	-- Release builds still only carry JERICHO_RELEASE_MODS, so d2pl never ships by accident.
	local v = os.getenv("JERICHO_WITH_" .. id:upper())
	return v == nil or v == "" or v ~= "0"
end

for _, id in ipairs(jericho_scan_mods()) do
	if JERICHO_OPTIONAL_MODS[id] and not jericho_optional_enabled(id) then
		print("JERICHO: skipping optional mod " .. id .. " (set JERICHO_WITH_" .. id:upper() .. "=1 to build it)")
	elseif not jericho_is_dll_addon(id) and not jericho_is_data_mod(id) then
		table.insert(JERICHO_COMPILED_MODS, id)
	end
end

-- Modules a RELEASE build pre-includes.
--
-- A DEV build compiles every installed mod -- that is what lets a mod be worked
-- on -- but a release ships only the pre-included set, so a person who downloads
-- JERICHO gets the game and a small, legible mod list rather than every
-- experimental module at once. The rest still live in the tree and still build
-- for dev; they are distributed separately (a mod-repo release).
--
-- The set is applied PER CONFIGURATION, not per generation: the `Release`
-- configuration compiles/links/mirrors only these, while `Release_dev` keeps
-- everything. So one `premake5 vs2019` produces both a full dev build and a
-- trimmed release build, and neither needs its own checkout.
JERICHO_RELEASE_MODS = {
	carhacks   = true,	-- vehicle unlock + cross-city car imports (imported by mp)
	crumple    = true,	-- vehicle deformation + wheel-damage physics
	mp         = true,	-- LAN multiplayer (owns the take-a-ride Single Player / Multiplayer prompt)
	bake     = true,	-- Driver 1 car shapes/cosmetics: the five D1 car-data cities
	pedhacks   = true,	-- JMPPED pedestrian asset pipeline (archive lifecycle + contract)
	-- fulltwist is deliberately NOT here. It is a deep (compiled-in) module
	-- distributed through the official mod repo, not bundled with a release:
	-- players who want it install it from Options -> JERICHO -> Mods -> Mod Repo.
	-- Release_dev still compiles it in for development.
	-- cainescrossfire is NOT here either: a separate project with its own repo
	-- (JERICHO-Mod-CainesCrossfire), not ready for players. Dev builds only.
}

-- true when id is pre-included in a release build.
function jericho_is_release_mod(id)
	return JERICHO_RELEASE_MODS[id] == true
end

-- Generate JERICHO/gen/jer_registry.c listing the compiled-in modules.
-- The game project compiles this file; it declares each module's entry
-- (extern "C" so C modules link cleanly against the C++ game) and exposes
-- the id->entry table the runtime walks at boot alongside the loader.
-- `default-enabled` for one module, fail-closed to match the runtime loader
-- (jer_loader.c): a module is OFF unless its mod.toml explicitly says
-- `default-enabled = true`. An absent key must never silently turn a module on
-- (that is how collisiondevil/cainescrossfire/d2pl ran unannounced).
local function jericho_mod_default_enabled(m)
	local defaultEnabled = 0
	local toml = io.open(string.format("../JERICHO/MODS/%s/mod.toml", m), "r")

	if toml then
		local line = toml:read("*l")

		while line do
			-- Strip '#' comments first: a commented-out
			-- `# default-enabled = true` must not enable the module.
			local code = line:gsub("#.*$", "")
			local v = code:match("default%-enabled%s*=%s*[\"']?(%w+)[\"']?")

			if v == "true" or v == "1" or v == "enabled" then
				defaultEnabled = 1
			elseif v == "false" or v == "0" or v == "disabled" then
				defaultEnabled = 0
			end

			line = toml:read("*l")
		end

		toml:close()
	end

	return defaultEnabled
end

-- Table order for jer_registry.c. The scan in jericho_scan_mods() is
-- alphabetical, which put the release rows out as carhacks, crumple, mp,
-- pedhacks — mp and pedhacks last. This prefix matches jerCoreOrder in
-- jer_manager.c (carhacks, pedhacks, mp) and then the other release mods.
-- bake is a runtime DLL, so it is not in the compiled list; the name is
-- here so the prefix stays the same list the runtime uses. Anything not
-- named keeps its scan order behind the prefix.
local JERICHO_TABLE_ORDER = { "carhacks", "pedhacks", "mp", "bake", "crumple" }

local function jericho_order_mods(mods)
	local head = {}
	local tail = {}
	local seen = {}

	for _, id in ipairs(JERICHO_TABLE_ORDER) do
		for _, m in ipairs(mods) do
			if m == id and not seen[m] then
				table.insert(head, m)
				seen[m] = true
			end
		end
	end

	for _, m in ipairs(mods) do
		if not seen[m] then
			table.insert(tail, m)
		end
	end

	for _, m in ipairs(tail) do
		table.insert(head, m)
	end

	return head
end

-- Write one registry table + its count for the given module set.
local function jericho_write_registry_table(f, mods)
	f:write("extern const JER_REGISTRY_ENTRY jer_registry_modules[] = {\n")

	if #mods == 0 then
		f:write("\t{ NULL, NULL, 0 },\n")
	end

	for _, m in ipairs(mods) do
		f:write(string.format("\t{ \"%s\", jer_module_%s_entry, %d },\n",
			m, m, jericho_mod_default_enabled(m)))
	end

	f:write("};\n")
	f:write(string.format("extern const int jer_registry_module_count = %d;\n", #mods))
end

local function jericho_generate_registry(mods)
	local dir = "Game/C/JERICHO/gen"
	local f

	os.mkdir(dir)

	f = io.open(dir .. "/jer_registry.c", "w")

	f:write("/* generated by premake5.lua -- do not edit */\n")
	f:write("#include \"jericho.h\"\n\n")
	f:write("#ifdef __cplusplus\nextern \"C\" {\n#endif\n")

	-- Declare EVERY installed module's entry. Only the selected set is REFERENCED,
	-- so a release build (which links only JERICHO_RELEASE_MODS) leaves the rest
	-- declared-but-unused -- which is exactly what a trimmed link needs, and why
	-- the whole scan does not have to change.
	for _, m in ipairs(mods) do
		f:write(string.format("void jer_module_%s_entry(JERICHO_CONTEXT* ctx);\n", m))
	end

	f:write("\n")

	-- A RELEASE build (JERICHO_RELEASE_MODS defined at compile) carries only the
	-- pre-included modules; every other build carries them all. The DEFINE is set
	-- on the Release configuration of the game project, and the JERICHO project
	-- links the same subset, so the table and the link always agree.
	-- Declarations stay in scan order. The tables are suite-first: alphabetical
	-- scan order is not the load order.
	local ordered = jericho_order_mods(mods)
	local releaseMods = {}

	for _, m in ipairs(ordered) do
		if jericho_is_release_mod(m) then
			table.insert(releaseMods, m)
		end
	end

	f:write("#ifdef JERICHO_RELEASE_MODS\n")
	jericho_write_registry_table(f, releaseMods)
	f:write("#else\n")
	jericho_write_registry_table(f, ordered)
	f:write("#endif\n")
	f:write("#ifdef __cplusplus\n}\n#endif\n")
	f:close()
end

jericho_generate_registry(JERICHO_COMPILED_MODS)


-- No release modlist is generated any more. A release ships WITHOUT a
-- CONFIG/modlist.ini, because an install over an existing one would replace the
-- player's own module toggles, and an archive cannot ask. With no modlist every
-- module resolves from its own mod.toml `default-enabled` (which jer_registry.c
-- below bakes in), so those values are the shipped defaults: carhacks and mp on,
-- crumple off. The frontend's Options -> JERICHO creates the file on the first
-- toggle, and from then on it is the player's.

-- Common include dirs/defines for anything that includes the game headers.
local function jer_game_includedirs()
   includedirs {
      "Game",
      "Game/C",
      "Game/C/JERICHO/include",
   }

   if os.target() == "emscripten" then
      includedirs {
         OPENAL_DIR.."/include",
         JPEG_DIR.."/",
      }
   end

   if os.target() == "windows" then
      includedirs {
         SDL2_DIR.."/include",
         OPENAL_DIR.."/include",
         JPEG_DIR.."/",
      }
   end

   if os.target() == "linux" then
      includedirs {
         "/usr/include/SDL2",
         OPENAL_DIR.."/include",
         JPEG_DIR.."/",
      }
   end
end

-- The build's identity: the app version, the commit and the build stamp. Every target
-- that reports it gets these - JERICHO_runtime (its boot banner) and the exe (the
-- frontend's version readout, which must not fall back to "unknown").
local function jer_version_defines()
   -- deterministic JERICHO build version: the exact v* tag when HEAD sits on
   -- one, otherwise JERICHO_BASE_VERSION (each exe release = a new JERICHO
   -- version).
   --
   -- Release tags are spelled v0.9.0 so that GitHub Actions publishes them --
   -- the workflow triggers on `v*` and the repo's older REDRIVER2 tags carry
   -- no prefix at all. The version the game reports strips that leading "v",
   -- so the binary says "0.9.0", not "v0.9.0".
   local null = (os.target() == "windows") and "2>nul" or "2>/dev/null"

   -- one line of a git command's output, or "" when git cannot answer
   local function git(cmd)
      local s = ""
      local f = io.popen(cmd .. " " .. null)
      if f then
         s = f:read("*l") or ""
         f:close()
      end
      return (s:gsub("%s+$", ""))
   end

   -- The APP version. An exact v* tag on HEAD wins unchanged: the leading "v"
   -- is stripped, so a release build says "0.13.11", not "v0.13.11".
   -- Off the tag, the build reports JERICHO_BASE_VERSION. That is this line
   -- (0.13.11), not the previous release (0.13.10) and not a shortened name from
   -- an older tag. Once HEAD is the v0.13.11 tag, the exact-match path names
   -- the release and this fallback is unused.
   -- --match "v*": only RELEASE tags name a version; a checkpoint/... tag must
   -- never become the window title (it once read "checkpoint/getrdun-...").
   -- Stamped when premake generates the project, not at compile time. Re-run
   -- premake after a commit or tag or the exe keeps the previous string.
   local JERICHO_BASE_VERSION = "0.14.2"
   local desc = git("git describe --tags --exact-match --match \"v*\" HEAD"):gsub("^v", "")
   if desc == "" then
      desc = JERICHO_BASE_VERSION
   end
   defines { ("JERICHO_BUILD_VERSION=\"%s\""):format(desc) }

   -- The commit on its own. git describe only carries a hash when the build is
   -- AHEAD of a tag, so a release built exactly on a tag would otherwise have no
   -- hash anywhere - and "which commit is this?" is the first thing anyone asks.
   local hash = git("git rev-parse --short HEAD")
   if hash == "" then
      hash = "unknown"
   end
   defines { ("JERICHO_GIT_HASH=\"%s\""):format(hash) }

   -- When this project was generated, which for a CI build is the build itself.
   -- Reported by the boot banner (dev builds) and the frontend's version toast.
   defines { ("JERICHO_BUILD_TIME=\"%s\""):format(os.date("%d %b %Y %H:%M")) }
end

local function jer_common_defines()
   defines { GAME_REGION }
   defines { "BUILD_CONFIGURATION_STRING=\"%{cfg.buildcfg}\"" }

   jer_version_defines()
end

table.insert(premake.option.get("os").allowed, { "emscripten", "Emscripten" })

------------------------------------------

-- you can redefine dependencies
SDL2_DIR = os.getenv("SDL2_DIR") or "dependencies/SDL2-2.30.2"
OPENAL_DIR = os.getenv("OPENAL_DIR") or "dependencies/openal-soft-1.23.1-bin"
JPEG_DIR = os.getenv("JPEG_DIR") or "dependencies/jpeg-9d"

WEBDEMO_DIR = os.getenv("WEBDEMO_DIR") or "../../web_demo@/"	-- FIXME: make it better
RED2_DIR = os.getenv("RED2_DIR") or "../../data@/"
WEBSHELL_PATH = "../platform/Emscripten"	-- must be relative to makefile path (SADLY)

GAME_REGION = os.getenv("GAME_REGION") or "NTSC_VERSION" -- or PAL_VERSION
GAME_VERSION = os.getenv("APPVEYOR_BUILD_VERSION") or nil

if not (GAME_REGION == "NTSC_VERSION" or GAME_REGION == "PAL_VERSION") then
    error("'GAME_REGION' should be 'NTSC_VERSION' or 'PAL_VERSION'")
end

------------------------------------------
	
workspace "JERICHO"
	if _ACTION ~= "vscode" then
		if os.target() == "emscripten" then
    		location "build_web"
		else
    		location "build"
		end
	else
		-- setup VSCode generator settings
		vscode_makefile "build"
		vscode_launch_cwd ("${workspaceRoot}/../data")
		--vscode_launch_environment {	}
	end

    configurations { "Debug", "Release", "Release_dev" }
	
    defines { VERSION } 
	
	if os.target() == "emscripten" then
		platforms { "emscripten" }
	
		buildoptions {
			"-s USE_SDL=2",
			"-s USE_LIBJPEG=1",
			--"-s USE_WEBGL2=1",
			"-Wno-c++11-narrowing",
			"-Wno-constant-conversion",
			"-Wno-writable-strings",
			"-Wno-unused-value",
			"-Wno-switch",
			"-Wno-shift-op-parentheses",
			"-Wno-parentheses",
			"-Wno-format",
		}

		linkoptions  { 
			"-s TOTAL_MEMORY=1073741824",
			"-s USE_SDL=2",
			"-s USE_LIBJPEG=1",
			"-s FULL_ES2=1",
			--"-s USE_WEBGL2=1",
			"-s ASYNCIFY=1",
			"-s ALLOW_MEMORY_GROWTH=1",
			"-s GL_TESTING=1",
			("--shell-file " .. WEBSHELL_PATH .. "/shell.html"),
			("--preload-file " .. WEBDEMO_DIR),
			("--preload-file " .. RED2_DIR),
			"-s 'EXPORTED_RUNTIME_METHODS=[\"ccall\", \"writeArrayToMemory\"]'",
			"-s 'EXPORTED_FUNCTIONS=[\"_main\", \"_malloc\"]'"
		}
		
		filter { "kind:*App" }
			targetextension ".html"
			
		postbuildcommands {
			"{COPY} " .. WEBSHELL_PATH .. "/style.css %{cfg.buildtarget.directory}",
			"{COPY} " .. WEBSHELL_PATH .. "/lsfs.js %{cfg.buildtarget.directory}"
		}

	elseif IS_ANDROID then		
		system "android"
		shortcommands "On"
		
		platforms {
			"android-arm", "android-arm64"
		}
		
		disablewarnings {
			"c++11-narrowing",
			"constant-conversion",
			"writable-strings",
			"unused-value",
			"switch",
			"shift-op-parentheses",
			"parentheses",
			"format",
		}
		
		buildoptions {
			"-fpermissive",
			"-fexceptions",
			"-pthread",
		}
		
		linkoptions {
			"--no-undefined",
			"-fexceptions",
			"-pthread",
			
			"-mfloat-abi=softfp",	-- force NEON to be used
			"-mfpu=neon"
		}

		filter "platforms:*-x86"
			architecture "x86"

		filter "platforms:*-x64"
			architecture "x64"

		filter "platforms:*-arm"
			architecture "arm"

		filter "platforms:*-arm64"
			architecture "arm64"
	else
		platforms { "x86", "x64" }
	end
	
	startproject "JERICHO"
	
	configuration "raspberry-pi"
		defines { "__RPI__" }

	filter "system:Linux"
		buildoptions {
            "-Wno-narrowing",
			"-Wno-endif-labels",
			"-Wno-write-strings",
			"-Wno-format-security",
			"-Wno-unused-result",
            "-fpermissive"
        }
		
		cppdialect "C++11"

	-- Fortify the Linux release builds.
	--
	-- _FORTIFY_SOURCE turns the libc string/IO routines into their __*_chk forms,
	-- so a write that does not fit a fixed buffer ABORTS (and, for the calls whose
	-- contract includes a buffer size - realpath is the one that bit us - it aborts
	-- even when the write itself would have been small). Without it the same bug
	-- silently corrupts memory instead, which is why this class of defect could sit
	-- in the tree for years: Debian 13 / Ubuntu 24.10+ gcc enable _FORTIFY_SOURCE
	-- in a normal build, but the ubuntu-22.04 CI image does not, so the LINUX
	-- RELEASE we published looked healthy while a local Linux build died at the
	-- frontend menu background.
	--
	-- Building with it here means the CI Linux job sees the same libc checks the
	-- people downloading the Linux build do. The cost is deliberate: a remaining
	-- overflow now aborts a Linux user's game loudly instead of corrupting it
	-- quietly. If that trade is ever unwanted, scope this filter to a CI-only
	-- configuration rather than deleting it.
	--
	-- Debug is excluded on purpose: fortify needs -O1 or better, and at -O0 glibc
	-- only emits "#warning _FORTIFY_SOURCE requires compiling with optimization".
	-- The -U comes first in case a distro's gcc already defines it (redefinition).
	filter { "system:Linux", "configurations:Release or Release_dev" }
		buildoptions { "-U_FORTIFY_SOURCE", "-D_FORTIFY_SOURCE=2" }

	filter {"system:Linux", "platforms:x86"}
		buildoptions { "-m32" }
		linkoptions { "-m32" }

	filter "system:Windows"
		disablewarnings { "4996", "4554", "4244", "4101", "4838", "4309" }

    filter "configurations:Debug"
        defines { 
            "_DEBUG", 
	        "DEBUG"
        }
        symbols "On"

    filter "configurations:Release"
        defines {
            "NDEBUG",
        }
		
	filter "configurations:Release_dev"
        defines {
            "NDEBUG",
            "JER_DEV_BUILD",
        }
        symbols "On"
        
if os.target() == "windows" then
	include "premake_libjpeg.lua"
end

-- font tool
if os.target() ~= "emscripten" then
	include "premake5_font_tool.lua"
end

-- JERICHO mod-host tooling: generates exports.def from the linker map so
-- mod DLLs can link against the game exe's symbols (see tools/gen_exports).
project "gen_exports"
	kind "ConsoleApp"
	language "c"
	files { "tools/gen_exports/**.c" }
	targetdir "bin/%{cfg.buildcfg}"

-- Psy-Cross layer
include "premake5_psycross.lua"



-- game iteslf
-- JERICHO runtime + compiled-in modules -----------------------------------
project "JERICHO_runtime"
	kind "StaticLib"
	language "c++"

	jer_common_defines()

	includedirs {
		"Game/C/JERICHO/include",
		"Game/C/JERICHO/src",
	}

	files {
		"Game/C/JERICHO/include/**.h",
		"Game/C/JERICHO/src/**.c",
		"Game/C/JERICHO/src/**.h",
	}

	targetdir "bin/%{cfg.buildcfg}"

	filter "system:Windows"
		disablewarnings { "4996", "4244", "4018", "4267" }

	filter "system:linux"
		buildoptions { "-Wno-unused-parameter" }

for _, JER_MOD in ipairs(JERICHO_COMPILED_MODS) do
	filter {}	-- reset any leaked filter (old premake leaks across project())

	local JER_DIR = jericho_mod_dir(JER_MOD)

	project ("mod_" .. JER_MOD)
		kind "StaticLib"
		language "c++"

		jer_common_defines()
		jer_game_includedirs()

		uses {
			"PsyCross",
		}

		files {
			(JER_DIR .. "/**.c"),
			(JER_DIR .. "/**.h"),
		}

		includedirs {
			JER_DIR,
			(JER_DIR .. "/.."),  -- sibling module roots: a source in a subfolder (ai/,
			                     -- weapons/) includes its own module header by plain name
		}

		-- A mod's compiled output belongs WITH the mod, not in bin/<cfg> next to the
		-- exe. The folder then carries what it takes to load it, the module list in
		-- bin/ stops being a second copy that drifts from the build tree, and a
		-- distributed mod folder is self-contained.
		--
		-- Scoped per configuration AND platform, as bin/<cfg> was: the file is called
		-- mod_<id>.lib in every configuration, so a single path would let one
		-- configuration's library be linked into another's build - which it did, and
		-- the link failed loudly only because Release_dev and Release disagree about
		-- the C runtime. bin/<cfg> never separated x86 from x64 either, which is how
		-- an x86 library poisons an x64 link (LNK4272). The mirror below drops this
		-- output again on its way into bin/ - build artefacts are not game data.
		targetdir (JER_DIR .. "/lib/%{cfg.buildcfg}/%{cfg.platform}")
		objdir (JER_DIR .. "/obj/%{cfg.buildcfg}")

		filter "system:Windows"
			disablewarnings { "4996", "4244", "4018", "4267", "4101", "4013" }

		filter "system:linux"
			buildoptions { "-Wno-unused-parameter", "-Wno-unused-variable" }

		-- the game compiles all C as C++ (headers rely on C++ struct-tag
		-- rules); modules must match
		filter { "files:**.c", "files:**.C" }
			compileas "C++"
end

filter {}	-- reset any leaked filter (old premake leaks across project())

project "JERICHO"
    kind "WindowedApp"

    language "c++"
    targetdir "bin/%{cfg.buildcfg}"

    jer_version_defines()

    -- The Linux RELEASE binary must not be named exactly "JERICHO".
    --
    -- The runtime tree the game reads is <root>/JERICHO (main.c calls
    -- jer_init("JERICHO")), and the post-build mirror lays it down inside the
    -- target directory. A file and a directory cannot share a name, so with the
    -- binary at bin/<cfg>/JERICHO the mirror's `mkdir -p .../JERICHO/MODS` failed
    -- with "Not a directory" -- and the Linux package therefore shipped with no
    -- MODS, CONFIG or CORE at all, for as long as the mirror has existed. Windows
    -- never saw it because the executable is JERICHO.exe, and the dev configs
    -- (JERICHO_dev / JERICHO_dbg) do not collide either, so their names - which the
    -- rigs and launchers use - are deliberately left alone.
    --
    -- Lowercase is enough: on a case-sensitive filesystem `jericho` and the
    -- `JERICHO/` tree sit side by side in one directory.
    filter { "system:linux", "configurations:Release" }
        targetname "jericho"
    filter {}

    includedirs { 
        "Game", 
        "Game/C/JERICHO/include",
    }
	
	uses { 
		"PsyCross",
	}

    defines { GAME_REGION }
	defines { "BUILD_CONFIGURATION_STRING=\"%{cfg.buildcfg}\"" }

    links { "JERICHO_runtime" }
    dependson { "JERICHO_runtime" }

	-- Mod links, PER CONFIGURATION. A dev/debug build compiles in EVERY installed
	-- mod; a release pre-includes only JERICHO_RELEASE_MODS (the table near the
	-- top). Both sets are written as positive filters on purpose: a `not Release`
	-- filter and an unconditional loop both mis-resolved in this premake build and
	-- dropped the DEV links entirely (a release-only link set), where enumerating
	-- the configurations is unambiguous. removeLinks does not exist here either.
	filter "configurations:Debug or Release_dev"
		for _, JER_MOD in ipairs(JERICHO_COMPILED_MODS) do
			links { ("mod_" .. JER_MOD) }
			dependson { ("mod_" .. JER_MOD) }
		end

	filter "configurations:Release"
		for _, JER_MOD in ipairs(JERICHO_COMPILED_MODS) do
			if jericho_is_release_mod(JER_MOD) then
				links { ("mod_" .. JER_MOD) }
				dependson { ("mod_" .. JER_MOD) }
			end
		end
	filter {}

	-- GNU ld resolves static archives in ONE pass, so library order is the
	-- whole contract: the mods reference JERICHO and the game references the
	-- mods, so neither "mods first" nor "JERICHO first" is right - and when the
	-- order is wrong nothing warns you, you just get "undefined reference to
	-- jer_anim_aim_diff" from the last link step. Ask ld to rescan the set
	-- instead of hand-ordering it. MSVC tolerates the order, so it is left
	-- exactly as it was.
	filter "system:linux"
		linkgroups "On"
	filter {}

	filter {}	-- reset before the unfiltered settings below

	if GAME_VERSION ~= nil then
		local resVersion = string.gsub(GAME_VERSION, "%.", ",")
		defines{ "GAME_VERSION_N=\""..GAME_VERSION.."\"" }
		defines{ "GAME_VERSION_RES="..resVersion.."" }
	end

    files {
        "Game/**.h",
        "Game/**.c",
        "Game/C/JERICHO/gen/jer_registry.c",
    }

    -- the JERICHO SDK has its own project; don't double-compile it here
    excludes {
        "Game/C/JERICHO/src/**.c",
        "Game/C/JERICHO/src/**.h",
        "Game/C/JERICHO/include/**.h",
        "Game/C/JERICHO/test/**.c",
    }

    filter {"system:Windows or linux or platforms:emscripten"}
        --dependson { "PsyX" }
        links { "jpeg" }
				
		files {
			"utils/**.h",
			"utils/**.cpp",
			"utils/**.c",
			"redriver2_psxpc.cpp",
		}
		
	filter "platforms:emscripten"
	    includedirs { 
			OPENAL_DIR.."/include",
			JPEG_DIR.."/",
        }
		files { 
            "platform/Emscripten/*.cpp",
        }

    filter "system:Windows"
		entrypoint "mainCRTStartup"
		
		files { -- TEMP
			"platform/Emscripten/*.h",
			"platform/Emscripten/*.css",
			"platform/Emscripten/*.html", 
        }
		
        files { 
            "platform/Windows/resource.h", 
            "platform/Windows/Resource.rc", 
            "platform/Windows/main.ico" 
        }

        includedirs { 
            SDL2_DIR.."/include",
            OPENAL_DIR.."/include",
			JPEG_DIR.."/",
        }

        links { 
            "opengl32",
            "SDL2", 
            "OpenAL32",
        }

    filter {"system:Windows", "platforms:x86"}
        libdirs { 
            SDL2_DIR.."/lib/x86",
            OPENAL_DIR.."/libs/Win32",
        }

    filter {"system:Windows", "platforms:x64"}
        libdirs { 
            SDL2_DIR.."/lib/x64",
            OPENAL_DIR.."/libs/Win64",
        }

    filter "system:Windows"
        linkoptions {
			"/SAFESEH:NO", -- Image Has Safe Exception Handers: No. Because of openal-soft
			"/MAP", -- linker map: gen_exports turns it into exports.def
			"/DEF:..\\exports.def", -- export every game symbol so mod DLLs can link
        }
        
    filter "system:linux"
        includedirs {
            "/usr/include/SDL2"
        }

        links {
            "GL",
            "openal",
            "SDL2",
            "dl",
        }

        -- export every game symbol so dlopen'd mod .so files can link
        linkoptions {
            "-Wl,--export-dynamic",
        }

    filter "configurations:Debug"
		targetsuffix "_dbg"
        defines { 
            "DEBUG_OPTIONS",
            "COLLISION_DEBUG",
			"CUTSCENE_RECORDER"
         }
		 symbols "On"

	filter "configurations:Release"
        optimize "Speed"
        -- A release pre-includes only JERICHO_RELEASE_MODS: this define trims the
        -- generated registry (Game/C/JERICHO/gen/jer_registry.c) to the same set
        -- the link filter above uses. A dev build (no define) keeps them all.
        --
        -- JERICHO: this config defines DEBUG_OPTIONS too. It used to not, so a
        -- Release build silently lacked the engine's debug surface -- the Debug
        -- Options pause submenu and its handlers, the free-camera exemption, the
        -- -startpos override, the collision-debug draw, the ghost road plane and
        -- the frontend version stamp -- and it also lacked the boot options, until
        -- those were un-gated in main.c. Two builds that differ in what they can do
        -- behave differently, which is what "it works on dev but not on release"
        -- turned out to be. The module SET is still trimmed by the define above;
        -- the debug surface is not.
        --
        -- The one thing a release DOES keep out is the stock Debug Options pause
        -- submenu: pause.c guards that menu entry on
        -- (DEBUG_OPTIONS && !JERICHO_RELEASE_MODS), so players do not get a
        -- right-way-up / free-camera / collision-debug menu, while everything the
        -- flag enables elsewhere (and every boot option) is present.
        defines { "JERICHO_RELEASE_MODS", "DEBUG_OPTIONS" }
		
	filter "configurations:Release_dev"
		targetsuffix "_dev"
        defines { 
            "DEBUG_OPTIONS",
            "COLLISION_DEBUG",
			"CUTSCENE_RECORDER"
        }
        optimize "Speed"

    filter { "files:**.c", "files:**.C" }
        compileas "C++"

    -- JERICHO is a self-contained framework folder (MODS + CONFIG) that
    -- ships next to the exe, so the runtime finds it from the game's
    -- working directory (which the game resolves everything from, same as
    -- gDataFolder). The repo copy is the source of truth; this mirrors it
    -- into the build. Post-build commands run from the project dir
    -- (build/), so the repo root is two levels up.
    -- MODS is always mirrored; CONFIG is only seeded when missing, so
    -- runtime changes to modlist.ini / module settings survive rebuilds.
    filter { "system:Windows" }
        postbuildcommands {
            -- /EXCLUDE: a mod checkout's .git is a whole repository; never copy it
            -- (the per-mod cleanup below would only delete it again). Also
            -- carhacks/D1CARS (see JER_MIRROR_STRIP): play-time bake data, listed
            -- in mirror_exclude.txt so dest is neither overwritten nor deleted.
            "xcopy /E /I /Y /EXCLUDE:..\\mirror_exclude.txt \"..\\..\\JERICHO\\MODS\" \"%{cfg.buildtarget.directory}JERICHO\\MODS\"",
            -- d2pl is a junction under JERICHO/MODS (source in JERICHO/d2pl): the recursive xcopy above
            -- fails on it ("The directory is not empty") whenever dest exists and leaves stale files, so copy it
            -- with robocopy (exit codes below 8 are success; `cmd /c exit 0` resets the errorlevel for MSBuild).
            "if exist \"..\\..\\JERICHO\\MODS\\d2pl\\mod.toml\" (robocopy \"..\\..\\JERICHO\\MODS\\d2pl\" \"%{cfg.buildtarget.directory}JERICHO\\MODS\\d2pl\" /E /XD .git obj lib /NFL /NDL /NJH /NJS /NP & cmd /c exit 0)",
            "if not exist \"%{cfg.buildtarget.directory}JERICHO\\CONFIG\" xcopy /E /I \"..\\..\\JERICHO\\CONFIG\" \"%{cfg.buildtarget.directory}JERICHO\\CONFIG\"",
            -- modlist.ini is the single source of truth for which modules run, but the
            -- seeded-once CONFIG copy above meant a repo-side edit to it never reached
            -- bin/ - which is how a module could sit 'enabled=0' there while the repo
            -- said 1. /D copies only when the repo's is newer, so those edits land while
            -- a toggle made at runtime in bin/ still survives a rebuild.
            "xcopy /Y /D \"..\\..\\JERICHO\\CONFIG\\modlist.ini\" \"%{cfg.buildtarget.directory}JERICHO\\CONFIG\\modlist.ini\"",
            "copy /Y \"..\\..\\JERICHO\\build_mods.bat\" \"%{cfg.buildtarget.directory}JERICHO\\build_mods.bat\"",
            "copy /Y \"..\\..\\JERICHO\\build_game.bat\" \"%{cfg.buildtarget.directory}JERICHO\\build_game.bat\"",
            "copy /Y \"..\\..\\JERICHO\\build_restart.bat\" \"%{cfg.buildtarget.directory}JERICHO\\build_restart.bat\"",
            "copy /Y \"..\\..\\JERICHO\\build_restart.sh\" \"%{cfg.buildtarget.directory}JERICHO\\build_restart.sh\"",
            -- the shared cross-platform driver + its POSIX twins travel with
            -- the runtime JERICHO so the in-game Compile Mods flow finds them
            -- next to the exe (build_game.bat forwards to build.py).
            "copy /Y \"..\\..\\JERICHO\\build.py\" \"%{cfg.buildtarget.directory}JERICHO\\build.py\"",
            "copy /Y \"..\\..\\JERICHO\\build_game.sh\" \"%{cfg.buildtarget.directory}JERICHO\\build_game.sh\"",
            "copy /Y \"..\\..\\JERICHO\\build_mods.sh\" \"%{cfg.buildtarget.directory}JERICHO\\build_mods.sh\"",
            -- the Driver 1 car/ped bake launchers at the build root, as CI packs them;
            -- a stale copy here still pointed at the retired d1cars module's tools folder.
            "copy /Y \"..\\..\\BAKE_D1_CARS.bat\" \"%{cfg.buildtarget.directory}BAKE_D1_CARS.bat\"",
            "copy /Y \"..\\..\\BAKE_D1_CARS.sh\" \"%{cfg.buildtarget.directory}BAKE_D1_CARS.sh\"",
            "copy /Y \"..\\..\\d1_portraits.py\" \"%{cfg.buildtarget.directory}d1_portraits.py\"",
            "copy /Y \"..\\..\\d1_pc_bake.py\" \"%{cfg.buildtarget.directory}d1_pc_bake.py\"",
            -- The updater, at the build's ROOT next to the exe, so a locally built
            -- install carries exactly what a downloaded one does. The packaging step
            -- used to be the only thing that placed these, which meant bin/<cfg> - the
            -- tree people actually run from - never had an updater. Both spellings, as
            -- the packages carry both: whichever OS the folder is copied to, one fits.
            "copy /Y \"..\\..\\JERICHO\\MODS\\mp\\tools\\pack_lan\\update_jericho.bat\" \"%{cfg.buildtarget.directory}update_jericho.bat\"",
            "copy /Y \"..\\..\\JERICHO\\MODS\\mp\\tools\\pack_lan\\update_jericho.sh\" \"%{cfg.buildtarget.directory}update_jericho.sh\"",
            -- The MOD STORE's helper, same reasoning as the updater above: the store
            -- cannot install without it, and it only sat next to the exe because
            -- someone copied it by hand - so a clean build (and CI) produced a game
            -- whose Mod Repo screen could download nothing. Both spellings.
            "copy /Y \"..\\..\\JERICHO\\CORE\\modstore\\modstore.bat\" \"%{cfg.buildtarget.directory}modstore.bat\"",
            "copy /Y \"..\\..\\JERICHO\\CORE\\modstore\\modstore.sh\" \"%{cfg.buildtarget.directory}modstore.sh\"",
        }

    -- The TOOLS are deliberately NOT mirrored. They are source, not game data: the
    -- game loads the compiled mods and CONFIG/, never a shell script. Mirroring them
    -- put every tool in two places, so a tool run from bin/ was a snapshot that could
    -- silently drift from the repo until someone rebuilt - which is exactly how a
    -- stale copy gets run and blamed. One canonical location:
    -- JERICHO/MODS/<mod>/tools.
    --
    -- One explicit command per mod FOLDER, discovered on disk rather than taken from
    -- JERICHO_COMPILED_MODS: the xcopy is recursive, so it mirrors folders that are
    -- not compiled mods too (combatd2 is one), and those would otherwise keep their
    -- tools/ forever. No cmd wildcard or for-loop syntax to get wrong, and `rd` needs
    -- the `if exist` guard because on a first build there is nothing to remove yet.
    local jer_mirrored_mods = {}
    for _, JER_DIR in ipairs(os.matchdirs("../JERICHO/MODS/*")) do
        table.insert(jer_mirrored_mods, path.getname(JER_DIR))
    end

    -- Modules whose FOLDER is not mirrored into the build.
    --
    -- bake is fetched by the build now (.github/workflows/build.yml runs
    -- tools/fetch_mods.py --release: mp, carhacks, crumple and bake), but its folder still must not land in the build output: it carries
    -- Driver 1 car content (shapes as .obj/.json, textures, LEV/LCF level data) that
    -- must not ride along in a build output or in a package made from one. gaildrv2
    -- is no longer a submodule (hibernated); the exclude key stays so a local
    -- checkout dropped at JERICHO/MODS/gaildrv2 is not mirrored. The recursive
    -- xcopy above mirrors every folder on disk, so without this the WHOLE folder
    -- lands in bin/<cfg>/JERICHO/MODS/. A shipped LAN zip was found carrying 58
    -- bake/gaildrv2 entries for exactly this reason.
    --
    -- The folder is dropped and then restored with only mod.toml (see below), so the
    -- compiled-in module still reports its id, version and author; none of its data ships.
    local JER_MIRROR_EXCLUDE = { bake = true, gaildrv2 = true }

    -- Subfolders of a mod that are generated at PLAY time and must never be
    -- mirrored into dest, and must never be deleted from dest either. carhacks
    -- owns the baked Driver 1 car data (BAKE_D1_CARS writes
    -- JERICHO/MODS/carhacks/D1CARS): the LEV/LCF/RAW and loose portraits come
    -- from the player's own bake. A package ships the PNG inputs under
    -- assets/portraits and the encoder, not this folder. CI also strips
    -- D1CARS from the zip (build.yml) as a belt, so shipping still omits it.
    -- A local Release_dev tree that already has a bake must keep those files
    -- and their timestamps across a rebuild: Windows xcopy excludes them via
    -- mirror_exclude.txt (keep that file in sync with this table); Linux
    -- moves the dest folder aside around the recursive copy, or drops a
    -- folder the copy just created when dest had none.
    local JER_MIRROR_STRIP = { carhacks = { "D1CARS" } }

    -- Hold/restore helpers for the Linux recursive copy (Windows uses the
    -- xcopy exclude file). Defined here so the table above is the list.
    local function jer_linux_hold_stripped(dest_mods)
        local hold, put = {}, {}
        for JER_MOD, subs in pairs(JER_MIRROR_STRIP) do
            for _, JER_SUB in ipairs(subs) do
                local d = dest_mods .. "/" .. JER_MOD .. "/" .. JER_SUB
                local keep = d .. ".__keep"
                table.insert(hold, "if [ -d \"" .. d .. "\" ]; then mv \"" .. d .. "\" \"" .. keep .. "\"; fi")
                table.insert(put, "if [ -d \"" .. keep .. "\" ]; then rm -rf \"" .. d .. "\" && mv \"" .. keep .. "\" \"" .. d .. "\"; else rm -rf \"" .. d .. "\"; fi")
            end
        end
        return table.concat(hold, " && "), table.concat(put, " && ")
    end

    filter { "system:Windows" }
        for _, JER_MOD in ipairs(jer_mirrored_mods) do
            local JER_DEST = "%{cfg.buildtarget.directory}JERICHO\\MODS\\" .. JER_MOD
            local JER_TOOLS = JER_DEST .. "\\tools"
            local JER_CMDS = {
                "if exist \"" .. JER_TOOLS .. "\" rd /S /Q \"" .. JER_TOOLS .. "\"",
                -- the mod's COMPILED OUTPUT gets the same treatment: each mod_<id>
                -- project now writes its .lib/.pdb and an obj/ tree into its own
                -- folder, and the recursive mirror above would copy all of it into
                -- bin/. None of that is game data, so it is dropped on the way in.
                -- A runtime addon's <id>.dll IS game data and is left alone.
                "if exist \"" .. JER_DEST .. "\\obj\" rd /S /Q \"" .. JER_DEST .. "\\obj\"",
                "if exist \"" .. JER_DEST .. "\\lib\" rd /S /Q \"" .. JER_DEST .. "\\lib\"",
                -- A mod sourced from its own repository carries a .git (a directory for a
                -- checkout, a file for an old submodule). It is neither source nor game
                -- data. rd handles the directory; del handles a gitfile.
                "if exist \"" .. JER_DEST .. "\\.git\\\" rd /S /Q \"" .. JER_DEST .. "\\.git\"",
                "if exist \"" .. JER_DEST .. "\\.git\" del /Q /F \"" .. JER_DEST .. "\\.git\"",
                -- by EXTENSION, not by name. The artefacts are mod_<id>.lib/.pdb/.idb
                -- for a compiled-in mod and <id>.pdb/.exp/.idb for a DLL addon, and
                -- matching those names one at a time is exactly how one gets left
                -- behind (the .idb was, until this was made exhaustive). A runtime
                -- addon's <id>.dll is game data and no rule here touches it.
                "if exist \"" .. JER_DEST .. "\\*.lib\" del /Q \"" .. JER_DEST .. "\\*.lib\"",
                "if exist \"" .. JER_DEST .. "\\*.pdb\" del /Q \"" .. JER_DEST .. "\\*.pdb\"",
                "if exist \"" .. JER_DEST .. "\\*.exp\" del /Q \"" .. JER_DEST .. "\\*.exp\"",
                "if exist \"" .. JER_DEST .. "\\*.idb\" del /Q \"" .. JER_DEST .. "\\*.idb\"",
            }

            -- and, for the private/not-built modules, the whole folder - see the note on
            -- JER_MIRROR_EXCLUDE. Last, so it also removes anything the rules above left.
            if JER_MIRROR_EXCLUDE[JER_MOD] then
                table.insert(JER_CMDS, "if exist \"" .. JER_DEST .. "\" rd /S /Q \"" .. JER_DEST .. "\"")

                -- ...but the MANIFEST comes back. The module is compiled into the exe,
                -- so the game lists it either way; without a mod.toml it could only report
                -- its folder name and "?" as its version, and the mod store had nothing to
                -- compare against a repo entry. mod.toml carries no Driver 1 content --
                -- the exclusion is about the data, not the manifest.
                --
                -- The manifest may be absent (gaildrv2 is not in this tree). Guard
                -- both commands: bake is fetched and does come back; a missing
                -- mod.toml is skipped.
                table.insert(JER_CMDS, "if exist \"..\\..\\JERICHO\\MODS\\" .. JER_MOD .. "\\mod.toml\" if not exist \"" .. JER_DEST .. "\" mkdir \"" .. JER_DEST .. "\"")
                table.insert(JER_CMDS, "if exist \"..\\..\\JERICHO\\MODS\\" .. JER_MOD .. "\\mod.toml\" copy /Y \"..\\..\\JERICHO\\MODS\\" .. JER_MOD .. "\\mod.toml\" \"" .. JER_DEST .. "\\mod.toml\" > nul")
                -- A runtime addon in an excluded folder still needs its DLL: bake
                -- is now an external runtime unit while its tools/data stay out of
                -- the mirror. Copy only the loadable unit, never the folder.
                table.insert(JER_CMDS, "if exist \"..\\..\\JERICHO\\MODS\\" .. JER_MOD .. "\\" .. JER_MOD .. ".dll\" copy /Y \"..\\..\\JERICHO\\MODS\\" .. JER_MOD .. "\\" .. JER_MOD .. ".dll\" \"" .. JER_DEST .. "\\" .. JER_MOD .. ".dll\" > nul")
            end

            postbuildcommands(JER_CMDS)
        end

    -- NOTE the explicit '/' before JERICHO in every path below. On MSBuild
    -- %{cfg.buildtarget.directory} expands to $(TargetDir), which ENDS in a
    -- separator, so "$(TargetDir)JERICHO" is right there. The gmake generator
    -- expands it to a literal ../bin/<cfg> with NO trailing separator, so the same
    -- concatenation produced "../bin/ReleaseJERICHO/MODS" -- a directory nobody
    -- reads. That meant a Linux build mirrored the mods somewhere the game never
    -- looks (and the package step then tarred a JERICHO/ with no mods in it), while
    -- the build still reported success.
    filter { "system:linux" }
        -- Play-time bake dirs (JER_MIRROR_STRIP): hold dest aside across the
        -- recursive copy, then restore the original (timestamps intact) or drop
        -- a folder the copy just created when dest had none.
        local dest_mods = "%{cfg.buildtarget.directory}/JERICHO/MODS"
        local hold, put = jer_linux_hold_stripped(dest_mods)
        local jer_linux_mods_copy = "mkdir -p \"" .. dest_mods .. "\""
        if hold ~= "" then jer_linux_mods_copy = jer_linux_mods_copy .. " && " .. hold end
        jer_linux_mods_copy = jer_linux_mods_copy .. " && cp -R ../../JERICHO/MODS/. \"" .. dest_mods .. "/\""
        if put ~= "" then jer_linux_mods_copy = jer_linux_mods_copy .. " && " .. put end
        postbuildcommands {
            jer_linux_mods_copy,
            "mkdir -p \"%{cfg.buildtarget.directory}/JERICHO/CONFIG\" && cp -Rn ../../JERICHO/CONFIG/. \"%{cfg.buildtarget.directory}/JERICHO/CONFIG/\"",
            -- as on Windows: let a repo-side modlist.ini edit reach bin/, but only when
            -- it is the newer file (cp -u), so a runtime toggle there still survives.
            "cp -u ../../JERICHO/CONFIG/modlist.ini \"%{cfg.buildtarget.directory}/JERICHO/CONFIG/modlist.ini\"",
            -- the updater at the build's root, next to the exe - see the Windows block.
            -- cp does not carry the executable bit reliably and this one is a script, so
            -- the chmod is not decoration: the file is meant to be run from here.
            "cp -f ../../JERICHO/MODS/mp/tools/pack_lan/update_jericho.sh \"%{cfg.buildtarget.directory}/update_jericho.sh\"",
            "cp -f ../../JERICHO/MODS/mp/tools/pack_lan/update_jericho.bat \"%{cfg.buildtarget.directory}/update_jericho.bat\"",
            "chmod +x \"%{cfg.buildtarget.directory}/update_jericho.sh\"",
            "cp -f ../../BAKE_D1_CARS.sh ../../BAKE_D1_CARS.bat ../../d1_portraits.py ../../d1_pc_bake.py \"%{cfg.buildtarget.directory}/\" && chmod +x \"%{cfg.buildtarget.directory}/BAKE_D1_CARS.sh\"",
            -- the mod store's helper, next to the exe too - see the Windows block
            "cp -f ../../JERICHO/CORE/modstore/modstore.sh \"%{cfg.buildtarget.directory}/modstore.sh\"",
            "cp -f ../../JERICHO/CORE/modstore/modstore.bat \"%{cfg.buildtarget.directory}/modstore.bat\"",
            "chmod +x \"%{cfg.buildtarget.directory}/modstore.sh\"",
            -- the shared cross-platform driver + the .sh/.bat entry points travel
            -- with the runtime JERICHO (the in-game Compile Mods flow runs
            -- build_game.sh -> build.py). Both spellings are carried, so a
            -- folder copied to Windows works there too.
            "cp -f ../../JERICHO/build.py ../../JERICHO/build_game.sh ../../JERICHO/build_mods.sh ../../JERICHO/build_restart.sh \"%{cfg.buildtarget.directory}/JERICHO/\"",
            "cp -f ../../JERICHO/build_game.bat ../../JERICHO/build_mods.bat ../../JERICHO/build_restart.bat \"%{cfg.buildtarget.directory}/JERICHO/\"",
            "chmod +x \"%{cfg.buildtarget.directory}/JERICHO/build_game.sh\" \"%{cfg.buildtarget.directory}/JERICHO/build_mods.sh\" \"%{cfg.buildtarget.directory}/JERICHO/build_restart.sh\"",
        }

    -- the same removals as on Windows, after the copy above. A static library is
    -- <id>.a on this toolchain, so both spellings are cleared.
    filter { "system:linux" }
        for _, JER_MOD in ipairs(jer_mirrored_mods) do
            local JER_DEST = "%{cfg.buildtarget.directory}/JERICHO/MODS/" .. JER_MOD
            local JER_CMDS = {
                -- .git is the mod checkout's repository (or an old submodule gitfile,
                -- in-place clone), never part of a mod.
                "rm -rf \"" .. JER_DEST .. "/tools\" \"" .. JER_DEST .. "/obj\" \"" .. JER_DEST .. "/lib\" \"" .. JER_DEST .. "/.git\"",
                -- by extension, as on Windows: a static library is .a here and the rest
                -- are linker/debug output. A runtime addon's <id>.so is game data.
                "rm -f \"" .. JER_DEST .. "\"/*.a \"" .. JER_DEST .. "\"/*.lib \"" .. JER_DEST .. "\"/*.o \"" .. JER_DEST .. "\"/*.pdb \"" .. JER_DEST .. "\"/*.exp \"" .. JER_DEST .. "\"/*.idb",
            }

            -- the private/not-built modules come out of the mirror entirely - same reason
            -- as on Windows, see JER_MIRROR_EXCLUDE above - but their MANIFEST stays, so a
            -- compiled-in module can still report its name, version and author
            if JER_MIRROR_EXCLUDE[JER_MOD] then
                table.insert(JER_CMDS, "rm -rf \"" .. JER_DEST .. "\"")
                -- Only recreate the folder when there is a manifest to put back.
                -- bake is fetched and does come back; gaildrv2 is not in this tree.
                table.insert(JER_CMDS, "if [ -f \"../../JERICHO/MODS/" .. JER_MOD .. "/mod.toml\" ]; then mkdir -p \"" .. JER_DEST .. "\" && cp -f \"../../JERICHO/MODS/" .. JER_MOD .. "/mod.toml\" \"" .. JER_DEST .. "/mod.toml\"; fi")
            end

            postbuildcommands(JER_CMDS)
        end

    -- A RELEASE build's mirror carries only the pre-included modules, so the
    -- shipped JERICHO/MODS matches exactly what the release exe links: someone who
    -- downloads JERICHO sees only those mods, not every experimental one. A dev
    -- build keeps them all. Done as a second, Release-only pass over the same
    -- folder list so the shared commands above do not have to grow a condition, and
    -- it runs last, after the mirror copy.
    filter { "system:Windows", "configurations:Release" }
        for _, JER_MOD in ipairs(jer_mirrored_mods) do
            if not jericho_is_release_mod(JER_MOD) then
                postbuildcommands {
                    "if exist \"%{cfg.buildtarget.directory}JERICHO\\MODS\\" .. JER_MOD .. "\" rd /S /Q \"%{cfg.buildtarget.directory}JERICHO\\MODS\\" .. JER_MOD .. "\"",
                }
            end
        end
    filter {}

    filter { "system:linux", "configurations:Release" }
        for _, JER_MOD in ipairs(jer_mirrored_mods) do
            if not jericho_is_release_mod(JER_MOD) then
                postbuildcommands {
                    "rm -rf \"%{cfg.buildtarget.directory}/JERICHO/MODS/" .. JER_MOD .. "\"",
                }
            end
        end
    filter {}

    -- A RELEASE build ships WITHOUT a modlist: the mirror above copies the repo's
    -- CONFIG/modlist.ini into bin/, and a package built from that would replace the
    -- player's toggles on install. Delete it instead, so the release's behaviour
    -- comes from each module's own mod.toml default (baked into jer_registry.c).
    -- Release-only, so a dev tree keeps the repo's full modlist locally.
    filter { "system:Windows", "configurations:Release" }
        postbuildcommands {
            "if exist \"%{cfg.buildtarget.directory}JERICHO\\CONFIG\\modlist.ini\" del /Q \"%{cfg.buildtarget.directory}JERICHO\\CONFIG\\modlist.ini\"",
        }
    filter {}

    filter { "system:linux", "configurations:Release" }
        postbuildcommands {
            "rm -f \"%{cfg.buildtarget.directory}/JERICHO/CONFIG/modlist.ini\"",
        }
    filter {}
