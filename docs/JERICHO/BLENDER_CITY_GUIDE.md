# Blender city project: modelling constraints (the "bible")

**Purpose.** There is no level import yet; only vehicle and pedestrian import exist. This guide lists the constraints the engine and the existing car/ped pipeline already impose, so a Blender city built now needs as little rework as possible later.

**How to read it.** Each item is tagged:
- **[MEASURED]** read from engine source or measured on game data in this repo.
- **[PIPELINE]** a rule of the existing car/ped bake tools (these tools do not import levels).
- **[ASSUMPTION]** my sensible default. Nothing in the repo defines it. Change it freely.
- **[UNKNOWN]** not defined anywhere yet. Don't design around it.

Sources: `src_rebuild/Game/C/map.h`, `JERICHO/MODS/carhacks/docs/FORMATS.md`, `JERICHO/MODS/bake/docs/{DRIVER1,CAR_BAKE,SPOOFED_CITIES}.md`, `JERICHO/MODS/bake/tools/car/bank-schema.md`, `JERICHO/MODS/bake/tools/ped/docs/PEDESTRIAN-AUTHORING.md`, `src_rebuild/Game/C/JERICHO/docs/{map-streaming,textures}.md`.

---

## 0. Map units in plain English (read this first)

There are only **three sizes** to care about. Everything else follows from them.

| Unit | Size in engine units | Size in Blender (assumed 167 units/m) | What it is for you |
|---|---|---|---|
| **Cell** (the "tile") | 2048 × 2048 | about **12.25 m × 12.25 m** | The smallest grid square. Snap roads, buildings and props to it. |
| **Region** (the "chunk") | 32 × 32 cells = 65,536 × 65,536 | about **392 m × 392 m** | The streaming chunk. The game loads about 4 of these at a time. One Blender collection per region. |
| **Map** | a whole number of regions across and down | your choice | Make width and height a multiple of 32 cells (one region). |

**How many do I need?** Pick the map size in regions, then multiply:

| Map size | Cells | Approx. size in Blender |
|---|---|---|
| 1 × 1 region | 32 × 32 (1,024 cells) | 392 m square, a tiny test map |
| 2 × 2 regions | 64 × 64 (4,096 cells) | 784 m square, a good first city |
| 3 × 3 regions | 96 × 96 (9,216 cells) | 1.2 km square |
| 4 × 4 regions | 128 × 128 (16,384 cells) | 1.6 km square |

**My suggestion [ASSUMPTION]:** start with **2 × 2 regions**. The maximum map size is **[UNKNOWN]**, and stock cities are much larger, so a small map is safe. You do not need to fill every cell; empty cells are fine.

**What you actually have to do:** keep a 12.25 m grid on, snap to it, and keep each object inside one region. Do not worry about cell numbers beyond that.

---

## 1. What exists and what doesn't

- **[MEASURED]** A city is one `LEVELS\<CITY>.LEV` container with four parts: DATA1 (level description, car models, car palettes), TPAGE (texture pages and CLUTs), DATA2 (level data) and SPOOL (streamed data). Our tools only read and write the car and ped lumps (models, `LUMP_PALLET`, `LUMP_TEXTUREINFO`).
- **[UNKNOWN]** How world geometry (road surfaces, building models, cell/region packing, collision, road/junction/traffic data, lighting) would be authored or baked from Blender. No tool, schema or doc for that exists in the repo. Stock level data is a large undocumented binary. So this guide covers *modelling hygiene*, not a file format.
- **[UNKNOWN]** Driver 1 level geometry has not been transplanted either. `SPOOFED_CITIES.md` states that only the cars travel.

> **In short:** no level format exists yet. This guide is modelling habits, not a file format, and unknowns are flagged.

## 2. Units and scale

