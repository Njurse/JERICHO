# JERICHO changelog

User-facing changes per release. The first paragraph under each `## vX.Y.Z`
heading is a short plain summary of every change in that release; the sections
below it hold the details. Engine/module internals are documented in
[HOOKS.md](src_rebuild/Game/C/JERICHO/docs/HOOKS.md); the inherited REDRIVER2 history
is in [changelog.txt](changelog.txt).

## v0.14.5

**JERICHO 0.14.5: Merry Christmas!**
We tried to ship 0.14.4, but four is famously unlucky, and some ancient spirit smote it on the way out the door. So it got bumped, and here's 0.14.5 instead.

Snow has arrived. From Dec 16 to Jan 4 the official servers are snowing: the city is under a white blanket and your tyres kick up powder as you drive. Merry Christmas and happy holidays from all of us, and thanks for playing.

- **Snowy weather:** there's a new Snow weather option with seasonal snow cover. It's off in single player and in other lobbies unless you turn it on in the Christmas Event settings.
- **Update required for online play:** older versions can't join servers anymore and get "Game outdated: Update to 0.14.5" instead.
- **Launch from anywhere:** the game finds its files even when the exe isn't started from its own folder.
- **Setup:** setup now warns before you install from inside a zip or temp folder, Program Files, OneDrive, long or non-ASCII paths, read-only folders, or a nearly full disk. It also installs its Python requirements, which fixes "missing module" errors. It reads UTF-16 cue sheets and FILE names with spaces, and detects your Driver 2 release even without SYSTEM.CNF.
- **Stability:** stale-pointer and VRAM palette fixes, and imported car sound banks are reclaimed when sound memory runs short.
- **Joining servers:** when a server recommends mods, you're now asked whether to fetch them.
- **Bake:** a bake started from the game now offers Retry or Skip when it fails, and clearly says when the Driver 1 path isn't set.
- **FULL TWIST 0.4.6** (store mod): the menu is regrouped, and air flips and twists settle faster.
- **For mod developers:** DLL addons open only once they're enabled, and a mismatched manifest is refused before its code runs. `build.py` is split into a `jbuild/` package, so SDK users need to copy `jbuild/` too. The host API gains `vram_*` calls for the extended VRAM pool.

0.14.4 is a stability update for setup and the bake: the Windows package now ships SETUP_JERICHO and BAKE_D1_CARS as programs that need no Python, and a run of fixes ends the "run setup again" and "bake again" loops.

### Setup and bake

- Windows: `SETUP_JERICHO.exe`, `BAKE_D1_CARS.exe` and a bundled interpreter ship beside the game, so players no longer install Python. The `.bat` and `.py` files still ship and behave the same; Linux keeps the `.py` and `.sh` files.
- Fixed the "run setup again" loop. Setup added from the text prompt or `add` extracted into GAMES/ but never linked DRIVER2/ for the game, and a failed link was only written to the log; both now link and say so. Opening setup repairs a missing link, and a link or half-copied DRIVER2 folder that lacks DATA/GFX is replaced (a complete folder is never touched). A DRIVER2 junction to an old REDRIVER2 install can now be imported.
- The bake copies JMPPED.LEV and the Vegas maps into the DRIVER2 folder the game reads when that is a separate folder, the startup bake question no longer repeats after a bake that finished ok, and the bake version is read only from a real `BAKE_VERSION=<number>`.
- `publish --quiet` exists, as the docs said.

## v0.14.3

0.14.3 keeps everything 0.14.2 brought: a setup wizard for your Driver games, many more Driver 1 PC cars with their own pictures, a reorganised Vehicle Options screen, custom car names, the Beta Miami (Euro Demo 43) cars, a BAKE SDK window and a -pack launch option. Coming from 0.14.1 or earlier, run the car bake again (BAKE_D1_CARS) after updating, because the car bank layout changed. New in 0.14.3: the gamepad's analogue sticks no longer turn off when you open chat with T or type a message (a 0.14.2 regression). Multiplayer stays mp 0.24.1, protocol 24, with player collisions fixed on dedicated servers and between clients, a reason shown when a player is kicked or dropped, and steering front wheels on other players' cars.

### Fixes

- Opening chat with T, or typing in any text box, no longer switches a connected gamepad to digital: the sticks keep working while you type and afterwards. 0.14.2 had shipped an older pad change that only gave the sticks back once no key was held.

### Multiplayer (in 0.14.2, now in the notes)

