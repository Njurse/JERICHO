# Custom frontend background

Drop an image at `JERICHO/CORE/custom_frontend/femenu.bmp` and the menu background
becomes that image on the next launch. No rebuild, no mod. Delete it to get the next
fallback (`femenu.tga`, then the shipped `jericho_background.tga`, then the stock art).
`custom_menu_background = 0` in `CONFIG/jericho.ini` turns all of it off.

## Making an image that matches the real one

The stock menu art (`DATA/GFX.RAW`) is:

| | |
|---|---|
| Size | **640 x 512** (the engine stretches whatever it gets over 640x512, so any other aspect ratio is distorted) |
| Depth | **4-bit, 16 colours** |
| Colour | PSX 5-5-5; the loader quantises to this anyway, so 24-bit art is allowed but will be snapped to 5-5-5 |
| Palette | the 16 colours at the top of `tools/make_frontend_bmp.py` (index 0 is near black, 10 is the near-white) |

Easiest route: `python tools/make_frontend_bmp.py my_art.png` quantises to that palette
(Floyd-Steinberg dither, `--no-dither` for flat), fits it to 640x512 (`--fit cover|contain|stretch`)
and writes a 4-bit BMP straight into `custom_frontend/`. By hand: index your image to the
16 palette colours, save as an **uncompressed Windows BMP** (1/4/8/24/32-bit, no RLE).

Note: `custom_frontend/original/main.bmp` is the stock art extracted as **768 x 512**; the
rightmost 128 columns are unused texture-page padding. Crop to 640 before editing or the
picture will be squeezed.

Other formats: 24/32-bit TGA still works. PNG and JPG do not. Raw (`GFX.RAW`-style) is not
supported and not needed; a 4-bit BMP is the same data.

The loader refuses compressed or malformed BMPs with a line in the log
(`jer_texture: ... need an uncompressed 1/4/8/24/32-bit Windows BMP`) and falls through to
the next candidate, so a bad file never blanks the menu.

## One file per screen

The name is chosen by which stock file the screen is built from. A screen with no file of
its name keeps its stock art.

| File in `custom_frontend/` | Replaces |
|---|---|
| `femenu.bmp` | main menu and its pages (`GFX.RAW`) |
| `cityback.bmp` | city screens (`CITYBACK.RAW`) |
| `carback.bmp`, `cutback.bmp`, `vol.bmp`, `carcont.bmp`, `tancont.bmp` | the other `CARBACK/CUTBACK/VOL/CARCONT/TANCONT.RAW` backdrops |

Make each one 640x512 (see above). `cityback` and `original/*.bmp` extractions are 768 wide;
crop them to the left 640 columns.

## Splash and loading screens

Same folder, named after the stock file in lowercase:

| File | Replaces |
|---|---|
| `splash1n.bmp` / `splash1p.bmp` | the boot splash (`GFX/SPLASH1N.TIM`, `SPLASH1P.TIM`), 640x512 |
| `feload.bmp` | the loading screen shown when the frontend starts, 640x512 |
| `loadchic.bmp`, `loadhava.bmp`, `loadvega.bmp`, `loadrio.bmp` | the per-city level loading screens |

The loading screens are 320 px wide on the engine's side and stretched to the display, so
author them 640x512 like the stock extractions. The loading bar is still drawn on top.

## Snapping off-palette colours

`python tools/fix_frontend_palette.py femenu.bmp` snaps every pixel to the nearest main
menu palette colour (keeps `femenu.bmp.orig`). `--out folder/` writes copies instead,
`--dither` dithers, and `--ref original/cityback.bmp` uses another screen's palette
(each stock screen has its own 16 colours).

## Not covered

The highlight bar (`selectbar`) is still stock.