- **[MEASURED]** Engine world units are integers. One map **cell is 2048 units** (`MAP_CELL_SIZE`; every D2 city reports 2048). One **region is 32×32 cells = 65,536 units** per side (`MAP_REGION_SIZE`, though the engine reads it from the level header too).
- **[MEASURED]** Reference sizes in engine units (stock Driver 2 car medians): about **284 wide × 176 high × 752 long**. A Driver 1 level used 3000-unit cells, hence the 2048/3000 factor the bake applies to D1 cars.
- **[ASSUMPTION]** Real-world scale: a ~4.5 m car is ~752 units, so **1 Blender metre ≈ 167 engine units**. The repo doesn't state this. It's inferred from car size, and a car is the only real-world anchor. Pick it, write it down in the .blend, and keep it.
- **Recommended setup (assumption):** set Blender Unit Scale to 1.0 and metres. Model the city in metres. Keep a "car ruler" empty or reference car (4.5 × 1.8 × 1.4 m) in the scene. Keep one exporter constant (`ENGINE_UNITS_PER_METRE = 167`) so the whole project can be rescaled in one place if the real figure differs.
- **Block sizes:** a cell is 2048 units ≈ **12.3 m**. A typical city block is therefore several cells. A road lane (~3.5 m ≈ 585 units) is about 0.29 cell. Think in cells when laying out roads.
- **[PIPELINE] Existing exporters use their own scales** (peds: 1/1024 of engine units in a bindpose OBJ; cars: engine units, or D1 units × 0.68267). Don't copy those for the city. For the city, choose the metre-based scale above.

> **In short:** model in metres at normal Blender scale and keep one ~4.5 m reference car in the scene. One metre is about 167 engine units (assumed, from car size). A cell is about 12.25 m, which is roughly one city-block-sized square, and a lane is about a quarter cell wide.

## 3. Axes and orientation

- **[MEASURED]** The engine is **Y-down**: up is **negative Y**, in world coordinates and in car models. Car OBJs the bake reads keep this convention (lamp positions: "up is negative y, as in the OBJ"). Car bake modes `flipy` / `full` exist because Blender's OBJ export is Y-up or Z-up.
- **[PIPELINE]** Ped OBJs are authored **Blender Z-up**. Car OBJs rely on the bake's `--flip-y` / `--flip-z` options and on triangle winding flips (`obj2geom.py`). Stored normals are inward (cross(u,v)); the bake negates them.
- **[ASSUMPTION]** Author the city in plain **Blender Z-up, right-handed, +Y forward** and put every axis swap in one exporter step (Z→−Y for up, handedness flip plus reversed winding). Never bake an axis swap into the mesh. Mark one world corner as origin and keep the map centred on it (see section 5).
- **[MEASURED]** Cell positions are computed relative to the map centre (`nearCell = (cellx − cells_across/2) × 2048`). The map's origin is its centre.
- **[ASSUMPTION]** Face normals outward in Blender, consistent winding, no flipped faces. Check with Face Orientation overlay. The bake adjusts winding; it cannot fix mixed winding.

> **In short:** model in ordinary Blender (Z up). The engine is Y-down, but that swap happens at export, so don't pre-rotate your meshes. Put the map's centre at the Blender origin. Keep faces pointing outward and consistent.

## 4. Geometry budgets

The repo gives no hard per-model poly cap for world models. What it does give:

- **[PIPELINE]** Primitives are **triangles and quads only** (FT3/FT4 flat-textured; GT3/GT4 Gouraud-textured). Ped bakes refuse anything else. Triangulate or keep clean quads; no n-gons.
- **[PIPELINE]** Models use **integer vertices**, so keep geometry in whole-unit precision at your chosen scale. Avoid sub-unit details (at 167 units/m, 1 unit ≈ 6 mm, fine in practice).
- **[PIPELINE]** Cars supply `clean`, `damaged` and `low` variants of each model. If the city later has destructibles or LOD, expect the same triple pattern. **[ASSUMPTION]**
- **[ASSUMPTION]** Keep buildings and props to a **PS1-era budget**: tens to low hundreds of polys per object, one material per page section, no subdivision, no modifiers left unapplied. Don't model interiors. A poly cap will exist somewhere in the engine's per-region buffers, but its value is **[UNKNOWN]**; measure it when level import starts.
- **[MEASURED]** Streaming window is **four resident regions** (a 2×2 barrel). Whatever you build must tolerate that only ~4 regions (4 × 65,536 units square) are loaded at once. Don't plan on view distances larger than that.

> **In short:** triangles and quads only, low poly (tens to low hundreds per object), no unapplied modifiers. Exact limits are unknown. Design so that about 4 regions (about 784 m square) are all that is ever loaded at once.

## 5. Chunking: modular layout