- Player collisions work on dedicated servers and between clients: each hit names the bumper that was struck, and the dedicated server relays every player's car state unchanged.
- A kicked or dropped player is told why: "Kicked by moderator" (with the moderator's reason when given), "Kicked for idling", "Server shutting down" or "Disconnected: timed out".
- Other players' front wheels steer with their owner's wheel.

### Release

- 0.14.3 is the first release cut from main: core, multiplayer, PsyCross and the release mods are all pinned on their main branches.

*Released 2026-12-03. Multiplayer stays mp 0.24.1, protocol 24: 0.14.2 and 0.14.3 players can join each other.*

## v0.14.2

0.14.2 adds a setup wizard for your Driver games, many more Driver 1 PC cars with their own pictures, a reorganised Vehicle Options screen, custom car names, the Beta Miami (Euro Demo 43) cars, a BAKE SDK window and a -pack launch option. Because the car bank layout changed, run the car bake again (BAKE_D1_CARS) after updating.

### Setup and storage (important)

- Your game files now live in GAMES/<GAME>/. The first launch after updating may say JERICHO is not set up: the new screen explains the change and offers the setup wizard (SETUP_JERICHO). Folders made by earlier 0.14 builds use the old layout: add them again in the wizard.
- The not-set-up popup is shorter and narrower. Setup now repairs a broken Euro Demo 43 link instead of ignoring it.

### Driver 1 PC cars

- PC CARS 1 (10 cars), PC CARS 2 (7), PC NEWCASTLE and PC TRAFFIC, each car with a car-select picture.
- The see-through holes in PC player cars are fixed, and PC blacks are darker, closer to the original game.
- PC NEWCASTLE uses Miami's wheels. Police-liveried and white PC cars now live in PC CARS 2.
- Beta Miami (Euro Demo 43) builds and loads again. The Driver 1, PC, Beta and Driver 2 banks are listed before any other car pack, so a pack can no longer take another's place.
- Driver 1 iView offers exactly four cars: the police car, two traffic cars and the player's Buick.
- Civilian Driver 1 cars use the new pc_paint colours. COPSNRBRS cars have correct wheels.
- The cars are built from your own Driver PC install, read-only. No retail art ships. The bake handles the 16-colour squeeze, with new portraits for every city and damage meshes.
- The baked Driver 1 cars get stricter denting: glass and decals no longer turn black, and roofs keep their clean art in a hit.

### Cars and menus

- Vehicle Options is reorganised: Repair, Respawn and Clear felony first, then the car picker. The Car info row is gone.
- Banks can give cars and packs display names; the car pickers use them. Driver 1 imports read names from tools/car/display_names.json, so a re-bake gives you the new labels.
- New launch option: -pack "PC CARS 2" -car slot1 -level chicago -gamemode getaway starts any pack's car in any mode.
- The BAKE SDK window (BAKE_SDK.bat) opens every bake tool in one place.

### Also

- Hallgarth's Firebird (HALLGRTH) is a store mod: scale and wheels fixed.
- Pause menu: a HUD overlay toggle under JERICHO Settings, and the JERICHO tab lists add-on pages directly.
- Host cars keep their palette; a stray traffic palette no longer leaks into other cars.
- Multiplayer: remote cars' front wheels steer with their owner's wheel, and a player kicked or dropped for idling is told why.

### Setup wizard

- **SETUP_JERICHO** (next to the exe) reads Driver, Driver 2 and Euro Demo 43 discs (.cue/.bin/.iso) or an existing folder, extracts levels, sound and music into `GAMES/<GAME>/` with a checksum list, and offers the first car bake with live output. A finished page has a "start JERICHO" box.
- **The game offers it itself:** with no game files found, or the old folder layout, JERICHO asks to run the wizard (Run / Later / Don't remind me).
- A new folder, not inside a REDRIVER2 install, is recommended. Folders from earlier 0.14 builds use the old layout: delete and add them again.
- The finished page lets you choose the updated tabbed pause menu or the original one (the `tabbed_pause` setting in `JERICHO/CONFIG/jericho.ini`).
- Driver (PC) is optional and never auto-detected. The wizard has new art, and runs on Linux with a text fallback.

### Menus

- **Tabbed pause menu:** Game, Audio, Tools and JERICHO tabs; L1/R1 on a controller (the L2/R2 keys on the keyboard, A and D in the shipped config) switch tab, and Left/Right stay inside the tab. JERICHO Settings can turn it off for the classic list, and holds the update-check switch. JERICHO Addons sits just above Exit.
- **Custom backgrounds:** put femenu, cityback, carback, splash1n, feload or a city's loading screen in `JERICHO/CORE/custom_frontend/` as BMP or TGA. Two tools match the 16-colour palette. See docs/CUSTOM_FRONTEND.md.
- **Multiplayer:** Host Game > Round Settings has Respawn, Car swap and Leave car rows per mode.

### Cars

- **A swapped car carries over** a level change. The stale car-select pick no longer starts the old car.
- A Driver 1 pick no longer rides as another import of the same model number.
- Each city name has one row, so a bank is no longer offered twice, and a row that changes owner drops the previous car list.
- Unchanged car picks no longer ping-pong between machines.

### Fixes and engine

- Detached pedestrian limbs no longer drift.
- The minimap corrects a wrong tile after a teleport or the fullscreen map.
- A wrecked car held by a module no longer repeats "You wrecked your vehicle" every 3 s.
- The gamepad's analogue stick comes back after keyboard use.
- Sandbox runs in Take a Ride only; cheats follow the session's rules.
- Modules get `cell_scan` for collision boxes. First-bake prompts stop repeating, and the bake checks for Pillow.
- Blender city guide added to the docs.

## v0.14.1

0.14.1 tightens multiplayer and imported cars. Other players' cars have engine sound; Cops n Robbers sirens and police radio reach every cop; the bomb and fox roles transfer only on a real collision; between rounds the centre of the screen counts down "Next round in N"; opening chat with T no longer kills the gamepad; and Cops n Robbers shows the suspect's damage on the top-right Damage bar only, without a second percentage next to the clock. You can type your player name, Multiplayer is on the main pause menu, and Vegas Ghost Town and North Vegas (MP 2 and 3) can be used when they have been baked. Imported cars are turned away if they cannot get texture room, find their banks on their own, and keep their colours, wheels, damage and radio; world textures stay the level's after a car is let go; a bank can describe its police lights; Caine's Crossfire weapons sound like weapons and Fixer's lock tells you when to fire. Host commands, per-mode round times, kept car picks, arena-local spawns, and several crash and map fixes come with it.

*Released 2026-11-25. Multiplayer stays mp 0.24.1, protocol 24: 0.14.0 and
0.14.1 players can still join each other (unless the host turns Strict Version on).*

### Multiplayer stability

- **Other players' cars have engine sound.** A peer's car and mirrored traffic
  now rev and idle like any other car near you. A car whose own engine bank did
  not load plays the level's first car engine instead of nothing, and your own
  engine follows a car change or reload.
- **A remote car that drew black** (the right model, but its textures never
  finished) is asked for again and rebuilt once it can draw.
- **Your last picked car is kept** across a map change, and saved as the default.
- **Cops n Robbers:** the cop players' own sirens sound on every machine (the two
  nearest), and those sirens are synced over the wire. The police radio reaches
  every cop the getaway has not escaped and no longer stalls behind the speech
  queue. A car pack's per-car police voice is used for that car, and a cop city
  whose lines could not load is tried again on the next car load.
- **Distance-probe contacts push but no longer tag.** Car Bomb Tag and Fox n Hounds only transfer the bomb or fox role on a real collision, not a distance probe or a near miss.
- **Between rounds, "Next round in N" is shown** in the centre of the screen, counting down the seconds left in the intermission.
- **Opening multiplayer chat with T no longer kills the gamepad.** Typing in chat, or closing it with Enter, used to switch the pad to digital mode, so analogue steering stayed dead until Select+Start was toggled.
- **Cops n Robbers shows the suspect's damage on the top-right Damage bar only.** The extra "DMG n%" / "DAMAGE n%" percentages next to the clock were a second copy of the same meter.
- **Super Turbo** has an adjustable boost factor and anti-wheelie forces, so a
  launch no longer lifts the front wheels.
- **Each timed mode keeps its own round length**, in seconds. The host decides
  whether the pause-menu cheats work in a session (Take a Ride on, the contests
  off by default). Older peers keep the mode's default.
- **Host commands.** A game host and the dedicated server take `!map`, `!mode`,
  `!endvote`, `!endround`, `!restart` and (game host) `!kick`, plus `!help`. A
  vote's cooldown is 15 s. The form the help shows is `!vote <city> [mp [0-3]]`;
  `!vote city <city>` still works.
- **Vegas Ghost Town and North Vegas (MP 2 and 3)** can be used when the mission
  files have been built (`BAKE_D1_CARS` / `tools/make_vegas_arenas.py`). The host
  list uses the real area names (Downtown, The Lakes, Ghost Town, North Vegas)
  and marks a missing bake as not installed. A join hello can report that those
  files are present (an optional trailing `JPAR` block; protocol 24 is unchanged).
  The dedicated server only votes or rotates to MP 2/3 when every player has
  reported the files. Older clients omit the field and are treated as not having
  the maps. A machine missing the files falls back to MP 0 at launch.
- **Spawns and marks stay inside the current arena**, so a Cops n Robbers getaway
  is not placed in a different map.
- **After a long teleport, the fullscreen map rebuilds its surroundings** so it
  is not stuck on the old area.
- **A second level load no longer crashes** from a stale character-hips pointer.

### Menus

- **Type your player name.** The name field takes typed text (up to 31
  characters), and the first run asks for a name before you go online. The same
  field is on JMP Options; the per-letter pad editor is gone.
- **Multiplayer is on the main pause menu**, above JERICHO Addons. Vehicle
  Options comes first; Cheats, Settings and Admin are one level down (Admin is
  hidden unless you are one).
- **The Vegas map list** shows Downtown, The Lakes, Ghost Town and North Vegas,
  with "(not installed)" when MP 2 or 3 have not been baked.

### Imported cars: refused up front, banks found on their own, easy colour variants

- **A car that cannot get texture room is turned away before it is built**, with
  a short on-screen line (`<CITY> car N not loaded: needs X texture page(s), Y
  free`). It used to take a slot, a hot-load block and page numbers and then not
  be drawn. Pages of imported cars with nothing on them count as free.
- **Converted banks are found without a `cities.ini` row.** Every bank under
  `JERICHO\MODS` - a `bank.json` folder, or a `<NAME>.LEV` + `<NAME>.LCF` pair in a
  mod's folder, `banks\<dir>\` or one folder down - is registered unless its mod is
  switched off (`= 0`). A mod with no modlist line is scanned, so a locally built
  bank needs no setup. Stock cities and existing rows keep their names.
- **Driver 1 / Euro Demo 43:** a converted `D1CARS` is still found wherever it is.
  When there is none but the raw levels are there, the console says to run
  `BAKE_D1_CARS.bat`.
- **Colour variants:** `"textures": {"paints": ["red", "blue", "silver"]}` in a car's
  `handling.json` (bake). Named colours, the body is measured from the page instead of
  assumed blue, and each variant writes a preview PNG.
- **citycycle** picks only cars carhacks would offer a player, so it no longer asks
  for Chicago's empty model 11 (the only failure across 359 rounds).

### World textures stay the level's own after a car is let go

- **Buildings no longer end up wearing a car's texture.** The level's permanent
  and special page lists pointed straight into the lump buffer, which is the
  renderer's own primitive buffer: by the first drawn frame they held whatever
  the renderer had written over them. Everything that read them later was
  reading noise, so when an imported car gave back a rectangle it had borrowed
  from the world, the engine measured zero bytes to re-read, said "could not
  re-read the level's texture pages", and left the car's pixels on the world.
  The lists are now kept in their own storage for the life of the level.
- **Imported cars and the original game no longer share texture pages.** When the
  lower-half pool (30 pages) was full, an imported car's page fell back to space
  the game owns: a free resident slot, the replaced car's rectangle, or a host car
  page "no car model names". That test only knows car models, but the sun flare,
  the map dot, car undersides and pedestrians are drawn from those pages by name -
  which is how wheel art ended up on the sun glare. Every import page now lives in
  the pool. A full pool hands an imported page with no car on it to the import
  that needs one (it comes back when a car is on it again); with nothing idle, the
  car waits rather than drawing on the game's pages.
- **World pages repair themselves.** A resident slot that an import wrote into and
  no longer holds is re-read from the level file, with the level's palette CLUTs,
  as soon as it is noticed (at most once a second; logged as `self-repair`). Only
  slots JERICHO touched are restored - the game swaps some resident pages itself
  (special cars), and those are left alone.
- **One hot-load block per resident car slot.** The pool held eight, which is
  fewer than the number of slots that can want one at the same time, so a run
  that cycled cars eventually refused every import with "8 of 8 in use" and
  left the slot showing the car it already had.

### Imported cars: colours, wheels, damage, radio

- **Traffic spawns in every colour again.** The palette census for the level's
  own car rows was wiped right after it was filled, so every native traffic car
  counted one colour and spawned in its first. Imported traffic counts its
  colours from its own bank, so it is no longer stuck on colour 1 either.
- **The pause menu and car select show each car's real number of colours.** The
  count was the maximum over a whole page (shared by several cars), or a guess
  of 6 before a car was built. It now comes from the car's own texture ids, or
  for a bank car, from its own model and palette data.
- **Wheels keep their own palette when two designs share a page.** The engine
  gave every wheel on a page the palette of the first one it found there (the
  Chicago GSX and armoured truck wore the Rio wheels' colours). Each wheel now
  uses its own row.
- **Pedestrians and imported cars no longer overwrite each other's textures.**
  A baked pedestrian page and a car page with the same set number shared one
  texture slot. They now get separate slots. The game log also reports any two
  owners claiming the same palette row (`JERICHO-CLUT COLLISION`).
- **Imported cars dent their own panels.** An imported car used the host city's
  damage table for the same model number, so the wrong panels changed texture,
  often to art meant for another colour. Each bank car now carries its own table
  (rebake the bank to get it). A car imported from a Driver 2 city uses that
  city's table, and a car with none stays undented. Cars over 256 polygons no
  longer pick up random damage from the next car's data.
- **Imported cars keep their damage table when their bank arrives late or is
  reloaded.** The table choice was cached per (city, model), so a car whose bank
  was not loaded yet froze on "no table" (never dented) and a reloaded bank kept
  stale data. The choice is now keyed on the bank's own block and re-checked at
  every dent. A car going back to a host slot also keeps a custom-content denting
  file instead of the stock one.
- **Cars no longer refuse to spawn, or draw host textures and wheels, after
  several cities' cars have come and gone.** The 18 page numbers an imported car
  can take (110-127) were only given back one car at a time; a city released
  another way kept them, and later cars logged `no free import index`, kept the
  host's page (broken wheels) or never became ready. Releasing a city now
  returns every page number it held that no live page still uses.
- **Imported cars and pedestrians no longer share 18 page numbers with each other
  and the host.** Every imported page now gets a number of its own in a range
  (128-254) that the level, the frontend and scenery never use, so two cities'
  cars can no longer collide, and a city that is not using the host's numbers
  no longer takes them. (Step 1-3 of the page-handle plan, `docs/JERICHO/vram-handles-plan.md`.)
- **A car that cannot load now says so in the console.** "No free page number"
  and "not ready" failures print a console line naming the car and the reason,
  like multiplayer's car-change failure, and the log reports each missing set
  once instead of on every spawn attempt (one session logged it 1,500 times).
- **Each cop car can speak its own city's police radio.** A car's
  `handling.json` can set `"policeVoice": "CHICAGO"` (or `HAVANA`, `VEGAS`,
  `RIO`, `HOST`). The Cops 'n Robbers pack uses it, so its cars from all four
  cities each keep their own radio.

### Police lights

- **A car bank can say how its police car's lights look.** Until now a cop car
  imported from a bank always got its city's default bar (two red/blue lamps for
  anything not Driver 2), so a Havana or Rio cop lost its single blue light and
  a bus could not put a beacon on each corner. A car's `handling.json` can now
  name a Driver 2 city's bar (`"style": "HAVANA"`, or `"HOST"` for whichever city
  the level is) or list its own lamps one by one, each with a position, colour,
  flash phase, size and optional mirror. Cars that say nothing look exactly as
  before. Exporting a Driver 2 city's police car records that city's bar for
  you. See `MODS/bake/tools/car/bank-schema.md`.
- **Place lamps by putting them in the model.** Add a small object named
  `COPLIGHT_<name>` where each lamp goes, export the OBJ, and `copmarkers.py`
  reads the points back and writes them into `handling.json`. The bake leaves
  the markers out of the car.

### Caine's Crossfire

- **The weapons sound like weapons.** The guns, Freeze, pickups and weapon
  kills play the module's compiled `sounds/weapons.sbk` instead of the engine's
  crash samples: the MG is a 3D-tracked loop while the trigger is held (the SMG
  reuses it pitched up), Freeze has launch/travel/impact sounds, weapon impacts
  layer a per-weapon accent over the stock explosion, pickups have
  weapon/health cues, and a weapon kill screams. A missing bank falls back to
  the previous stock sample.
