# pcdriver1cars - the Driver 1 PC cars in JERICHO

Three car banks built from the cars inside the Driver 1 PC level files (Miami):

| bank | slots (CAR 1, 2, ...) |
|---|---|
| PCD1A | PLAYERCAR 1-12 (1 is the hero Buick) |
| PCD1B | PLAYERCAR 13, 14, 15, 17, 18 |
| PCD1C | CIVCAR 1-9 (five paint colours each), then the cop car |

## Play them

1. Mods menu: enable **Driver 1 PC Cars** (needs carhacks).
2. Take a Ride -> on the car screen set **CITY** to PCD1A / PCD1B / PCD1C, pick a **CAR**, Ride.

Or from the repo: run `banks\pcd1a\playtest.bat` (and `pcd1b`, `pcd1c`) - it registers the bank and
launches Take a Ride with the car you pick.

## Rebuild

The meshes and pages are generated from your own Driver PC install (read-only):

    python JERICHO/MODS/bake/tools/car/pc_bank.py --assets JERICHO/MODS/carhacks/assets/pccars \
        --out JERICHO/MODS/pcdriver1cars/banks --bake

`--levels <folder>` points at the PC `Levels` folder (default `F:/Games/Driver You Are The Wheelman/Levels`).
The exported OBJ + page PNGs are kept in `carhacks/assets/pccars/` (`_shared/` holds the civ and cop pages).

The page layout inside the PC level file was measured, not documented: see `pc_export_all.py`.