- **[MEASURED]** The engine's world grid: **cell 2048 units, region 32×32 cells**, cell lookups are `x / 2048`. Maps are rectangular (`cells_across` × `cells_down`), with every real level region a fixed size.
- **[ASSUMPTION]** Mirror this grid in Blender:
  - A 2048-unit cell ≈ **12.25 m** at 167 units/m. Make a 12.25 m grid in the scene (or use snapping increments).
  - Make **one collection per region** (32×32 cells ≈ 392 m square) named `REG_<x>_<z>`, and objects inside it named by cell. Keep each object inside one region and ideally inside one cell, never straddling a region border. Roads crossing a border should have a seam exactly on the border.
  - Total map size: pick a multiple of 32 cells. A small first city is 2×2 regions (64×64 cells ≈ 784 m square). **[ASSUMPTION]** Total size caps are **[UNKNOWN]**; stock cities are far larger.
- Put the origin of the map at its centre (see section 3), with region borders on multiples of 32 cells from there.

> **In short:** the grid you follow is **cell = 12.25 m** and **region = 32 × 32 cells = 392 m**. Make one collection per region, keep objects inside one region, and make the map a whole number of regions. Start with 2 × 2 regions (64 × 64 cells).

## 6. Textures and palettes

These are measured limits that apply to anything that ends up on a PSX texture page, including the future world.

- **[MEASURED]** A texture page is **256×256 pixels at 4 bits per pixel** (16 colours per palette row). On disk it is `0x8000` bytes. Pages are RLE-compressed in the level, and sectors are 2048-byte aligned.
- **[MEASURED]** Colours are **RGB555** (5 bits per channel, plus 1 STP bit). Quantise your art to this look.
- **[MEASURED]** A polygon names `texture_set` (which page) and `texture_id` (which CLUT row / sprite on it). A page can hold several CLUT rows, so a page can carry several 16-colour variants, but **one texel region = one 16-colour row**. Design each texture as a ≤16-colour image from the start. The bake can quantise, but busy art gets crushed (see the BUICK page note in `CAR_BAKE.md`).
- **[MEASURED]** There are up to 128 page "sets" at once in the engine arrays, but **VRAM is effectively full**; every extra page costs something else (`textures.md`, `SPOOFED_CITIES.md`). City textures will be budgeted per area. Count your pages.
- **[PIPELINE] Material naming:** name each Blender material after the page it paints: `PAGE_<n>` (whole page 4bpp, set n, id 0) or `set<S>_id<T>` for a region. `flat` means untextured. Car and ped tools read these; keep the same convention for world materials so a future import has no renaming. **[ASSUMPTION for the city]**
- **Texture-sharing rule (assumption):** a handful of shared 256×256 pages with 16-colour palettes (road, wall, roof, window, vegetation, sign, ground) beats many unique textures. Paint at 1 texel ≈ 4–8 cm and expect it to look pixel-sharp.
- **UVs:** keep every UV island inside 0..1 and wholly inside its intended crop rectangle on the page. The ped baker refuses UVs outside a crop (two-pixel tolerance), and the car baker splits islands that don't fit a 16-colour row.
- **Transparency:** cut-out textures are fragile. The engine masks poly type to its 5-bit type and does not use the semi-transparent bit on car bodies, so a black STP texel draws **solid** (`POLY_AND_TRANSPARENCY.md`). Avoid alpha cutouts on important geometry; model silhouettes instead. World-geometry transparency is **[UNKNOWN]**.

> **In short:** every texture is a 256×256 page with 16-colour palette rows. Keep a small number of shared pages (road, wall, roof, window, ground, sign) rather than many unique images. Avoid alpha cut-outs.

## 7. Naming conventions

| Thing | Convention | Basis |
|---|---|---|
| Materials | `PAGE_<n>`, `set<S>_id<T>`, `flat` | **[PIPELINE]** car bake |
| Marker empties | prefix `COPLIGHT_` is dropped from geometry; any marker should use its own prefix | **[PIPELINE]** |
| Variants | `<name>`, `<name>_dam`, `<name>_low` | **[PIPELINE]** (clean/damaged/low) |
| Regions / cells | `REG_<x>_<z>`, `C<x>_<z>_<what>` | **[ASSUMPTION]** |
| Roads | `ROAD_<id>_<type>` (straight, curve, junction) | **[ASSUMPTION]** |
| Collision | `COL_<name>` as a separate low-poly mesh | **[ASSUMPTION]** |
| Parts you must not merge | keep named parts separate; ped parts must be separate objects with exact names | **[PIPELINE]** |

Use ASCII, no spaces, `_` separators, and **no `.001` suffixes** (rename duplicates). Car materials strip such suffixes, but a world pipeline shouldn't depend on it.