- **Fixer's Laser Lock tells you when to fire.** The lock plays a "selected"
  cue, a charge loop that rises in pitch as the charge builds, and a "full"
  cue at maximum damage, with a world-space reticle on the locked car. Swapping
  weapons, firing or losing the lock aborts the charge and clears the reticle.
- **Every weapon can name its fire, travel and impact sound** in its data row.
  The bank is regenerated from `JERICHO/MODS/cainescrossfire/sounds/` with
  `tools/build_sound_bank.py` (see `SOUNDS.md`).

## v0.14.0

*Released 2026-11-18.*

### Fast-forward

- **Holding BACKSPACE fast-forwards again.** The wall-clock step gate stopped the
  old frame-skip path from speeding the sim up, and the engine's 7x flag was
  cleared every frame, so a press only bought a single frame. The flag is now
  re-asserted for as long as the key is held, and released on key-up, on focus
  loss, or in an online session, where fast-forward stays disabled.

### Alleycat

- **The player-car AI is now Alleycat.** The module formerly called JerAI is
  renamed, and its settings have their own pause-menu page, opened with L2. It
  can follow or pursue another player, drive a route, flee the police and evade
  them, and on a dedicated server it follows the nearest connected player. A
  four-line readout sits top-left; the log reports a state change unless steer
  trace is on.

### Multiplayer

- **mp 0.24 gives a round a lifecycle.** A round ends with a reason (clock,
  bust, escape, leave or void); late joiners and players with no respawn are
  benched until the next countdown; and the round holds the cars through the
  countdown and the result screen, then repairs them after the role-car swap.
  Cops n Robbers scores the getaway's own damage, the police radio rotates among
  the cops near the getaway, and Fox N Hounds draws its clocks in the
  mission-timer digits.
- **The round countdown is the game's own 3-2-1 and GO.** `Print321Go` draws
  Driver 2's race-start digits and a big "GO!" for any caller.
- **Role cars are picked per connection.** A new round or a server city change
  keeps the picks; a disconnect forgets them.
- **A Cops n Robbers round change no longer crashes.** On PC the special-car
  catch-up loop started two blocks per pass, walked past the level heap and
  overwrote the level's spool data. It now starts one block per pass, stops
  after a bounded number of passes and leaves special cars off for the level
  instead. A spool request outside the level's data is skipped.
- **Join and leave play the frontend menu samples** (a local option, on by
  default).
- **`-mp` accepts arena 0..3.** The stock game still ships two multiplayer maps
  per city.

### Cars

- **A car import can give each car its own wheel art.** A bank baked with the
  per-model wheel segment gives each model its clean, damaged and fast wheel
  sprites from its own page set, instead of every car wearing the importing
  city's set. The wheel palette is cached per page set, so a second
  clean/damaged/fast tri-set gets its own colours. A single-set bank draws
  exactly as before.
- **Baked Driver 1 cars are found where they already are.** An install that
  strips `JERICHO/MODS/carhacks/D1CARS` now finds the bake in the legacy
  `DRIVER/D1CARS`, in the optional `d1cars_path` from `CONFIG/jericho.ini`, or
  in a sibling install, instead of saying "no Driver 1 cars" next to a good
  bake. The first-launch question and the stale-bake check judge the same files.
- **One police-car rule.** Model 0 in a Driver 2 city, a car with a siren, or a
  bank's `sounds.cop` mask; imported cop cars can also mark their sight cones on
  the overhead map.

### Pedestrians

- **The first-launch ped bake produces the 0.14 archive.** Custom characters
  (Tanner, Jericho) draw their own hips and toes like stock Tanner and keep
  their own texture page sets. The archive is still baked from your own copy of
  the game; no pedestrian art is downloaded.
- **Pedestrian Hacks is a built-in module.** `pedhacks` sits in the join suite
  with carhacks and mp and owns the JMPPED archive lifecycle, so the pedestrian
  pipeline no longer depends on mp.

### HUD and frontend

- **Every JERICHO clock uses the mission timer's look.** `PrintTimer` draws
  MM:SS plus frames at any scale, aligned by its left edge, right edge or
  centre; smaller side clocks use `PrintDigitScaled`.
- **The main menu waits for the startup questions.** It no longer flashes up
  before the mod-update and bake prompts are settled, and both prompts offer
  "Don't ask again" (written to `modstore.ini` / `rebake.ini`).
- **Widescreen edges and tall-car arrows.** `jer_screen_edges` reports the
  visible framebuffer, and the stock target arrow lifts by the car's
  half-height so a tall car no longer swallows it.

### Sound

- **An imported cop car's radio speaks its own city.** A cop car from another
  city gets that city's police radio lines in the voices bank, the way its siren
  already worked: a Driver 2 city loads its two stock phrase lumps, any other
  city uses its baked `LUMP_POLICE_VOICES`, then Miami's, then the host's.
  Baked lines always take the heading clip, and the PC SPU room is bounded by
  PsyX's 1 MiB.

### Mods

- **Release ships five built-in modules.** carhacks, crumple, mp, bake and
  Pedestrian Hacks; `Release_dev` still compiles every installed module.
- **Director Box is a dev-build camera addon.** A cinematic camera director
  toggled from the pause menu; its DLL is not in the Release package.
- **Alleycat is a dev-build module.** It is not compiled into the Release exe.

### Fixes

- **The "world textures wrong" console line is gone.** The JERICHO-VRAM line
  still goes to the log, and the pause menu's reload is unchanged.
- **The bake writes the per-model wheel segment** a bank needs for per-car
  wheels.

### Version

- **The game reports 0.14.0.**

## v0.13.11

*Released 2026-11-05.*

**Emergency patch.** 0.13.10 re-introduced the text offset that 0.12.0 fixed: half-size in-game text sat below its line, and the Damage / Felony / Proximity captions dropped into their bars. Everything else in 0.13.10 is unchanged.

### Text

- **Half-size in-game text sits on its line again.** The HQ font's baseline now scales with the glyph size, so the console, the multiplayer player panel, the sandbox menus and other half-size text are no longer pushed a few pixels downward. Default-size HUD text is unchanged, and the console and chat input sit exactly where they were.
- **Damage, Felony and Proximity captions sit above their bars again.** They use the stock 11 px lift; the tighter spacing from 0.13.10 put them in the bar.

### Pause

