# Porting Driver 1 PC cars into JERICHO: findings

Nov 30, 2026 · @Jaret

The PC cars can be ported. Every car model in the install parses cleanly, the geometry uses the same units as the PSX data the bake already reads, and the textures decode to 256x256 pages. The hard part is not the meshes but squeezing each car's full-colour (16-bit) page into 16-colour CLUT rows without it looking out of place next to the baked PSX cars. Nothing in the install folder or the repo was changed; the readers used here are scratch scripts.

## What the install holds

The PC cars are not loose files. They live inside the level files, `Levels/*.lev` (8 of them), and the only loose copies are 16 `.dmodel` dumps made by the community model tool. Everything below was read directly from those bytes (read-only on `F:\Games\Driver You Are The Wheelman`).

| Item | Where | What it is |
| --- | --- | --- |
| Level files | `miami_01`, `frisco_01`, `la_01`, `NY_01`, `NC_01`, `iview`, `train`, `flat` (.lev) | Flat lump list: int count, then `{type, size, body}` repeated. Lump 1 = models, 12 = model names, 0 = palettes + texture pages, 5 = texture-name table (1893 entries in Miami) |
| `.d3d` files | `Miami.d3d`, `Frisco.d3d`, `La.d3d`, `NC_01.d3d`, `newyork.d3d`, `train.d3d`, `iview.d3d`, `flat.d3d` | Per page: which of the 30 palettes it uses. Matters only for the 8-bit pages |
| `.dmodel` | 16 files at the Levels root, plus copies in `iview/` and `train/` | Raw model blocks dumped from `miami_01.lev` by `d1_md_loader` (PLAYERCAR 1-15 and 17). No textures |
| Model tools | `model_tool_pb3/`, `model_tools_pb3_sources.zip` | Source of the loader, which defines the PC model struct (`dmodel_pc.h`). This is the only public spec |
| Texture editor | `Driver Texture Editor/` | Group viewer; exports a page as 24-bit or 8-bit BMP. Useful as a cross-check, not needed in the pipeline |
| Community art | `redbuick/`, `sportscar/`, `redcar.bmp`, `buickbasic.bmp`, `buickclean.bmp`, `buckdam.bmp` | Hand-made edits, not retail data. `redcar.bmp` is a 256x256 24-bit red atlas with white stripes; `buickclean.bmp` looks like the retail blue-grey Buick sheet; `sportscar` is a 515x515 PNG and a 152-vertex OBJ |

## How the PC format reads, and how it differs from PSX

