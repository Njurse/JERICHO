# niced2: map design constraints and period notes

**Purpose.** Practical limits for designing niced2, a Nice-like city for bake. There is still no level importer, so this is design guidance, not a file format. [BLENDER_CITY_GUIDE.md](BLENDER_CITY_GUIDE.md) covers modelling hygiene; this file covers what the engine does with a city layout.

**Tags.** **[MEASURED]** read from engine source in `src_rebuild/Game/` (file named). **[ASSUMPTION]** a default or my inference; change freely. **[UNKNOWN]** not defined anywhere I found; test before relying on it.

**Metres.** Metre figures use the guide's assumed **167 units per metre** (**[ASSUMPTION]**, inferred from car size). Unit counts are the measured part.

**Era.** Late 1970s to extremely early 1980s, France (per Jaret). The bank's references (Citroën SM, DS, 2CV, Ami, Renault 18 rim) fit. Real-world facts in section 9 are from memory, not checked.

---

## 1. Size and grid

| Thing | Units | ≈ m | Source |
|---|---|---|---|
| Cell (object placement) | 2048 | 12.3 | `map.h` **[MEASURED]** |
| Region | 32×32 cells = 65,536 | 392 | `map.h` **[MEASURED]** |
| Road/surface cell | 1024 (64×64 per region) | 6.1 | `dr2roads.c` `sdGetCell` **[MEASURED]** |
| One lane | 512 | 3.1 | `GetLaneByPositionOnRoad` **[MEASURED]** |
| Angle | 4096 = full turn | 0.088° step | `& 0xfff` throughout **[MEASURED]** |

- Only a **2×2 barrel of regions** is resident. Neighbours are queued only within ~13 cells (~160 m) of a region edge (`map.c`, `map-streaming.md`). **[MEASURED]**
- **Suggested size: 3×3 regions (~1.2 km square) [ASSUMPTION].** Real Nice is far bigger; compress it. Max map size and stock city sizes: **[UNKNOWN]**.
- Odd or unequal region counts: **[UNKNOWN]**. The road-data buffer is picked from cell parity XOR'd with `regions_across/2 & 1` and `regions_down & 2` (`dr2roads.c`). Use even counts until tested **[ASSUMPTION]**.

**In short:** 3×3 regions, even counts, one cell is 12 m, one lane is 3 m. Everything else sits on those.

## 2. Straights and junctions

- **Straight:** midpoint, length, 12-bit angle, lane count, direction bits, AI bits, 4 connections (`dr2types.h`). **[MEASURED]**
- **Straight angle must be 0 to 2047 (half a turn).** `GetNodePos` sets cars "confused" for a straight with angle ≥ 2048; the opposite direction is done with lane-direction bits (`civ_ai.c`). **[MEASURED]** So an authored road at 200° must be stored as 20° with its lanes flipped.
- **Junction:** exactly **4 exit slots**, a flags word, no geometry of its own. **[MEASURED]**
- **Junction turns are ±90° or straight on:** civ AI treats exit offsets as −1024 / 0 / +1024 angle units. **[MEASURED]** Right-angle 4-way and T only. Y-forks, 5-way, roundabouts, oblique crossings: **[UNKNOWN]**, expect cars to go "confused" and stop.
- **Links must be mutual.** A road lists neighbours in `ConnectIdx`, a junction its roads in `ExitIdx`; if the current road isn't among the junction's exits the car stops (`exitFrom == -1`). **[MEASURED]**
- **Limits:** 8192 each of straights, junctions, curves (13-bit ids). Width = `count × 2` lanes: min 6.1 m, max ~92 m. Speed limit 0 to 3. Kerb parking flag on the leftmost and rightmost lane (parking lanes are excluded from AI driving at exits). Lane direction and AI enable are per lane **pair**. **[MEASURED]**
- **Lanes carry across a junction by index**; left and right turns use the outermost lane. Keep lane counts similar on both sides **[ASSUMPTION]**.
- **Short roads carry no traffic:** a straight needs length > about `6 × colBox.vz` to spawn a civ car (`PingInCivCar`). **[MEASURED]** Roughly 14 m if `colBox.vz` is the half-length (**[UNKNOWN]**); keep road stubs ≥ 20 m **[ASSUMPTION]**.
- Driving side is data; stock content drives on the right, which suits France. **[ASSUMPTION]**
- **France's "priorité à droite" is not modelled**; AI follows junction exits, not give-way rules. **[ASSUMPTION]**