- **"Reload world textures" is now "Reload car assets".** It reloads every imported car slot through carhacks (the same work as the mp menu's Reload all cars). The world-texture reload is still off.

### Multiplayer

- **Super Turbo reads "Super Turbo: On / Off"** without the angle brackets.

### Version

- **The game reports 0.13.11.**

## v0.13.10

*Released 2026-11-05.*

### Paint

- **Driver 1 body colours show on flat panels.** Those cars are drawn as flat textured panels. The paint column was only applied to the gouraud panels, so Palette n/6 and Square left a Miami traffic car on the page colour. Flat panels now use the same column. A bank from before the extra rows were written still repeats the last colour it has until you bake again.
- **Pause and car-select show the real number of paints** for the selected car. They no longer offer phantom 5/6–6/6 steps on a short or stale bake.

### Car select

- **Miami's car-select pictures are encoded when you bake.** The source images stay in the download. The bake packs them into `D1CARS/MIAMI.RAW`. A bank that already has the cars and no `MIAMI.RAW` can add the pictures with `BAKE_D1_CARS --portraits-only` without rebuilding the cars.

### Bake

- **The bake installs Pillow for you** when it is missing, instead of failing mid-run with `No module named 'PIL'`.

### Name

- **CollisionDevil is branded Thrill Driver** in the pause menu and module text (same module id). HUD bar labels use the tighter DrawBarTag spacing.

### Version

- **The game reports 0.13.10.**

## v0.13.9

*Released 2026-11-05.*

### Paint

- **Driver 1 traffic and the other baked bodies cycle their extra body paints.** Models 1–4 and 8–12 step those colours. A bank from before this does not have the extra rows: the main menu asks you to bake again (BAKE_VERSION 11). Until you do, a step the bake never wrote repeats the last colour that is there.

### Multiplayer

- **Super Turbo is on the pause menu's Multiplayer page.** It reads On or Off, and the choice stays on your machine (`mp.ini`). It is not a host rule, and it does not change anyone else's car.

### Pause

- **Reload world textures asks you to bake again.** The pause row is still there. Choosing it shows Bake again / Reload is off for a moment. It does not reload the level's textures.

### Version

- **The game reports 0.13.9.**

## v0.13.8

*Released 2026-11-05.*

### Car select

- **A custom car has a portrait beside the city.** The menu looks next to that city's level: the sibling `<stem>.RAW` first, then a loose page in `<stem>.portraits/`, then the shared CarHacks picture. Chicago, Havana, Vegas and Rio still show their own slot when that car has no custom page.
- **Bake accepts a portrait as PNG, TGA or BMP.** A picture whose colours already match the car-select palette is packed as it is. Anything else is dithered onto the CARBACK colours. A finished `.raw` is still copied unchanged.
- **The credits thank Commando52Colton** for the high-quality Driver 1 vehicle portraits.

### Paint

- **Square cycles the extra Driver 1 body colours.** Shades that used to sit unused on the page now fill the colour-swap slots. Square still steps Palette 1/6 through 6/6. Name the rows with `textures.<set>.body_rows` when you want particular ones. The game asks you to bake again (BAKE_VERSION 11) because a bank from before that still omits those rows.

### Multiplayer

- **JMP Options has Super Turbo, on or off.** On multiplies the thrust of the car you are driving by 10. The choice is saved in `mp.ini` on your machine. The host's session rules leave it alone, and so do other cars. The force is clamped so it cannot wrap into reverse, and a stock car tops out at about 6.7×.

### Baking

- **Demo Havana cars stay retail size.** They already match a retail car, so a bake no longer shrinks them with the Driver 1 scale, in the city or in the preview. Bake again from the demo level; a bank already shrunk by the old scale stays that size. Demo Havana's cop is in the car list, and so is the cop on a bank that keeps it as the first model. That car used to be skipped.

### Fixes

- **Driver 1 paint swap moves.** Traffic and the other baked bodies (models 1–4 and 8–12) were still treated as one colour, so left/right on the car-select palette and Square's Palette n/6 landed back on the page colour. They now step the six civ colours. An older bank does not contain the extra page shades: the main menu asks you to re-bake. Until you do, a step the bake never wrote repeats the last colour that is there.
- **An old Driver 1 bake no longer pops a red error.** The warning stays in the log.

### Version

- **The game reports 0.13.8** until this release is tagged.

## v0.13.7

*Released 2026-11-04.*

### Baking

- **Driver 1 car bakes keep their colours, their size, and a Driver 2 loudness, and a new bank's cities.ini line points at the install.** Each sprite keeps its own palette row, including leftover page sprites, and the body stays on the PAGE_1 row. The preview uses one scale, so the car and its wheels match. Imported sounds play in the right sample order and sit with stock traffic. `make_new_bank` writes the cities.ini paths as `..\JERICHO\MODS\<mod>\banks\<dir>`, the folder the bank ships in, instead of a path beside a developer build.

### Mods

- **CarHacks, pedhacks and multiplayer load before anything you added.** Those three come up first and stay on. The BAKE Toolkit and CRUMPLE come next, and each keeps the on/off choice you already made. BAKE is still optional: leaving it off, or not having it, does not block the others and does not stop you joining. Store addons and data packs keep their own order after that.

### World textures

- **Pause, then Reload world textures, puts the level's pages back.** A custom car bank, carhacks or a bake can leave the wrong texture page or palette in the world's VRAM, and that used to stay until you restarted. The command is on the pause menu (including multiplayer and cutscenes). It re-reads the level's own pages and palette rows, and asks the area you are in to stream its pages again. Cars kept in the lower half of texture memory stay there. One that had taken a world slot is moved off it. The same restore runs when that car is released, which previously only forgot the claim and left the pixels.

### Multiplayer

- **Invulnerability and immunity hold in an online match.** Immunity stands down cops that are already chasing, including on a multiplayer map that always asks for at least one. Invulnerability refuses the hit before the car is dented. When the host turns that rule on, it covers every car, not only the one you are driving. Your own pause toggles still apply on your machine when the host has left the rule off.

### Baking

- **The bake installs Pillow for you.** If Pillow is missing, `BAKE_D1_CARS.bat` / `.sh` now installs it into the Python the bake uses before running any step, instead of stopping partway through with `No module named 'PIL'`. If the install cannot be done, the script prints the exact command to run by hand.

## v0.13.6

*Released 2026-11-03.*

### Emergency

- **BAKE Toolkit is no longer required to join online or a dedicated server.** It was force-enabled via `jerCoreOrder`.
- **Hallgarth Firebird (HALLCHCG) loads and respawns.** The damaged LOD fit check accepts a Driver 1 style header plus vertices, and bank-city lighting is clamped so HALLCHCG as a GameLevel does not crash.
- **The mod store prompts updates for data packs again.** An empty runtime was treated as compiled-in and hid the hallgarthcars 0.1.4 update.
- **The core pack is MP, CarHacks, CRUMPLE and the BAKE Toolkit.** Hallgarth's Cars is store-only. gaildrv2 is hibernated out of the tree ([JERICHO-Mod-GAIL-DRV2](https://github.com/Njurse/JERICHO-Mod-GAIL-DRV2)).
- **Dedicated server owners:** if your core mod list still required bake or d1cars, pull and run `update-dedi.sh`.

**Most of this release is plumbing.** Custom car packs and online sessions are checked so a pack that does not fit is refused instead of crashing the game, and one player cannot overwrite another player's car. The one new thing to click is Bake, under Options, then JERICHO.

### Baking

- **The bake questions say where your files go.** On first start, and again when your Driver 1 cars were baked with older tooling, the game tells you to drop your Driver 1 files in `DRIVER/`. If you have the 16 Dec 1998 proto with the Buick GSX, put its `LEVELS/` and `SOUND/` in `EURO43/` so the bake can pull those cars.
- **Options, then JERICHO, has a Bake button.** It asks first. Yes runs the same bake those questions run: the game closes, bakes from your files, and comes back.

### Your car packs

- **A damaged car pack is turned away instead of crashing the game.** Imported models, texture pages and baked pedestrian pages are checked against the pack's own file size before the game reads them. A pack that does not fit is skipped with a line in the log, not read past its end.
- **A car with more detail than the damage system can hold no longer corrupts the next car.** Denting and lighting now stop at the car's own budget.
- **Baked pedestrian pages are given back when a city unloads.** A short page is refused before it takes a pool slot, and every page a city pins is recorded, so pages no longer leak until the next level.

### Multiplayer

- **Players cannot rewrite each other's cars.** The car table and the agreed car set are accepted from the host only.
- **All 16 seats are counted.** The carhacks tables were sized for 8 players, so players 8-15 had their picks dropped; they now match the 16-seat session.
- **The dedicated server keeps honest traffic flowing through a join or leave.** It checks a client's traffic against the roster it last sent that client. Forged slots still drop. Server owners: pull mp and rebuild the dedi with `update-dedi.sh`.

### Fixes

- **The replay records the car you are actually driving.** A stale post-start car override was removed; mission loading already applies it.

## v0.13.5

*Released 2026-11-03.*

**Most of this release is plumbing.** Custom car packs and online sessions are checked so a pack that does not fit is refused instead of crashing the game, and one player cannot overwrite another player's car. The one new thing to click is Bake, under Options, then JERICHO.

### Baking

- **The bake questions say where your files go.** On first start, and again when your Driver 1 cars were baked with older tooling, the game tells you to drop your Driver 1 files in `DRIVER/`. If you have the 16 Dec 1998 proto with the Buick GSX, put its `LEVELS/` and `SOUND/` in `EURO43/` so the bake can pull those cars.
- **Options, then JERICHO, has a Bake button.** It asks first. Yes runs the same bake those questions run: the game closes, bakes from your files, and comes back.

### Your car packs

- **A damaged car pack is turned away instead of crashing the game.** Imported models, texture pages and baked pedestrian pages are checked against the pack's own file size before the game reads them. A pack that does not fit is skipped with a line in the log, not read past its end.
- **A car with more detail than the damage system can hold no longer corrupts the next car.** Denting and lighting now stop at the car's own budget.
- **Baked pedestrian pages are given back when a city unloads.** A short page is refused before it takes a pool slot, and every page a city pins is recorded, so pages no longer leak until the next level.

### Multiplayer

- **Players cannot rewrite each other's cars.** The car table and the agreed car set are accepted from the host only.
- **All 16 seats are counted.** The carhacks tables were sized for 8 players, so players 8-15 had their picks dropped; they now match the 16-seat session.
- **The dedicated server keeps honest traffic flowing through a join or leave.** It checks a client's traffic against the roster it last sent that client. Forged slots still drop. Server owners: pull mp and rebuild the dedi with `update-dedi.sh`.

### Fixes

- **The replay records the car you are actually driving.** A stale post-start car override was removed; mission loading already applies it.

## v0.13.4

*Released 2026-11-02.*

### Cars

- **Turn on a car pack and it just works.** Download something like Hallgarth's Cars from the mod store, enable it, and the cars show up — no hand-editing config files.
- **New packs BAKE makes get the right install paths** if anyone still sets them up the old manual way.

### Multiplayer

- **Friends with different car packs see the right cars.** If they don't have your pack, they get a stand-in instead of the wrong vehicle.
- **Everyone needs this update to play together.** Older builds can't join. If you run the dedicated server, update it with the usual `update-dedi.sh` after you pull.

## v0.13.3

*Released 2026-11-02.*

### Fixes

- **On-foot players collide with walls and smashable props again.** Since v0.11.6 Tanner (and remote on-foot players in mp) walked through buildings, walls and smashables and only hit cars; the camera's wall clamp was skipped the same way.

### Docs

- **A short "Install in 4 steps" section** at the top of the README and the release page: which download to pick, where your `DRIVER2` data goes, how updating works, and that multiplayer needs everyone on the same version.

## v0.13.2

*Released 2026-11-01.*

### Dedicated server

- **Map votes can leave the multiplayer maps.** `!vote city <city>` switches to the full single-player city, and `!vote city <city> mp [0|1]` or `!vote mp [0|1]` picks one of the city's multiplayer maps. The dedi config gains `map_mode`. Server owners: pull mp and rebuild the dedi.

## v0.13.1

*Released 2026-11-01.*

### Fixes

- **Chat is back where it belongs.** The 0.13.0 text baseline fix pushed the in-game console and the chat entry line about 12px down, with the entry nearly off the bottom of the screen. They sit where they did before.
- **Dedicated servers accept 0.13 clients.** The dedi still expected mod interface 2 and refused every 0.13 client as a version mismatch. Server owners: pull mp and rebuild the dedi.

## v0.13.0

*Released 2026-11-01.*

### You can now host your own game!

- **Host Game works.** The Online menu now hosts a listen session in place of "Coming Soon". The game binds to all interfaces, tries UPnP to open the port on your router, and lists the game on the master server when one is set.
- **The host can see how to reach the game.** The host menu and pause panel show the join IP:port and the master-listing status: register ACK, whether your own row is in the list, and whether the master is reachable.
- **Quieter LAN console.** Master reachability probes (bare connects with no data) are now dropped silently. They no longer spam "accepted/DROPPED" or dump diagnostics.

### Multiplayer Protocol and Bug Updates

- **Protocol 20.** A roster entry now carries the car a player left (32 bytes). **Dedicated servers must update** to the matching mp build. The master server is unchanged.
- Entering another player's parked car now seats you in that car instead of spawning a copy. On-foot sync is also fixed, and late packets can no longer move a stand-in backwards.
- In a session, dying, failing a mission or getting busted always respawns you. Parked player cars are never pinged out.
- If someone is in your parked car when you respawn on foot, you get a fresh car of the same model. Nobody gets kicked out.
- Custom on-foot characters (JMPPED): they draw their own hips and toes the way stock Tanner does. Team tint now covers every character's parts. Stray hips and leg/hand bleed between characters are fixed. The jerichod3 and tannerd3 characters now ship with the game, and the first-launch ped bake imports custom characters from `MODS/mp/peds`.

### Huge BAKE Toolkit Updates

- **The game asks to bake on first start.** When there is no readable `DRIVER2/LEVELS/JMPPED.LEV` and/or no baked Driver 1 cars, the main menu explains that cars and peds (Tanner/Jericho) are built from your own game files and offers **Continue** (runs the bake, the game restarts) or **No** (skip this time). Set `first_bake_prompt=0` in `JERICHO/CONFIG/rebake.ini` (written on the first No) to stop being asked.
- **Auto re-bake builds `JMPPED.LEV` (Jericho) from your own game.** (BAKE_VERSION 10.)
- **Fixes the BETAMIAMI level-start crash.** Baked car sounds keep their ADPCM loop/end flags.
- The BETAMIAMI gate checks textured polygons only, which fixes the euro43 beta bake failure. The sound step is faster.
- `BAKE_D1_CARS` launchers are copied into `bin`. LAN packaging uses the `MODS/bake/tools` car/ped tools.

### Extended Palette Limit

- `civ_clut` goes up to 128 rows, so 4+ cities fit. Running out now gives a loud fallback and per-city row usage.

### Fixes

- **In-game text is no longer drawn too high.** HQ font text used to sit roughly 10px above where it belonged. That long-standing offset is fixed: the glyph baseline is a fixed 14 again instead of being scaled, and bar captions use the stock 11px lift for every font.

### Packaging

- Release packages ship the runtime addon DLLs/SOs that store addons need.
- FULL TWIST, HallgarthCars (Firebird bank) and Antfarm are store-only. They are not in the core packages.
- The exe reports version 0.13.

### Store

- Multiplayer, CarHacks and Crumple are republished for mod interface 3. Older index entries showed "needs newer" on 0.13.

---

JERICHO by Jaret (Njurse). **Special thanks:** Commando52Colton.

## v0.11.8

*Released 2026-10-24.*

### Build toolkit

- The Linux release now ships the proper JERICHO mod build toolkit alongside
  Windows. `JERICHO/build.py`, `build_game.sh`, `build_mods.sh` and
  `build_restart.sh` sit beside the executable, the addon build produces
  `<id>.so` libraries, and **Compile Mods** works in-game on Linux, including
  the rebuild offered after installing a compiled-in mod from the Mod Repo.
- The Windows entry points are now thin shims over the same driver, so both
  platforms use one build path. The Linux setup script and the standalone
  addon SDK gained their POSIX entry points.
- The in-game rebuild includes a compiled-in mod installed next to the
  executable (the runtime `JERICHO/MODS` folder), so a mod downloaded from the
  Mod Repo is the copy that gets compiled.

### Mods

- **Compile Mods** is back in the JERICHO config menu whenever a source tree
  and the build shim are present, including a Release built from a checkout.
  A shipped package still hides it.
- The Mod Repo table no longer leaves a gap in the middle: the three controls
  (Refresh, Reload repos, Back) are counted once, so the last mod rows stay in
  the list.
- Module frontend menus now use the vanilla 41 px row pitch, so the
  lower-right options are no longer slightly crowded.

### Full Twist

- FULL TWIST remains available from the official Mod Repo on both platforms.
  It is still not bundled in a Release; installing it offers the rebuild.

## v0.11.7

*Released 2026-10-23.*

### Engine

- A live traffic car can have no cosmetics (a model that is not built or was
  released mid-level). The car-car box build, step, revs, scenery test and
  damage paths now skip it and log once instead of dereferencing a null mesh;
  stale `mayBeColliding` bits are cleared. This is the Havana traffic-car crash.

### Mods

- Installing a compiled-in mod from the mod repo now asks whether to recompile
  the game when you leave the repo browser, instead of leaving the mod inert
  until you find **Compile Mods** yourself. **Yes** closes the game, rebuilds
  it (runtime addons and deep modules) and starts it again, so the mod is live
  on the next launch instead of needing two restarts. A build with the
  toolchain is required (a source checkout or `Release_dev`).

### Full Twist

- FULL TWIST is no longer pre-included in the Release build. It is a deep
  (compiled-in) module distributed through the official mod repo; `Release_dev`
  still compiles it in for development.
- New **Free Physics** preset: cars that are hit, airborne, or resting on their
  body keep their rotation. It lowers the stock `angularDamping`, cancels the
  engine's lift `-avel/8`, and bypasses the stopped-car spin kill; traffic keeps
  the stock physics.
- Scenery collisions use the car's convex hull for the vertical gate and the
  world-projected XZ footprint. The engine's contact point is never rewritten;
  the hull contact is logged and used only for FULL TWIST's own torque.
- Prebuild every resident convex hull at the top of the frame after a level
  start or model swap; collisions never build a hull and fall back to the
  colBox when one is not ready.
- Added `wall_bounce` (100 % = stock restitution) so cars can bounce off scenery,
  and `car_car_impulse` / `car_car_launch` / `car_car_tumble` so a shunt no
  longer launches traffic.
- Guard the car-car normal scale against non-resident/culled cars and add the
  `test_smash` lever.
- Hold the chase camera's heading offset while the car tumbles (`hold_camera`,
  default on); the settle-back lerp is suspended for the tumble.