"Read" means I parsed the bytes and the result is self-consistent (every CLEAN model's face stream walks to its declared face count). "Rendered" means I rasterised it and looked. "Inferred" means a plausible reading I have not proven.

| Aspect | PC Driver 1 | PSX Driver 1 (what the bake reads) | Status |
| --- | --- | --- | --- |
| Container | Flat lumps, no header lump | `LUMPDESC` wrapper, `DATA1/DATA2` sub-containers, car table in lump 28 | Read |
| Model header | 56 bytes: counts, offsets, radii (`dmodel_pc_t`) | `MODEL` struct, int16 | Read |
| Vertices | float32 x,y,z (12 bytes) | int16 x,y,z,pad (8 bytes) | Read |
| Units and axes | Cars about 1100 long, same as PSX D1 (PC 965-1162 vs PSX 1070-1152). Best match to PSX needs one axis mirror | Same band; bake scales by 2048/3000 | Read (size), Inferred (which axis mirrors; winding unchecked) |
| Normals | One float32 normal per vertex (`nn` equals `nv`), faces index them | Per-vertex `point_normals`, GT polys index them | Read |
| Faces | Types 16-23, sizes 16 to 32 bytes: 22/23 textured tri/quad (over 90% of faces on the player cars), 20/21 flat-textured, 16/18/19 untextured colour | FT3/FT4/GT3/GT4, F3/G3 | Read |
| UVs | One unsigned byte pair per vertex, 0-255, in the same order as the vertex indices | Same 0-255 byte pairs | Rendered. The loader's header says UVs are reversed; the data says they are not |
| Poly tint | Textured faces all carry 255,255,255 | Per-poly colour | Read |
| Texture pages | 256x256, 16-bit RGB555 for 16 of the 17 player cars (131072 bytes a page) | 256x256, 4-bit, 16-colour CLUT rows | Rendered |
| Civ cars and taxi | 256x256 8-bit with one of 30 shared 256-entry palettes, many palette variants per page | 4-bit with up to 5 paint columns | Rendered for one page; page table not exact (see risks) |
| Texture-name table | 16 bytes: 8-char name, page, x, y, width-1, height-1. About 14-16 named sub-textures per car page | Not used by the bake (it finds islands from UVs) | Read |
| Damage | Separate `...DAM` model, same vertex count, an alternate full vertex set (max shift 78-107 units). Its faces are untextured placeholders, so the game must reuse the CLEAN faces | Damaged model = dented vertices only, clean polys | Read (vertices). Inferred (face reuse) |
| Low model | None for player cars (one 20-vertex `PLAYERCAR1LOW` in NY, `CIVCAR*LOW` for civs) | LOD model per car | Read |
| Reskins | `PLAYERCAR15CLEAN` has no vertex data of its own: it points at `PLAYERCAR8`'s arrays and carries only its own faces and texture page (118) | Instance models do the same | Read |
| Wheels | `CLEANWHEEL`: 24 vertices, 4 flat-textured quads, 50 wide, 148 across. `FASTWHEEL` and `DAMWHEEL` do not parse with the same layout | Wheels live in the level's shared model names, not in the car | Read (CLEANWHEEL only) |
| Handling, sounds, cosmetics | Not in the model. `*.cos` files exist (4368 bytes each, first 96 bytes zero) and are unexamined | LCF record, SBK banks, `LUMP_CAR_MODELS` | Not decoded |

## Car inventory

The same set of cars ships in every city level, only the texture page number changes (and PLAYERCAR1, 2 and 14 differ slightly in size between levels). Names are numbers only; I have not established which real-world car each one is, except that PLAYERCAR1 is the hero Buick by comparison with the community OBJ. Figures are from `miami_01.lev`.

| Model | Verts | Faces | Width x height x length | Texture page (Miami) | Page type | Present in |
| --- | --- | --- | --- | --- | --- | --- |
| PLAYERCAR1 | 132 | 249 | 392 x 236 x 1094 | 134 | 16-bit | all 8 levels |
| PLAYERCAR2 | 254 | 315 | 403 x 260 x 1053 | 66 | 8-bit + palette (renders yellow, taxi-like) | 6 |
| PLAYERCAR3 | 158 | 245 | 421 x 245 x 1086 | 70 | 16-bit | 6 |
| PLAYERCAR4 | 147 | 236 | 429 x 258 x 1086 | 68 | 16-bit | 6 |
| PLAYERCAR5 | 184 | 297 | 403 x 229 x 1031 | 74 | 16-bit | 6 |
| PLAYERCAR6 | 154 | 248 | 450 x 243 x 1135 | 69 | 16-bit | 6 |
| PLAYERCAR7 | 113 | 210 | 421 x 243 x 1018 | 72 | 16-bit | 6 |
| PLAYERCAR8 | 163 | 259 | 401 x 236 x 1145 | 67 | 16-bit | 6 |
| PLAYERCAR9 | 157 | 258 | 413 x 239 x 1135 | 73 | 16-bit | 6 |
| PLAYERCAR10 | 164 | 265 | 397 x 227 x 1021 | 71 | 16-bit | 6 |
| PLAYERCAR11 | 193 | 307 | 371 x 276 x 1075 | 77 | 16-bit | 6 |
| PLAYERCAR12 | 176 | 305 | 447 x 247 x 1120 | 76 | 16-bit | 6 |
| PLAYERCAR13 | 191 | 320 | 407 x 227 x 1066 | 75 | 16-bit | 6 |
| PLAYERCAR14 | 167 | 272 | 373 x 292 x 1150 | 122 | 16-bit | 6 |
| PLAYERCAR15 | 163 (shared with 8) | 259 | same as 8 | 118 | 16-bit, reskin of 8 | 6 |
| PLAYERCAR17 | 152 | 274 | 411 x 246 x 980 | 126 | 16-bit | 4 (Miami, Frisco, LA, NY) |
| PLAYERCAR18 | 162 | 301 | 385 x 245 x 1031 | 127 | 16-bit | 4 |

Other car data in the same files:

- **Civ cars:** CIVCAR1-9, each with CLEAN, DAM and LOW (112-155 vertices, 166-233 faces on the CLEAN). Their art is two shared 8-bit pages per city with 15 to 19 palette variants, much like the PSX civ cars.
- **Cop car:** COPCARCLEAN, COPCARDAM, COPCARLOW (125 vertices, 211 faces), 8-bit pages.
- **Wheels:** CLEANWHEEL, FASTWHEEL, DAMWHEEL, 24 vertices each. Existing JERICHO wheels should be kept (see pipeline).
- **Extras:** `PLAYERCAR1SHINY` (LA, 68 vertices, does not parse with the standard layout), `PLAYERCAR1LOW` (NY, 20 vertices). There is no PLAYERCAR16 in Miami, and the install's tool log says it cannot find PLAYERCAR17 in some levels, which matches it being missing from NC, iview, train and flat.

For comparison, the PSX Miami level holds 7 car models with 87-126 vertices and 124-248 polys, so the PC player cars are noticeably denser (113-254 vertices, 210-320 faces).

## Proposed pipeline

The bake already has a path that takes an OBJ plus 256x256 page images and produces a loadable car bank (`bank.json`, `cars/<id>/handling.json`, `textures`, split islands, portraits, wheels). The PC port should feed that path rather than invent a new one: one new reader, one converter, and the existing quantiser does the colour reduction.

1. **Read the PC level (new `pclev.py`, read-only).** Walk the lump list, pull lumps 12 and 1 for models, lump 0 for palettes and pages, lump 5 for the name table. Resolve instance models like PLAYERCAR15 to their parent's vertex arrays. Never write to the install.
2. **Decode pages.** 16-bit pages become RGB PNGs, 8-bit pages become RGB PNGs per palette variant. Use the name table's rectangles as the sub-texture list. The page-size rule for the 8-bit pages must be made exact first (see risks); until then the Driver Texture Editor's own export is the fallback for those.
3. **Convert the model.** Floats to the bake's geometry (`obj2geom.py` already takes `--scale 0.68267`, which is the 2048/3000 D1 factor). Faces 22/23 map to textured tri/quad with per-vertex normals, 20/21 to flat-textured, 16/18/19 to plain colour. Keep UVs in file order. Apply the one-axis mirror and re-check winding against a PSX car.
4. **Reduce colour to the PSX constraint.** Each car page is 15-16 named rectangles. Give each its own 16-colour CLUT row and let `carbank_page` split by UV island (`split: auto`). Measured on 16 player-car pages with a plain median-cut: whole-page 16 colours gives a mean error of 5-11 out of 255 (median about 7); one 16-colour row per named rectangle gives 4-7 (median about 5). That is a starting point, not a finished look; the quantiser in the repo may do better, and it should be judged by eye against a baked PSX car.
5. **Match the PSX look.** Apply the bake's own RGB555 rounding, then compare brightness and saturation against an existing baked car side by side (the PC art looks darker and greyer on the Buick). A single gain and gamma step per car is cheaper than editing pages by hand.
6. **Damage.** Convert the `DAM` vertex set to the bake's `damaged` mesh. First prove vertex order matches CLEAN by nearest-vertex pairing; if it does not, fall back to the bake's own dent generator, which exists for cars without a damaged mesh.
7. **LOD and wheels.** Player cars have no LOW, so repeat the clean model or generate one as the bake already does. Keep the existing JERICHO wheels (`wheelgeom`, `carbank_wheels`) rather than port the 24-vertex PC wheels.
8. **Handling, sound and cosmetics.** Reuse a neighbour's handling block until the `.cos` files are decoded, as the other bank cars do.
9. **Bake and verify.** Run the bake, then `d1fidelity.py` for geometry, damage, texture sets against the 120-row civ CLUT pool, and colours; then an in-game check next to the baked PSX hero car.

**Where it plugs in.** Two routes exist. The declared bank (OBJ and PNG pages in `cars/<id>/`) is the lighter one and is selectable like the Firebird bank, so start there. The pseudo-level route used by `bonus_car.py` (a REDBUICK level of explicit 4-bit pages and CLUT rows, registered through `BONUS_CITIES`) gives per-row control and paint slots, and is the better home once the quantiser output is good enough to hand-tune.

**Suggested spike.** PLAYERCAR1 first: it is the hero, it has the smallest page use (836 distinct colours on the used texels), and the community redbuick OBJ and bitmaps give a ready comparison. A second car with a heavier page (PLAYERCAR10, 2567 distinct colours) tests the worst case.

## Risks and open items

| Risk or gap | Why it matters | Next step |
| --- | --- | --- |
| Page table for 8-bit pages is a heuristic | I found no stored per-page format flag. I fit a layout of 8-bit (64 KB) and 16-bit (128 KB) pages over the 14.2 MB lump so that page count and bytes add up. All 16-bit player-car pages render correctly, but around pages 50-66 the fit is off by about a page, so civ, cop and taxi art is not yet reliable | Find the real rule (check the `.d3d` count against sizes) or take those pages from the Driver Texture Editor export |
| Colour reduction | PC pages hold 836 to 2567 distinct colours on the used texels; PSX allows 16 per row. Mean error is small but gradients, glass and chrome may band | Eyeball the Buick and a worst-case car next to a baked PSX car; tune per-rectangle palettes |
| CLUT row budget | The engine shares 120 rows (set number below 128) across all cities, and a page of 15 islands wants up to 15 rows. 17 cars could not all fit | Cap rows per car, merge flat-colour islands, or ship a handful of cars first |
| Axis mirror and winding | Chamfer matching shows one axis is mirrored against PSX; I did not check face winding | Render the converted OBJ beside a PSX car, check backfaces |
| Damage mapping | All DAM vertices differ from CLEAN by up to 107 units, so it is a whole alternate shape, not local dents | Check vertex order by nearest pairing; else generate dents |
| Dense meshes | 254 vertices on PLAYERCAR2, up to 320 faces, against 87-126 vertices on PSX Miami cars. Engine limits for vertices and polys per model were not checked | Read the engine's model and poly caps before baking the biggest cars |
| Look consistency | Poly tint is flat white on PC; the PSX cars lean on vertex colours and the bake's D1 gain | Calibrate against one baked PSX car; compare in game, not in a viewer |
| Instance and variant models | PLAYERCAR15 borrows PLAYERCAR8 vertices; PLAYERCAR1, 2 and 14 differ slightly per level; PLAYERCAR1SHINY and FASTWHEEL/DAMWHEEL do not parse | Resolve instances in the reader; use Miami as the reference level |
| Unread data | `.cos` files, per-car handling, sounds, collision boxes, car identities | Out of scope for geometry; decode the `.cos` files if exact colBox and wheel positions are wanted |
| Rights | These are retail game assets | Keep the PC data out of the repo and the runtime mirror, like the existing `D1CARS` output |

## The red Buick precedent

`bonus_car.py` does not use PC geometry or PC textures. It takes the PSX Miami model 5 (126 vertices, texture sets 27, 31 and 53), recolours the body CLUT entries red, and uses `redcar.bmp` only to measure the red ramp. The reason is in its header: the community OBJ plus `redcar.bmp` merged three retail pages into one material, so 67 of its 250 polys sample black texels.

Two things in this investigation change that picture. First, the retail PC Buick is not the same mesh as the community OBJ or the PSX model: PLAYERCAR1 has 132 vertices against the OBJ's 127, and its nearest-vertex error to the OBJ is about 0.04 on a unit-normalised box, where the bonus car's note reports 0.0009 for the PSX model. My metric is not identical to that note's, but the gap is large enough to say the PC mesh is a different, similar-shaped Buick. Second, the PC Buick keeps all its art on one clean 256x256 page (134 in Miami) with 14 named rectangles, so none of the page-merging that broke the OBJ applies when the page is read straight from the level. That makes PLAYERCAR1 the natural first target, and the existing red recolour can be reused afterwards on the quantised page.