**In short:** straights take any angle in the first half-turn; junctions are 4-slot right angles; link both ends; no stubs under ~20 m.

## 3. Curved roads

- A curve is a **circular arc**: centre (`Midx`,`Midz`), `start` and `end` angle, `inside`, lane count, plus `gradient` and `height` (`dr2types.h`). **[MEASURED]**
- **Radius.** Inner edge = `inside × 1024` units (≈ `6.1 m × inside`); lane centre = `inside*1024 + lane*512 + 256` (`GetNodePos`). **[MEASURED]** Outer edge = inner + width. Smallest `inside` the engine tolerates: **[UNKNOWN]**.
- **Direction of travel:** the arc runs from `start` to `end` in increasing angle, length `(end − start) & 0xfff`. Any sweep angle is representable. **[MEASURED]** Arcs of 90° and 180° are the safest because they join right-angle junctions and parallel straights **[ASSUMPTION]**.
- **No clothoids or S-bends in one piece.** Chain arc, straight, arc **[MEASURED]** (only arcs exist).
- **How curves meet junctions and straights.** Only through `ConnectIdx` / `ExitIdx` ids. The engine does **not** check that endpoints line up in space; a car hops from the end node of one road to the start node of the next. **[MEASURED]** So a visible gap or kink is an authoring error that the engine never reports. Match endpoints to within a few units **[ASSUMPTION]**.
- **Lane sampling is coarse:** position along a curve snaps to 128 / 64 / 32 angle units when `inside` is below 10 / below 20 / else (≈ 11° / 5.6° / 2.8°) (`civ_ai.c`). **[MEASURED]** Tight bends look steppy; big radii (`inside` ≥ 20, ≥ 122 m inner radius) are smooth.
- **Curves can't spawn cars if short:** arc length `≈ angle × inside × 11/7` must exceed `6 × colBox.vz`. **[MEASURED]**
- **Curve plus kerb geometry:** buildings snap to 5.6° yaw (section 7), so a curved façade is a polyline of unique or shared segments. **[MEASURED]** for the snap; the polyline advice is **[ASSUMPTION]**.

**In short:** curves are plain arcs of any sweep, inner radius `inside × 6.1 m`; join them by id, align endpoints yourself, and use big radii for the Baie des Anges bend.

## 4. Inclines and heights

- Terrain height is stored as **one plane per 1024-unit surface cell** (`a`,`b`,`c`,`d`), height = `−d − (a·x + c·z)/b` (`sdHeightOnPlane`). **[MEASURED]** Any slope is representable; a smooth hill is a staircase of planes. A plane with `b = 0` is flat at height 0. **[MEASURED]**
- **Roads have no gradient of their own.** A straight or junction takes its height from the plane under it, so road slope = terrain slope authored per cell. **[MEASURED]**
- **Curves can ramp:** height = `gradient × (angle+2048 & 0xfff)/4096 − height`, so `gradient` is the rise per **full** turn. A 90° ramp rises a quarter of `gradient`. **[MEASURED]** Good for spiral ramps and the Corniche hairpin.
- **Multi-level (bridges, tunnels, flyovers):** cells can hold several levels, picked by the car's height (`sdGetCell`, `sdLevel`). **[MEASURED]** Authoring them: **[UNKNOWN]**.
- **Slope limits** for car handling, civ AI, ped walking, camera, and police pathing: **[UNKNOWN]**. Pathing samples `MapHeight` per node (`pathfind.c`) with no slope cut-off I could see. **[MEASURED]** (absence only).
- **Steps and kerbs are just planes.** A 15 cm kerb is a height jump between neighbouring planes; how cars take it: **[UNKNOWN]**. Use pavement ramps or model kerbs as object collision **[ASSUMPTION]**.
- **Hill advice [ASSUMPTION]:** keep the main loop gentle (a few degrees), put the steep part on one dead-end or one-way climb, test with a stock car and a police car early, and avoid putting junctions on slopes.

**In short:** heights are per-cell planes; roads don't carry slope except curves; the real slope limits are unknown, so test a hill road in an early build.

## 5. Offroad areas, surfaces, water