- Player-only patch: FULL TWIST now only touches player cars; traffic keeps the
  stock damping, torque and collision response (`player_only`, default on).
- Free Physics is now the only shipped preset. Legacy `preset = 0` (Cinematic)
  and `preset = 1` (Arcade) ini values load as Free Physics, so every player
  gets the same tuning; the preset cycle is Free Physics <-> Off.
- Body-ground grip: `body_friction` (default 100 %) and `body_hinge` (default
  100 %) act at the lowest hull vertex while the body is on the road. The hinge
  turns the contact-point slide into a pivot about the contact, so the car
  tumbles over the point it snags on, and the friction removes the rest of the
  slide. This fixes the roof/side body still feeling slidey.
- Camera snap: `camera_snap` (default 75 %) adds a share of the remaining angle
  per frame for eight frames after a tumble, so the view comes back in quickly.
- Camera release: `camera_release` (default on) ends the heading hold as soon
  as the car is back on its wheels, upright and the spin sum is below
  `camera_release_av` (default 800000), so the camera locks on while the car is
  still rolling.
- Horn cannon roll: `horn_roll` (default on) turns a horn press into a high
  roll rate (`horn_roll_rate`) with a low launch (`horn_roll_launch`).
- Added the `test_horn` lever for a headless cannon roll.
- Spin fix: cancel the engine's lift damping only when ConvertTorque applied it
  and only on roll/pitch; restore stock yaw damping while the wheels are down so
  the tires stabilize the spin instead of letting it accelerate.
- Engine: `JER_ARGS_CAR_TORQUE.extraDamping` exposes the lift damping flag.
- Fixed the scenery collision point's Y frame (the engine negates `hit.vy`
  before the event) and clamped the body-landing assist to the angular clamp.
- Free Physics is the default when the module is enabled and sets `hull_contact`
  to 0; `fulltwist` remains off in the shipped profile.

### Crumple

- New **Crush Multiplier** row below Buddha Mode: 1.0x to 10.0x in 0.5x steps. It
  applies to the car you are currently in (the value is stored per car), scales body
  deformation and its safety caps — not dent radius or wheel damage — and affects
  impacts recorded after the change. The corruption guard now tolerates the much
  larger displacement a 10x crush produces.
- The base body deformation is retuned to read as damaged as the wheels: a wider dent
  radius (`dentRadiusPct` 700 → 900), a deeper per-impact push (`maxDisplacementPct`
  800 → 950), a higher total cap (`compoundCapPct` 2000 → 2400), and more depth on
  oblique pole/edge hits (`contactDeepen` 326 → 650). Parameters only — the
  deformation path is unchanged.
- The stretched-vertex guards (the per-vertex clamp and the `cars.c` canary) now share
  one 4096-unit threshold, so a deliberate 10x crush no longer trips the canary and
  silently rebuilds the car's mesh.

### Cars

- Engine, idle and horn sounds now keep switching correctly for as long as a level
  lasts. Imported car sound banks are reclaimed when the bank would fill instead of
  accumulating one per change and eventually falling back to another vehicle's
  samples, and a car's bank is resolved by its resident slot rather than a
  coincidentally equal model number.
- A civilian imported car no longer acquires the stock model-0 siren (and the
  horn-toggle/cop-light behaviour that came with it), and horn one-shots are
  suppressed for genuine siren cars. Bank rebuilds stop and re-issue active player
  and AI sirens, so a civilian horn cannot become a siren and a cop siren cannot
  become a horn.
- A Driver 2 cop car imported from another city now uses that city's siren sample
  instead of the host level's. Driver 2 cars were the remaining gap; D1 cops
  already used their baked per-model siren.

### Multiplayer

- A player car's **body-crush multiplier** now rides the carstate, so every machine
  deforms that car the same way. This is a wire change (protocol 17): update every
  client and the dedicated server together.

## v0.11.5

*Released 2026-10-22.*

### Multiplayer

- A player's lost hubcaps now show on every machine. The carstate carries the owner's
  hubcap bits, and they are re-applied when a peer's car is rebuilt. This is a wire
  change (protocol 16): update every client and the dedicated server together.
- A car change keeps **one resident slot per player** and replaces the car in place.
  Together with the resident pool growing from 12 to 16 slots, this gives eight guest
  import slots for an eight-player session instead of four, and removes the
  `no spare resident slot` exhaustion under concurrent changes.
- A guest city's palette rows, texture pins and import buffer are released as soon as
  its last live car goes, so another city can take them. A load that still cannot fit
  keeps retrying instead of leaving the peer looking like the level's own car.
- The car re-announce heartbeat is now jittered (45–150 frames) and is re-armed a few
  frames after a car change, a join, a peer's pick or a reload. Late joiners and
  machines that missed a packet recover without a one-shot message.
- **Reload all cars** now releases and re-reads every imported car's assets — pins,
  pool pages, palette rows, geometry and the city buffers — then rebuilds every
  imported vehicle.
- Addon channel relays keep the original sender's player id. Before this, every
  relayed car pick arrived as player 0 on a dedicated-server client and was discarded.
- The multiplayer core suite — `mp`, `carhacks`, `d1cars` — is mandatory and first in
  the load order. A join rewrites the client's module order; optional modules such as
  `crumple` load afterwards.
- Dedicated servers can require that core suite with `core_mods` while still allowing
  optional modules, and the shipped example preconfigures it.

### Crumple

- New **Player Crumple** toggle at the top of Crumple Debug. Switching it off scopes
  CRUMPLE out of only your car: the engine's stock dent blend runs, and wheel bend,
  damage, physics and wheel drawing report stock values. Other players, traffic and AI
  keep full crumple. Existing damage is not repaired automatically.

## v0.11.4

*Released 2026-10-22.*

### Changes

- Beta Miami's engine and idle loops are retuned: the engine now plays at 80% of the Euro-43 sample's own rate (was 85%) and the idle at 75% (was 53%), so the imported car sits properly under the retail traffic. The two knobs remain `BETA_ENGINE_PITCH` / `BETA_IDLE_PITCH` in `add_car_sounds.py`.
- Driver 1 car data is now baked at BAKE_VERSION 9. Existing bakes prompt for a rebuild (or `BAKE_D1_CARS` does it directly), because the sound rates are stamped into each model's bank and a BAKE_VERSION 8 bake still carries the old pitch.
- New `d1cars/tools/driveby.py` preview: one pool car with its wheels turning, three seconds of the beta idle, then six gears of the beta engine at the exact rates the bake writes. `--engine-pitch` / `--idle-pitch` audition a value before changing the constants; Space replays, Esc quits.

### Fixes

- The `mp` pack's `BAKE_D1_CARS` copy is in sync with the shipped script again, including the post-bake relaunch (`--from-game`) added in 0.11.3.

## v0.11.3

*Released 2026-10-22.*