> **In short:** ASCII names with underscores, no `.001` suffixes. Materials are `PAGE_<n>` or `set<S>_id<T>`. Regions are `REG_<x>_<z>`.

## 8. Collision, roads, and gameplay data

- **[UNKNOWN]** How the engine stores road surfaces, junctions, traffic/ped paths, water and collision (stock Driver 2 packs these into DATA2 lumps) is not defined for custom import.
- **[ASSUMPTION]** Keep these as **separate layers** in the .blend so they can be mapped later:
  1. visual mesh,
  2. collision mesh (simple, convex blocks, no detail),
  3. road centrelines and lanes (curves or edge chains),
  4. junction markers (empties),
  5. spawn/start/checkpoint markers (empties),
  6. ped/traffic hints.
- Keep roads **flat on the grid** where possible; stock height uses per-cell lookups (`MapHeight`), so steep or overhanging shapes (bridges, tunnels, multi-level) are the riskiest and should be added last. **[ASSUMPTION]**

> **In short:** how roads and collision get stored is undefined. Keep visual mesh, collision mesh, road lines and markers in separate layers so any of them can be converted later. Keep roads flat on the grid; add bridges and tunnels last.

## 9. Folder layout (assumption)

```
city/
  city.blend              # the working scene
  city_notes.md           # scale, origin, region size, decisions
  export/                 # nothing hand-edited, regenerated
  textures/
    PAGE_<n>.png          # 256x256, <=16 colours/row, the source of truth
    palettes/             # one strip per page
  models/
    props/                # lamp posts, signs, trees: reusable
    buildings/
  collision/
  road/
```

Mirror how `bank.json`/`character.json` keep `textures/` beside source models. Keep the source art outside generated build folders: the bake refuses sources under `work/`, `pages/` or `build/`.

> **In short:** one .blend, one `textures/` folder of `PAGE_<n>.png` sources, separate folders for props, buildings, collision and road data, and a notes file recording your scale and origin.

## 10. Export steps (assumption, for the interim)

1. Apply all transforms and modifiers. Triangulate/quad-check.
2. Export each region collection to its own OBJ+MTL (Y-up/Z-up flags noted in `city_notes.md`), scale applied, materials by name.
3. Keep one `textures/PAGE_<n>.png` per page and verify palettes with the existing `JMPPED textured --check`-style approach when available.
4. Do the axis/scale conversion in the future importer, not in the files.

Test early with something that already works: import a car or ped through the existing bake, and check your *own* scale and axis assumptions against a stock car inside your scene.

> **In short:** apply transforms, export one OBJ per region, keep the textures as PNGs, and leave axis and scale conversion to the future importer.

## 11. Checklist

- [ ] Scene units: metres; unit scale 1.0; `ENGINE_UNITS_PER_METRE` written down (167 assumed).
- [ ] A 4.5 m reference car sits in the scene.
- [ ] Map origin at centre; grid = 2048-unit (≈12.25 m) cells, 32×32-cell regions.
- [ ] Objects named by region/cell; none cross a region border.
- [ ] Triangles and quads only; no n-gons; normals outward and consistent.
- [ ] No unapplied modifiers; integer-friendly dimensions.
- [ ] Textures 256×256, ≤16 colours per palette row, RGB555-friendly; page count tracked.
- [ ] Materials named `PAGE_<n>` or `set<S>_id<T>`; no `.001`.
- [ ] UV islands inside 0..1 and inside intended crops.
- [ ] No reliance on alpha cut-outs.
- [ ] Visual / collision / road / marker layers kept separate.
- [ ] Budget per object kept low (PS1-era); LOD/damaged variants considered for key props.
- [ ] Axis swap and scale conversion left to the exporter.
- [ ] Open items recorded: poly caps, map size cap, collision/road format, transparency.

> **In short:** the checklist above is the whole guide boiled down; if you only do the first six items you are in good shape.

## 12. Open questions to answer when level import starts

1. Per-region poly and vertex ceilings.
2. Whether Blender-authored cells can be packed into the stock DATA2 structure or a new container is needed.
3. Real-world scale of one engine unit (confirm 167 units/m).
4. How road, junction, traffic and ped-path data should be authored.
5. Texture page budget per area, and how stock VRAM can be reclaimed.
6. Water, tunnels, bridges, multi-level roads.

> **In short:** the unknowns are poly caps, map size cap, road and collision data, transparency, and VRAM budget. None of them should change how you model today.