- **Surface ids below 32 are not roads:** 0 concrete, 4 grass, 6 water, 8 alley, 9 deep water, 11 sand, 12 pavement, 16 to 31 event surfaces. Roads are ids 32 and up. **[MEASURED]** (`dr2types.h`, `pedest.c`)
- **Cars treat grass, water, deep water and sand as "off road"** (wheel surface flag 0x80: no tyre marks; grass has its own friction path; sand and alley have their own wheel flags) (`wheelforces.c`). **[MEASURED]** Exact friction numbers per surface: **[UNKNOWN]**, measure when needed.
- **The engine does not fence cars to roads.** Nothing keeps a car on the road graph; only collision objects, cliffs (sea) and map edge do. **[MEASURED]**
- **Unmapped cells are sea.** No data returns a flat deep-water plane at height **−2048 units (~12 m below the zero plane)** (`GetSeaPlane`, `sea_plane`). **[MEASURED]** Consequences: (1) the coast is free; (2) a shoreline at height 0 is a 12 m drop, so a beach must be authored as planes sloping down toward −2048; (3) holes in your map are swimmable holes, not walls.
- **Water kills cars slowly:** all four wheels in water adds `MaxPlayerDamage/80` damage per tick; falling far below the surface triggers die-with-fade (`main.c`). **[MEASURED]** Walking peds in water: **[UNKNOWN]** (Rio has special handling in `pedest.c`).
- **Peds:** footsteps and walking differ on grass, sand, water; ambient peds only spawn on pavement (id 12). **[MEASURED]**
- **Event surfaces (16 to 31) run hard-coded per-city code** (`EventSurface`, `event.c`): Chicago bridges, Havana and Rio boats and the Havana secret base (event ids ≤ 8). **[MEASURED]** niced2's donor is HAVANA, so these ids would trigger Havana logic. Avoid ids 16 to 31 unless you mean to **[ASSUMPTION]**.
- **Beaches, parks, gravel, rough ground** work with sand (11), grass (4) and alley (8). Nice's pebble beach (galets) has no matching surface; use sand and look **[ASSUMPTION]**.
- **Map edge:** wall the playable area or let it be deep water. Both work; an unwalled land edge becomes sea **[ASSUMPTION]**.

**In short:** only a few off-road surfaces exist (grass, sand, water, alley); empty ground is sea 12 m below zero; keep surface ids 16 to 31 unused; nothing fences cars in except your collision.

## 6. Traffic, cops, pedestrians

- `MAX_CARS` 32; the top **12 slots are traffic and police combined** (`dr2limits.h`). **[MEASURED]** Fill kerbs with parked cars via parking flags instead of moving cars.
- Up to 16 resident car models on PC (5 on PSX); civilians 0..4, special car slot 11 (`dr2limits.h`). **[MEASURED]** The secret car shares this budget.
- **Police pathing:** hex grid, 512-unit steps, 128×128 obstacle map of 256-unit cells (~196 m window), obstacles from object collision (`pathfind.c`). **[MEASURED]** Gaps under ~3 m read as walls and buildings without collision are routed through **[ASSUMPTION]**.
- **Roadblocks** need spare traffic slots (`maxCivCars − numCivCars > 4`, `main.c`). **[MEASURED]** Placement rule: **[UNKNOWN]**; give the chase routes a few long wide straights **[ASSUMPTION]**.
- **Pedestrians:** spawn on pavement only, 74 to 80 m from the player, within ±512 units of height, max 15 placed (`pedest.c`). **[MEASURED]**
- Time of day is one of four states (day, dawn, dusk, night) and weather one of none, rain, wet (`sky.c`, `main.c`). **[MEASURED]** No continuous clock.

**In short:** about 12 moving cars, 15 peds, pavement everywhere peds should be, police need collision and gaps wider than 3 m.

## 7. Visibility, objects, textures