### Changes

- A vehicle whose city is not installed now draws a white/light-grey checkerboard stand-in body instead of the host city's car 1 in solid grey — in multiplayer while a peer's car is loading, and in single-player while an imported car is being rebuilt. The stand-in is its own bank and is hidden from the car menu by default in a release (`show_placeholder` shows it).
- Re-baking stale Driver 1 cars now asks once, and answering Yes closes the game, bakes, then relaunches it. A manually run `BAKE_D1_CARS` does not restart the game.

### Fixes

- The Driver 1 re-bake question no longer appears twice when a mod install re-arms it.
- An in-game re-bake now reopens the exact exe that started it (the dev tree included); before, the reopen only worked when the script sat beside the game.

## v0.11.0

**THE JERICHO MOD STORE / MOD REPO IS NOW AVAILABLE.**

**DRIVER BETA VEHICLES CAN NOW BE BAKED - PUT THE LEVELS AND SOUND FOLDERS FROM EURO DEMO 43 IN `EURO43/` AND RUN THE TOOL TO BAKE THEM INTO carhacks.**

*Released 2026-10-21.*

- Multiplayer: getting out of your car and back into it (or using Change car while on foot) no longer leaves a second copy of the vehicle on other players' screens. The machine that saw you get out now reuses the body you left instead of creating a new one.
- Test Mode's quiet world no longer deletes a player's parked car when they get out; it only clears traffic and police.
- Multiplayer: another player's police car now shows its flashing lightbar on your screen. The carstate carries the owner's siren state, because the engine only lights a cop bar for AI pursuers. The siren sound is still local-only.

### Changes

- Releases now build the core mods (`mp`, `carhacks`, `crumple`, `d1cars`) from the latest commit of their own repositories, and an update replaces them: only `CONFIG/`, `config.ini`, `DRIVER/`, `DRIVER2/` and modules you added yourself are preserved. A download is never behind a mod fix.
- Beta Miami is registered automatically from the baked file, after the seven retail Driver 1 cities: a bake already on disk appears without editing `cities.ini`. An older bake still gets the re-bake prompt.
- Driver 1 car data is now baked at BAKE_VERSION 8: it is written INSIDE carhacks (`JERICHO/MODS/carhacks/D1CARS/`, where the game now reads it) instead of `DRIVER/D1CARS/`, and the Euro-43 beta is read from the demo's own `EURO43/LEVELS/MIAMI.LEV`. The palette carries only the rows a city's models actually name, an older bake is rebuilt, and the Beta Miami cop/buick are pinned to models 8 and 3. Re-run `BAKE_D1_CARS` (or `.sh`) once after updating.
- `BAKE_D1_CARS` now bakes Beta Miami only when the Euro Demo 43 is present (and says so when it finds it); without `EURO43/`, the seven retail Driver 1 cities still bake instead of the script stopping at Beta Miami.
- Crumple: lighter impacts dent sooner and hard hits cave deeper; the wheels now lean and steer more while translating less, and wheel damage resists more. Cars without a baked damaged model (the Driver 1 imports) are deformed by CRUMPLE when it is on; with CRUMPLE off they keep the standard clean body.

### Fixes

- Multiplayer: a late joiner no longer appears stacked on the host. The joining client used to move its own car next to the first peer it heard from, which also stopped the road placement from running at all; placement now happens before the first state is sent, and it is map-wide on a full-city Take a Ride.
- Multiplayer: a join can no longer take, rebuild or reset a car another player is driving, or one they are standing next to on foot. The late-join seat scan now refuses every owned slot - including the parked body behind `leftCarSlot1` - and logs the refusal.
- Driver 1: changing cars - or a client adopting the session's set - no longer reuses a palette row still uploaded from the previous car. A reclaimed row is forgotten and re-uploaded, so the new car gets its own colours instead of the old one's.
- Driver 1: an imported car is no longer handed out or drawn until every set it names has a live page pin and a mapped palette row; while a car on the road is in that window, single-player shows the same host-city car 1 in grey as multiplayer.
- Driver 1: fixed two different cities' same-numbered sets being merged into one page pin (only the first city's copy was pinned), and unused source palette rows no longer overwrite a compacted row a model reads.
- Fixed a crash when starting a level with a cross-city car from a Driver 2 city (e.g. RIO model 9): the level's embedded D1 sound bank is optional, and a missing one now falls back to the host city's sound.
- Driver 1: DAMWHEEL now uses its own CLUT row (row 5 on Miami) instead of the clean tyre row; the fast wheel keeps its separately cleared row.
- Driver 1: IVIEW's cop siren and the Beta Miami cop siren are wired, and only Beta Miami slots 1 and 3 keep their special horns - the rest use the D1 traffic horn. D1 police lightbars sit slightly higher; IVIEW slot 1 and the Beta Miami cop use solid red bars.
- Hubcaps reappear after repair/respawn: the lost-hubcap bits are cleared and the imported hubcap CLUT is re-bound.
- The packaged `BAKE_D1_CARS` now uses the current script, so it bakes Beta Miami from `EURO43/` along with the seven Driver 1 cities instead of silently stopping at the old seven-city list.
- The Driver 1 re-bake question is asked once per session: the mod store had a second, identical prompt, so answering one left the other waiting.
- carhacks' car-select menu replaces the stock vehicle-select screen again after leaving an online match. The session leaves `GameType`/`NumPlayers` in a multiplayer state; the menu now crosses that transition instead of treating it as split-screen or a mission pick.
- Driver 1 cars no longer get a synthetic engine dent when CRUMPLE is off. They lack a baked damaged model, so they keep the clean body; CRUMPLE, when enabled, owns their deformation.

## v0.10.13

*Released 2026-10-19.*

> **Critical spawn fix — what you will notice in game.** A failed or still-loading
> car can no longer leave you with no vehicle. You briefly drive the host city's
> car 1 in **solid grey** while the real one loads; the camera stays on a real car;
> and a death or Respawn puts you back on the road instead of spinning the camera
> or dropping you through the map. This build contains the fix for that
> critical/game-breaking spawn bug.

- Driver 1 car data now also includes IVIEW and TRAIN, so every Driver 1 level with car geometry is offered in the car lists. Re-run BAKE_D1_CARS (bake version 5).
- Driver 1 cities keep their fixed order (Miami, Frisco, LA, New York, Newcastle); IVIEW, TRAIN and mod cities are listed after them.
- TRAIN's untextured car bodies now get a solid colour instead of a missing texture.
- Fixed green fast wheels on Driver 2 cars driven in another Driver 2 city (e.g. a Rio car in Chicago).
- Multiplayer: a car that hasn't loaded yet (yours or another player's) shows as the host city's car 1 in solid grey until it loads, instead of an invisible car; the camera no longer spins or follows a car with no body.
- Respawn now puts you on the nearest road at ground height, and dying no longer drops you through the map.
- Multiplayer protocol version 13: v0.10.12 and v0.10.13 players can't join each other.

Thanks: Jaret (Njurse).

## v0.10.12

*Released 2026-10-19.*

Driver 1 wheels look right in every city, plus multiplayer fixes.

- After an update with newer Driver 1 bake tools, JERICHO asks once whether to re-bake your Driver 1 cars, and Yes runs BAKE_D1_CARS for you.

### Fixes

- Driver 1 cars from every city now use Driver 1 Miami's wheel textures, which fixes black squares and inverted colours on fast wheels.
- Fixed a Driver 1 car's body sometimes taking on its wheels' colours.
- Multiplayer: you can now get into a car another player has left.
- Multiplayer: late joiners no longer run out of car slots and turn up invisible.

### Changes

- Pause menu: Vehicle Options now comes before Respawn, and there's a new "Reload all cars" item.

**If you use Driver 1 cars, run `BAKE_D1_CARS.bat` (or `.sh`) once after updating.**

Thanks: Jaret (Njurse).

## v0.10.11

*Released 2026-10-19.*

Fixes a spawn crash with Driver 1 cars introduced in v0.10.9.

### Fixes

- Spawning in or loading a Driver 1 car no longer crashes, or on Windows, slowly flips the camera over and drops the car through the map. Driver 1 cars now keep the standard wheel models and use only their own wheel texture and palette.
- Fixed wheel drawing reading past the texture table on every car (no visible change).

Thanks: Jaret (Njurse).

## v0.10.10

*Released 2026-10-18.*

Driver 1 cars now actually get the wheels and engine sounds promised in v0.10.9.

### Fixes

- Driver 1 cars now get their own wheels and engine sounds after you re-run `BAKE_D1_CARS`. The v0.10.9 package shipped old bake tools, so a fresh bake still left them out. The bake now adds Driver 1's car sounds from `DRIVER/SOUND/VOICES.BLK` as a last step.
- The game warns once, and `BAKE_D1_CARS` says so too, when `DRIVER/D1CARS` is from an older bake that lacks Driver 1 wheels and sounds.

**If you use Driver 1 cars, run `BAKE_D1_CARS.bat` (or `.sh`) once after updating.**

Thanks: Jaret (Njurse).

## v0.10.9

*Released 2026-10-18.*

Imported cars look and sound like themselves, cops stop chasing once a ride ends, and the Multiplayer pause menu is easier to use.

### Highlights

- **Imported cars sound like themselves.** A car from another city uses that city's engine, idle and horn, including cars loaded mid-game.
- **Driver 1 cars use Driver 1 sounds.** Every Driver 1 car shares Driver 1's generic engine and idle, as in the original game.
- **Imported wheels look right.** Tyres and hubcaps on imported cars now match their own city's cars (no more garbled Rio wheels or Havana hubcap wedges).
- **Cops stop chasing after a game over or respawn.** Pursuing police go back to normal traffic instead of ramming you or stopping dead in the road.

### Multiplayer

- The Multiplayer pause page lists the most used options first: Respawn, Vehicle Options, Warp To Player, Player Color, then Invincibility and Immunity, with Kick player and Write diagnostics now at the bottom. "My colour" is now "Player Color".
- Vehicle Options opens on the car you are driving. The Palette row follows the car you select, and "Respawn as this car" applies a palette-only change.
- Dedicated servers show "[Admin]" before a server admin's name in chat (players need this version to see it).

### Fixes

- Picking a city's special car on that city's own level no longer messes up the colours of the level's own special car.
- Picking a car in Take a Ride that the `import` setting already loads now rides that car instead of saying no slot is free.
- Cars dent again in crashes. With the crumple module off (the default), bodywork had stopped showing any damage.
- Traffic honks at you again when you block it. Civilian car horns had been switched off.

Thanks: Jaret (Njurse).

## v0.10.8

*Released 2026-10-18.*

A quick online follow-up to v0.10.7. Some players on dedicated servers were still being
put back on the road (and repaired, with their felony cleared) when someone else joined or
picked a car. We have not been able to pin down the exact cause yet, so this update adds a
hard safety guard plus clear logging: another player joining, picking or spawning a car can
no longer rebuild, move, take over or remove your own car.

### Fixes

- Another player's car pick, spawn, car updates, traffic or leaving can no longer reset,
  move or remove your car; any such attempt is skipped and written to the log as
  `[mp] ignored remote ... targeting local car`.
- Every online respawn and join placement now logs why it happened (`[mp] respawn reason:`
  / `[mp] place-self reason:`) and the last network message received, so if a reset still
  happens, the log shows exactly what caused it. Please send us your log if you see one.
- Fixed a crash when changing car online after leaving an imported car (a cleared car
  slot could come back with no car data).

## v0.10.7

*Released 2026-10-18.*

A small online update. Respawning now puts you back on the road a short drive away
instead of on the spot you crashed, Restart is gone from online games, and players
already in a match should no longer be reset when someone joins. Server admins also get
private `!login` and configs that pick up new settings by themselves.

### Highlights

- **Respawn somewhere new.** Respawn from the pause menu, or after a wreck, now puts you
  on a clear road roughly 60–150 m away, facing along the road and away from other
  players. If there is no such road nearby, you go to the nearest road as before.
- **No more Restart in online games.** Restart, Retry and Play Again are no longer in
  the pause and end-of-ride menus during an online game, where they could get stuck.
  Use Respawn on the Multiplayer page instead.

### Fixes

- **Joining shouldn't reset other players any more.** When someone joined, players
  already driving could be put back on a road near the start with their damage and
  wanted level cleared. A new player's car can no longer take over a car someone is
  driving. If it still happens to you, please send us your log from that session.
- **`!login` passwords stay private.** A `!login` line (or any `!` command) is never
  shown to other players, and the server log shows it as `!login ****`. In games hosted
  from the game itself, `!` command lines are no longer sent to other players.

### For server admins and updating

- **Update your server for this release.** Pull the latest server files and restart
  `dediserver.py` (and `masterserver.py` if you run one). That brings the `!login`
  privacy fix and config auto-upgrade:
  - On start, the server adds any new settings to your `dediserver.json` or master
    config, with their default values, and logs which ones it added.
  - Your existing settings are never changed or removed. The old file is kept as
    `.bak`, and a config with nothing missing is left untouched.
- No protocol changes: v0.10.6 and v0.10.7 players can play together. The in-game
  updater offers v0.10.7 as usual.

## v0.10.6

*Released 2026-10-18.*

Car colours are fixed and you can now pick them before you drive. Changing car no longer
leaves you with broken colours, and the Take a Ride car select has a Palette picker.

### Highlights

- **Pick your car's colours in Take a Ride.** The car select has a new Palette row
  (Left/Right) showing n/N for the selected car. Single-palette cars, such as every
  Driver 1 car, show 1/1. The car spawns in the palette you pick.

### Fixes

- **Car colours no longer break after Change car.** The pause menu's Change car now checks
  the palette you chose on one car against the car you switch to. A car with a single
  palette (every Driver 1 car, specials, cops) uses its own colours, and the Palette row
  shows 1/1 there. Your choice comes back on a car that has it. The same check covers
  spawns, respawns, and the car kept across a map change or reconnect.
- **Other players' cars always draw correctly.** If a peer or an older client sends a
  palette its car doesn't have, that car is drawn in its own colours instead of broken ones.

### For server admins and updating

- No protocol or config changes. Mixed v0.10.5 and v0.10.6 clients and servers can play
  together. The in-game updater picks up v0.10.6 as usual.

## v0.10.5

*Released 2026-10-18.*

### Highlights

- **Update checker and one-click update.** At start the game checks for a new
  release in the background and shows what changed. *Update JERICHO (Restart)*
  downloads it, checks its SHA256, installs it over your folder (keeping your
  settings) and restarts the game. You can also say *Remind me next launch* or turn
  the check off.
- **Dedicated server grown up.** Chat commands (`!help`, `!who`, `!kick` with a
  reason, `!cops`, `!difficulty`, `!motd`, ...), admins by player id or password,
  plugins, time of day and weather, and `!vote <city>`. Everyone reconnects
  automatically when the city changes.
- **On-foot multiplayer.** Players on foot walk and run properly for everyone, the
  dedicated server relays them, you can warp to someone on foot, and being busted or
  drowned on foot no longer ends your match.
- **Pick your car's colour.** Choose a palette in Change car or press SQUARE on the
  car select. Everyone sees the colour you picked.
- **Dedicated server parity.** Cars show straight away, cops follow the server's
  setting, ping, rx/tx and loss are real, and joins show the player's version and mods.
- **Chat.** Typing no longer drives your car. Chat shows 10 lines, keeps its history
  while you type, pages with PgUp/PgDn, and `chat_hold_seconds` sets how long lines stay.

### Fixes

- Cops: other players crashing into walls no longer raises your felony; cop cars
  no longer get corrupted meshes; the siren works after Change car.
- Live joiners spawn on a road away from others; respawned cars face along the road.
- Leavers' cars and on-foot players are cleaned up; nametags stay visible at the
  sides of a widescreen.
- The window title shows the release version again.

### For server admins and updating

- **Back up `JERICHO/CONFIG/` and `config.ini` before updating** (good practice; the
  updater keeps them).
- `config.ini` is no longer overwritten: releases ship `config.default.ini`, and the
  game creates `config.ini` from it when you have none.
- `dediserver.json` is no longer shipped or tracked. The server creates it from
  `dediserver.example.json` on first start; an existing one is left alone.
- **Updating from v0.10.4:** that version's `update_jericho` can break halfway through
  when it overwrites itself. Copy it somewhere else and run the copy, or just
  download v0.10.5 by hand. From v0.10.5 on, the in-game updater and the scripts
  handle this.

### All changes

- **Update check.** After the loading screen the game checks GitHub once, in the
  background (no wait when offline), and when a newer release is out shows its changes
  before the main menu: *Update JERICHO (Restart)* downloads, verifies and installs it
  with `update_jericho` and restarts the game; *Remind me next launch*; or *Go away and
  leave me alone* turns the check off (`update_check=0` in `JERICHO/CONFIG/jericho.ini`).
  It also tells you when the release you have was **re-cut** (rebuilt under the same tag
  since you installed it). A `Release_dev` build updates to the `Release_dev` download.
  Dev builds can force the screen with `-forceupdatecheck` (README, dev tooling).
- **Your `config.ini` is no longer overwritten by a new download.** Releases ship
  `config.default.ini`; the game creates `config.ini` from it when you have none.
- **`update_jericho` keeps your flavour** (a `Release_dev` install updates to
  `Release_dev`), records what it installed in `JERICHO/CONFIG/installed.json`, and no
  longer trips over its own replacement mid-update.
- **Join toast.** A host now shows who joined with their version and a short mods
  checksum, e.g. "Bob joined (v0.10.4-dev, mods 3fa2c1)"; a dedicated server announces
  the same in chat. Older clients show "?" for the version. No protocol change.
- **The window title shows the release version again**, not the name of the latest
  non-release tag (`git describe` now only considers `v*` tags).

- **Remote on-foot players walk properly.** A remote Tanner no longer gets stuck in
  the walking-backwards animation: it now mirrors the owner's heading and speed and
  plays the matching idle, walk or run clip (reverse only when the owner backs up),
  and stands idle if their poses stop arriving.
- **Leavers are cleaned up.** When a player leaves or drops, their on-foot Tanner and
  the car they last got out of are removed for everyone, unless another player has
  taken that car. The dedicated server now sends the updated roster at once.
- **Faster late-join placement.** A live joiner's car is placed on the road on the
  first frame it exists (retrying while roads stream in) with the camera snapped,
  instead of sitting on the host for 15 frames and then jumping.
- **Dedicated server chat commands and admins.** Lines starting with `!` or `/` are
  commands, answered privately and not shown to others: `!help`, `!whoami`, `!who`,
  and for admins `!kick`, `!cops on|off`, `!difficulty 0-2`, `!motd`, `!say`. Admins are
  listed by player id in `dediserver.json` (`!whoami` shows yours) or log in with an
  optional `admin_password` (`!login`, rate limited).
- **Per-install player id.** The game generates a random id once, keeps it in its
  own obfuscated, checksummed file `JERICHO/CONFIG/player.id` (an older `[mp] player_id`
  is moved there; a damaged file is kept as `player.id.bad` and a new id made), and sends it when joining, so a server can recognise you. Older servers ignore it;
  no protocol change. It is a bearer secret, not a login. Read yours with `!whoami`, the
  game log, or `python JERICHO/MODS/mp/tools/player_id.py`.
- **Dedicated server relays on-foot players and traffic.** It dropped both message
  types, so on a dedicated server nobody saw a player walking around, nor the cars
  and police another machine was driving. It now forwards them like a game host does.
  Car bumps (to the player hit), car colours (the whole table, late joiners included)
  and mods' network channel are forwarded too.
- **Car palette choice.** Change car menu (pause > Vehicle Options) has a
  "Palette: N/6" row (left/right) that repaints your car at once; the frontend car
  select cycles it with SQUARE (a notice shows "Palette N/6"). Saved as `[mp] palette`
  in mp.ini and used for the next spawn. Palettes a city never filled fall back to the
  car's base colours.
- **Palette sync (#31).** The car pick (JPCC) now carries the palette (MP_CAR
  reserved[0], flagged by reserved[1]; no protocol bump) and the dedi keeps the HELLO /
  pick palette for the roster, so late joiners see the right colour before the owner's
  first carstate; the host's roster follows the carstate palette too.
- **Nametags at the screen sides (widescreen).** A tag is kept while its car is still
  partly on screen (pinned to the edge) instead of vanishing when the car's centre
  reaches the edge.
- **Corrupted car meshes until respawn (D1 cop cars).** A carhacks hot load that builds
  a model into a resident slot now rebuilds the drawn vertex buffer of every car already
  on that slot (keeping damage); before, a car pinged in before the import landed kept
  the old model's vertices under the new polys. As a safety net, the existing
  "STRETCHED VERTEX" check now rebuilds a car's mesh the way a respawn does.
- **MP: no game over on foot.** Being busted by a cop, drowning or a train while on
  foot opened the game-over menu over a session (camera lost its target, rejoin
  needed). It is refused like the in-car wreck already was: not dying, felony cleared,
  pulled out of the water to the level start if drowning.
- **MP: live joiners spawn on a road away from others**, not on the level start where
  the host came in: a random road spot 1.5-4.5k units out, clear of other players'
  cars by 2000 units, facing along the road (falls back to the start and logs).
- **MP: respawned cars face along the road** (the road's direction nearest the car's).
- **MP: an on-foot pose relayed by the in-game host must describe its sender** (the dedi
  already enforced this).