- **Draw range is a precomputed 21×21-cell visibility table (±10 cells ≈ ±123 m)** (`PVS_CELL_COUNT`, `map.c`, `draw.c`); far clip is 125,000 units on PC. **[MEASURED]** Nothing generates this table for a new level in the repo: **[UNKNOWN]**. A "within 10 cells is visible" table is the obvious first try **[ASSUMPTION]**.
- **1536 object model types** max (`MAX_MODEL_SLOTS`). **[MEASURED]** Reuse one lamp, one tree, a handful of façade pieces.
- **Object yaw is 64 steps (5.625°)** (`objcoll.c`). **[MEASURED]** Straights are any angle; buildings aren't. At the 2.8° worst case a 20 m façade drifts ~1 m. Bake slants into the mesh or hide gaps with walls and trees **[ASSUMPTION]**.
- **Textures:** 16 texture pages per streaming area, 6-bit area ids (max 64), 256×256 at 4 bits (`spool.c`). **[MEASURED]** Use a small family of façade pages with palette-row variants.
- World transparency (alpha shutters, railings): **[UNKNOWN]**. Use solid silhouettes.

**In short:** you can see about 120 m, not far; reuse a few models; texture by shared palettes; the visibility table is the unsolved piece.

## 8. Possible snafus (what is most likely to break)

| Area | Snafu | Why | Tag |
|---|---|---|---|
| Traffic AI | Cars freeze or stop at a junction | road not in the junction's exit list, or only one side of a link filled | **[MEASURED]** |
| Traffic AI | Cars "confused" on a straight | straight angle ≥ 2048 | **[MEASURED]** |
| Traffic AI | No ambient traffic on a street | segments shorter than ~6× car half-length, or no AI lane bits | **[MEASURED]** |
| Traffic AI | Weird behaviour at Y-forks and plazas | non-90° junction | **[UNKNOWN]** |
| Traffic AI | Cars hop or teleport between roads | endpoints of curve and neighbour don't align | **[MEASURED]** |
| Pedestrians | Empty pavements or empty streets | pavement not continuous, or spawn ring has no pavement | **[MEASURED]** |
| Pedestrians | Peds walk through walls | no collision on buildings | **[ASSUMPTION]** |
| Police | Cops cut through buildings or get stuck | no object collision; alleys under ~3 m | **[ASSUMPTION]** |
| Police | No roadblocks | too few free traffic slots | **[MEASURED]** |
| Visibility | Black void or pop-in at ~120 m | PVS table missing or wrong | **[UNKNOWN]** |
| Heights | Cars launch, stick or flip at kerbs and steep cells | per-cell planes, no slope limit | **[UNKNOWN]** |
| Water | Drowned at the shore | shoreline at height 0 is 12 m above the sea plane | **[MEASURED]** |
| Event surfaces | Havana boats or secret base logic fires | event surface ids 16 to 31 with a HAVANA donor | **[MEASURED]** |
| Regions | Void after a teleport; secret area missing | region not streamed; barrel is 2×2 by parity | **[MEASURED]** |
| Regions | Wrong road data on odd region counts | parity formula | **[UNKNOWN]** |
| Regions | Break at a region seam | straddler objects, road cells across the seam | **[ASSUMPTION]** |
| Secret area | Unlock area never loads | must call `jer_map_spool_to` for far warps | **[MEASURED]** |
| Models | Run out of model types | 1536 cap | **[MEASURED]** |
| Textures | Colour crush, mismatched rows | 16 colours per row | **[MEASURED]** |

**Secret-area advice [ASSUMPTION].** Give it its own region (or far side of a seam), wall it, and warp in with `jer_map_spool_to` plus the texture area. Don't let it share the 2×2 barrel with the main play area.

**In short:** most failures are either graph errors (links, angles, lengths), missing data (collision, pavement, PVS), or streaming (regions, teleports). A validator script for the first group would pay for itself.

## 9. Late 1970s to early 1980s Nice: features vs the engine

Real-world facts are **from memory, not verified**; all tags here are **[ASSUMPTION]**.