- **`chat_hold_seconds`** in `[mp]` of mp.ini (2..120): how long a chat line stays at
  full brightness before fading. Default **12 s (was a fixed 20 s)**; new engine call
  `jer_console_set_chat_hold()`.
- **Auto-reconnect keeps a car picked by slot**: a car-select slot is per city, so the
  rejoin now remembers the model on the road instead of skipping the restore.
- **Auto-reconnect on a server city change.** A passed `!vote` now kicks with a rejoin
  flag (KICK `reserved[0]`, no protocol bump); the client says "Server changing city -
  reconnecting...", re-joins the same server through the normal join (retries ~20 s,
  Esc cancels), loads the new city and restores its previous car (model + city, via
  Change car; falls back to the default and logs if it can't). Normal kicks never
  reconnect. Plugin API: `kick(..., rejoin=True)`. Car colour is not carried over.
- **Kick reasons.** `!kick <slot|name> [reason]`, console `kick <id> [reason]` and the
  plugin `kick(player, reason=None)`: the kicked player sees "Kicked by admin: <reason>"
  (an optional 64-byte text tail on the KICK frame, cut to 63 bytes on a UTF-8
  boundary; old clients still get the stock message), chat is told and the log keeps it.
  No reason = unchanged. The in-game host's pause-menu kick is unchanged (no text entry).
- **Typing in chat no longer drives the game.** While the MP chat prompt is open, all
  pad/keyboard game input (driving, horn, handbrake, camera, pause...) is blocked via the
  new engine call `jer_input_block()`; keys held when it closes are ignored until
  released. The car coasts; other players still see it move.
- **Chat shows 10 lines** (was 8), so a server `!help` fits; PgUp/PgDn page by 9.
- **`dediserver.json` is no longer tracked.** The repo and packages ship
  `dediserver.example.json`; the server creates your `dediserver.json` from it on
  first start and never overwrites one, so pulls and updates keep your settings.
  **Git checkouts: back up your `dediserver.json` before pulling this change**
  (pulling deletes an unmodified tracked copy; see the dedicated server README).
- **Dedicated server: `!vote <city>`.** Players vote the server onto another city; on a
  majority it saves the city, updates the listing and asks everyone to rejoin.
- **Siren works after Change car.** Changing into a police car lit the light bar but the
  siren stayed silent until you got out and back in; the car's sounds now follow the change.
- **Chat history.** While typing a chat message, the last chat lines show again even
  if they had faded, and Page Up / Page Down scroll back through the last 48 lines.
- **Scoreboard CAR column names the car.** It showed the level's resident slot
  ("car 3"); it now shows `city:model`, the way car selection identifies a car.
- **Dedicated server shows a player's car straight away.** It now handles the car pick
  like a game host: the roster lists the chosen car at once instead of after the
  player's first position update.
- **Scoreboard rx / tx / loss for every player.** The host (or dedicated server) now
  shares each player's link stats in a new optional message, so the columns show
  values instead of "--" for other players. Older games ignore it. A dedicated server
  reports loss as unknown ("--").
- **Dedicated server measures ping.** It sent 0 ms for every player in the roster;
  it now pings each client and reports the round trip, like a game host.
- **Warp to a player on foot.** "Warp to player" refused anyone out of their car; it now
  lands you beside where they are standing.
- **Multiplayer cops fixes.** Another player crashing into walls or fences no longer
  raises *your* wanted level. Your patrol cops are no longer deleted when another
  player is nearby. With cops on, each machine keeps one traffic slot free for a cop,
  so police still turn up when the streets are full.
- **Dedicated server now applies its cops setting.** It sent "no rules" to every
  player, so cops were off whatever `dediserver.json` said; the configured rules
  now reach players.
- **Time of day and weather for dedicated servers:** `"time_of_day"` (dawn/day/dusk/
  night) and `"weather"` (clear/rain/wet), plus admin `!time` / `!weather` (from the
  next level load).
- **More admin tools:** `!admin add|remove|list` (saved to `dediserver.json`),
  `!motd save`, `!help <command>`, join/leave announcements, and admin actions are
  logged with who ran them. Player ids are shown as standard UUIDs and created at
  first game launch.
- **Dedicated server plugins.** The server is now a small core plus plugins
  (`commands`, `admin`), and you can add your own in its `plugins/` folder (see the
  dediserver README; `example_hello.py` shows how).

## v0.10.4

### Headline fix: the player car no longer drives at "fast-forward" speed
Since v0.10.3 your own car was moved **twice per physics step** whenever no other car
was close, and dropped back to normal speed the moment traffic came alongside. It
was a missed condition in `GlobalTimeStep` (`handling.c`) left by the 32-car change,
not the clock and not the handling data. The player car is moved once per step
again, exactly as stock.

### Internet play: discovery server and dedicated server
Landed Oct 16-17 and included in the refreshed v0.10.3 downloads; listed here for
anyone updating from an earlier v0.10.3 or v0.10.2 install.
- **Online server browser** - *Multiplayer -> Online* lists servers from the
  discovery server (server name, players, game mode, city, ping) and joins one
  directly, with a *Manual address* row as a fallback. LAN discovery still works.
- **Discovery server by default** - installs point at the project's discovery server
  (`http://jerichomp.animetiddi.es:8100`). A hosted session registers itself and
  heartbeats its player count; set the address empty for LAN-only.
- **Dedicated server ships in the packages** - leave a match running without a
  player hosting: config checks, a mod policy with readable refusals, a console with
  chat, a message of the day for each joiner, and `--advertise-host` / advertised
  port for servers behind NAT or docker. Updates keep your `dediserver.json`. The
  discovery (master) service itself is not shipped.
- **16-player lobbies** - up to host + 15, a paged lobby, and a fixed traffic pool so
  the city doesn't empty as players join. Joiners spawn on a random road point facing
  along the road. The protocol version changed: **everyone must update together**.
- Hosting from the in-game menu is not available yet (#20); host with the
  `mp_host` / `PLAY_HOST` scripts or a dedicated server.

### Other fixes in this release
- **Exactly 30 sim steps per second on any display.** The step gate keeps the
  leftover time from each frame, so high-refresh monitors no longer run slightly slow
  and players on different refresh rates stay in step. After a stall (loading,
  alt-tab) the game resumes at normal speed instead of rushing to catch up.
- **Multiplayer:** fast-forward (BACKSPACE, map screen) is locked for the whole
  session, including level load and the countdown.
- **Take a Ride after online play:** a player who joined someone else's match and
  quit back to the menu could not start a single-player Take a Ride (the game still
  treated them as in the old session). Leaving a match now ends the session.
- **Credits page:** *Options -> JERICHO -> Credits* now opens a two-column credits
  screen - JERICHO by Jaret (Njurse), special thanks to Commando52Colton (advice on
  palette and texture paging, mission script research), and thanks to the REDRIVER2
  / OpenDriver2 authors - instead of a few console lines.
- **Multiplayer chat is no longer cut off.** A dedicated server's long message of
  the day (and its `say` lines) now arrive whole, split over several chat lines
  instead of being cut at 95 characters; chat rows wrap inside the screen instead of
  losing their last letters at the right edge; a long line you are typing shows its
  end rather than running off screen. The chat area and input line sit a little
  higher, clear of the bottom edge.
- **Attract-mode demos no longer softlock the game.** When the idle demo's replay
  (`REPLAYS/ATTRACT.n` from your Driver 2 data) is missing or unreadable, the game
  goes back to the menus instead of hanging on the loading screen.
- **Version shown:** the window title is the full build version (for example
  `JERICHO 0.10.4`, or `JERICHO 0.10.4-3-gabc1234-dev` for a dev build; `-dirty`
  only on a build from modified sources), and the Options screen shows it small at
  the bottom-left.
- **Driver 1 cars no longer pull to one side.** Cars ported from Driver 1 (d1cars)
  could have the two wheels of an axle placed unevenly, or a centre of gravity off the
  centre line, left over from re-proportioning a Driver 2 donor. They are now made
  left/right symmetric as they load (stock Driver 2 cars untouched), and the bake no
  longer produces the offset. The log says `d1cars: symmetrized ...` for each car it
  corrected.
- **Take a Ride is always called Take a Ride.** The server browser, join log and
  advertise log named the mode from the cops setting ("COPS N ROBBERS" with cops on);
  they now name it from the server's game mode, so cops on/off no longer renames it.
- **Release re-cuts refresh their notes.** Moving a release tag used to leave the old
  "What's new" text on the existing GitHub Release; the publish job now rewrites that
  section from CHANGELOG.md every time.
- **Your own chat shows up on a dedicated server.** The dedicated server relayed a
  player's line to everyone except the sender, but the game only prints its own
  line when the server echoes it back, so on a VPS/dedicated server you never saw
  what you typed. It now echoes to everyone; each received line is also logged
  (`[mp] chat from ...`).
- **Dedicated server rules are readable and default to cops on.** `dediserver.json`
  takes `"cops"`, `"cop_difficulty"` (0..2), `"cop_immunity"` and `"invulnerable"`
  (with matching `--cops/--no-cops`, `--cop-difficulty N`, `--cop-immunity`,
  `--invulnerable` flags) instead of a packed `"rules"` number, and `status` shows
  them in words. Existing `dediserver.json` files with `"rules": 0` are kept by
  updates and still mean cops off until you change them.
- **Map arrows in player colours:** each player's arrow on the map uses their
  preferred car colour (yours too, when you have one set).
- **Police light bars follow the car:** a cop car imported from another city
  flashes in its own city's light-bar pattern and colours instead of the host
  city's. (Siren sounds still come from the host city's bank.)
- **Options version text** is now fully on screen and white; the Credits text is
  a size larger.
- **Compile Mods is hidden in the Release build** (it stays in `Release_dev`, where
  modders use it).
- **Mod loader:** a `mod.toml` `id` can no longer point the loader at a library
  outside the module's own folder (part of #4).

### Build, release and diagnostics
- Build dependencies (premake, SDL2, OpenAL, libjpeg) are downloaded over https and
  checked against pinned SHA-256 hashes, in CI and in the setup scripts (part of #8).
- A numbered release is published only when the docs/debug/multiplayer checks pass.
- `jer_test` now fails when it should; setup scripts and CONTRIBUTING match the tree
  (part of #6, #7).
- `JERICHO_HANDLING_PROBE=1` reports `mbc=N/30` (steps in the last second with another car near),
  `resyncs=N`, and a `BEHIND` marker below 28 steps/s.

### Known issues
- Open: #2, #3, #5, #11, #13, #17, #18, #19, #20, and the rest of #4, #6, #7, #8.
- A machine that cannot draw a frame in 33 ms runs the sim below 30 Hz (no catch-up
  stepping; the probe reports `BEHIND`).