| Period feature | Engine fit | Advice |
|---|---|---|
| **Promenade des Anglais:** very wide sea road, palms, beach below | Easy: wide roads, sand surface, sea is default | 4 to 6 lanes plus parking, pavement, sand strip, then unmapped sea. Author the beach sloping toward the sea plane. Compress length. |
| **Palm and plane-tree rows** | Yes | One tree model, repeated. Also hides the 120 m cut-off. |
| **Place Masséna and other plazas, roundabouts** | Partly (4-way 90° only) | Rectangular approximation or a ring of curves with right-angle entries; test one early. |
| **Diagonal streets** | Straights yes, junctions no | Through-straights with right-angle cross streets. |
| **Vieux Nice narrow lanes** | Not as roads (min 6 m) | Alley or pavement, pedestrian district, no AI cars. Good for secret car or unlock mission. |
| **Château hill, Corniche roads** | Representation yes, behaviour unknown | Gentle slopes; spiral ramp with a curve `gradient`; test early. |
| **Paillon river** | Multi-level unknown | Treat as covered under a flat road for now. |
| **Façades:** ochre, terracotta, pastel, shutters, balconies | Texture-limited | A few palette rows; bake shutters into the texture. |
| **Street furniture:** Morris columns, tabac "carotte" signs, green pharmacy crosses, phone booths, awnings, café terraces | Static objects | Cheap, very period; watch the 1536 type cap. |
| **Signage:** French triangular warnings, blue direction signs; no Latin-American or US shapes | Texture and models | Replace stock Havana sign textures where visible **[UNKNOWN]** which ones are baked into donor pages. |
| **Plates:** department code 06 (Alpes-Maritimes) | Car texture | Mention in car-bank texts when you paint plates. |
| **Cars, civilian mix:** Renault 4, 5, 12, 18; Peugeot 104, 504, 305; Citroën 2CV, Dyane, GS, CX, Visa; Simca 1100, Talbot Horizon, Fiat 127; mopeds and Vespas | Car import | The SM is out of production by 1975 but still around, so fine as a rare cruiser. The 5 civilian slots fix the mix. |
| **Buses:** Renault PR100 era | Needs a bus model | Optional large vehicle; check car size limits **[UNKNOWN]**. |
| **Police:** Police nationale in blue Renault 12/R5 or Peugeot 504, kepi uniforms; Gendarmerie in blue-grey vehicles out of town | Slot 3 override | See `reference_material/PR-police-force-override.md`. Two-tone horn file is in the bank. |
| **Fashion (peds):** flared trousers and wide collars until ~1979, polo shirts and tracksuits by ~1981, sunglasses, beachwear on the promenade | Ped palettes (`pedhacks`) | A handful of ped palette rows; light beach clothing near the coast. |
| **Radio:** state stations plus Radio Monte-Carlo and Europe 1; FM "radios libres" were pirate until about 1981 | Radio feature | A good period hook: pirate FM stations as the secret content, disco and chanson era tracks |
| **No tram** (closed 1953, modern one 2007) and no modern street furniture, bollards, or mobile phones | n/a | Don't add rails or phones. |
| **Dense traffic** | Fights the engine | Parked cars instead. |
| **Long open seafront sightlines** | Fights the engine (120 m) | End streets with a bend or building. |
| **Whole-city scale** | Fights the engine | 1.2 km square, three zones (sea strip, boulevard grid, hill and old town). |

**In short:** the promenade, trees, street furniture, cars and fashion all suit the engine; plazas, narrow old town, sightlines and traffic density fight it, and the answers are to simplify to right angles, make the old town pedestrian, and fake the distance.

## 10. First-layout checklist and open questions

- [ ] 3×3 regions, even counts, secret area in its own region.
- [ ] Roads ≥ 6 m, every segment ≥ ~20 m, every link mutual, all straights stored at angle 0 to 2047.
- [ ] All junctions 4-way or T at 90°; curves with endpoints aligned to neighbours.
- [ ] Planes authored for slopes and beach; shoreline ramps to −2048.
- [ ] Pavement beside every street; collision on every building; edge walled or open to sea.
- [ ] No surface ids 16 to 31.
- [ ] Parked cars in parking lanes, not heavy moving traffic.
- [ ] A short validator: link symmetry, angle range, segment length, endpoint gaps.

**Open questions:** (1) PVS table generation; (2) slope and kerb limits; (3) non-90° junctions and roundabouts; (4) odd region counts; (5) multi-level authoring; (6) real units per metre; (7) is `colBox.vz` a half-length; (8) which signs and plates are baked into the donor's texture pages.

*Engine references: `src_rebuild/Game/C/{map.h,map.c,dr2roads.c,dr2roads.h,civ_ai.c,pedest.c,pathfind.c,draw.c,spool.c,objcoll.c,event.c,wheelforces.c,main.c}`, `src_rebuild/Game/{dr2types.h,dr2limits.h}`.*
