# D1 wheel positions from the body's wheel arches

Status: rebaked into `src_rebuild/bin/Release_dev/JERICHO/MODS/carhacks/D1CARS` (LCF + cosmetics.json). **Nothing is tested in game.** Changes are uncommitted.

## What was wrong
The PS1 table records (`REAL_WHEELS`, 20 cars) put the axles about 37 (front) / 27 (rear) units too far toward the middle of the car compared with the body's own arches, so the wheelbase came out short and the wheels sat inboard of the arch openings along the length. This matches the two screenshots. The record-to-car mapping was only a guess. Those records were also applied as the tyre centre, when in the engine `wheelDisp.vx` is the tyre's outer face, which put the tyres about 15 units too wide.

## Method (`tools/car/archwheels.py`, called from `cosmetics1.tweak_centres`)
* Take the outer side skin of the body (polys with every x above 0.6 of the half-width). Flat black F3/F4 polys are the painted wheel well, not skin, so they are dropped.
* Profile the lowest covered y against z. A wheel arch is a notch in that profile with full-depth skin on both sides. Try several notch depths and keep the first that gives exactly two notches.
* Axle z is the centre of each notch. Both sides of the car must agree within 12 units, or the car falls back to the old estimate.
* Track: tyre outer face 4 units inside the body's widest x within 50 units of the axles. That is Driver 2's own relation (`vx` is the median of body width minus 3.5, measured the same way).
* Wheel size stays at 1.0. Ride height (y) is unchanged.
* Engine check: FixCarCos moves `wheelDisp.vz` and `cog.vz` by the same delta and the body is drawn at the cog, so wheels and body shift together. The record therefore holds the raw arch z, with no re-centring.

## Validation
The final detector (`find_arches`) was run on Driver 2's ordinary cars (model slots 0-7, all four cities), where the truth is the LCF `wheelDisp`. 19 of 20 resolved (HAVANA 2 gave only one notch). Mean absolute error is 3.4 units at the front and 4.0 at the rear, worst 12. Buses and vans (slots 8-12) were not validated: some have a third notch at the middle axle, which this does not handle. D2 notch centres match the raw `wheelDisp` and not the engine-recentred values.

## Result
All 43 D1 cars (7 cities) resolved to two arches on both sides. **No car stayed on the fallback.** The old estimate tables (`WHEELBASE_LONGER`, `WHEELS_BACK`, `REAL_WHEELS`) are now only reached if an arch cannot be found.
Units are Driver 2 units, `x` is the tyre centre |x|, front is -z. "Slot" is the model number the game shows. Cars sharing a shape give the same numbers across cities.

| city | D1 model | slot | before z front/rear | before x | before basis | after z front/rear | after x | dz front/rear | dx |
|---|---|---|---|---|---|---|---|---|---|
| MIAMI | 0 | 1 | -198 / 212 | 130 | PS1 record | -243 / 186 | 114 | -45 / -26 | -16 |
| MIAMI | 1 | 2 | -212 / 232 | 137 | PS1 record | -231 / 180 | 118 | -19 / -52 | -19 |
| MIAMI | 2 | 3 | -198 / 205 | 137 | PS1 record | -221 / 196 | 116 | -23 / -9 | -21 |
| MIAMI | 5 | 4 | -181 / 239 | 127 | PS1 record | -212 / 199 | 113 | -31 / -40 | -14 |
| MIAMI | 6 | 8 | -191 / 222 | 137 | PS1 record | -231 / 213 | 122 | -40 / -9 | -15 |
| MIAMI | 7 | 9 | -184 / 222 | 137 | PS1 record | -205 / 198 | 126 | -21 / -24 | -11 |
| MIAMI | 8 | 10 | -209 / 178 | 128 | D2 donor estimate | -209 / 202 | 131 | +0 / +24 | +3 |
| FRISCO | 0 | 1 | -177 / 225 | 123 | PS1 record | -228 / 202 | 110 | -51 / -23 | -13 |
| FRISCO | 1 | 2 | -198 / 218 | 116 | PS1 record | -219 / 172 | 109 | -21 / -46 | -7 |
| FRISCO | 2 | 3 | -184 / 246 | 130 | PS1 record | -200 / 199 | 125 | -16 / -47 | -5 |
| FRISCO | 5 | 4 | -181 / 239 | 127 | PS1 record | -238 / 180 | 112 | -57 / -59 | -15 |
| FRISCO | 6 | 8 | -177 / 222 | 123 | PS1 record | -220 / 208 | 106 | -43 / -14 | -17 |
| FRISCO | 7 | 9 | -198 / 191 | 126 | PS1 record | -247 / 184 | 109 | -49 / -7 | -17 |
| FRISCO | 8 | 10 | -222 / 188 | 115 | D2 donor estimate | -209 / 184 | 114 | +13 / -4 | -1 |
| LA | 0 | 1 | -198 / 212 | 130 | PS1 record | -245 / 183 | 109 | -47 / -29 | -21 |
| LA | 1 | 2 | -237 / 199 | 105 | D2 donor estimate | -226 / 205 | 106 | +11 / +6 | +1 |
| LA | 2 | 3 | -196 / 163 | 103 | D2 donor estimate | -206 / 161 | 101 | -10 / -2 | -2 |
| LA | 5 | 4 | -181 / 239 | 127 | PS1 record | -207 / 196 | 107 | -26 / -43 | -20 |
| LA | 6 | 8 | -199 / 166 | 109 | D2 donor estimate | -201 / 189 | 110 | -2 / +23 | +1 |
| LA | 7 | 9 | -229 / 189 | 99 | D2 donor estimate | -215 / 193 | 99 | +14 / +4 | +0 |
| LA | 8 | 10 | -237 / 206 | 123 | D2 donor estimate | -260 / 197 | 126 | -23 / -9 | +3 |
| NEWYORK | 0 | 1 | -198 / 212 | 130 | PS1 record | -243 / 186 | 114 | -45 / -26 | -16 |
| NEWYORK | 1 | 2 | -198 / 212 | 130 | PS1 record | -242 / 209 | 120 | -44 / -3 | -10 |
| NEWYORK | 2 | 3 | -198 / 212 | 116 | PS1 record | -236 / 221 | 115 | -38 / +9 | -1 |
| NEWYORK | 5 | 4 | -181 / 239 | 127 | PS1 record | -206 / 187 | 109 | -25 / -52 | -18 |
| NEWYORK | 6 | 8 | -191 / 222 | 137 | PS1 record | -227 / 214 | 110 | -36 / -8 | -27 |
| NEWYORK | 7 | 9 | -160 / 212 | 116 | PS1 record | -226 / 203 | 105 | -66 / -9 | -11 |
| NEWYORK | 8 | 10 | -160 / 181 | 109 | D2 donor estimate | -219 / 170 | 107 | -59 / -11 | -2 |
| NEWYORK | 9 | 11 | -217 / 181 | 108 | D2 donor estimate | -223 / 174 | 100 | -6 / -7 | -8 |
| NEWCASTLE | 1 | 1 | -234 / 183 | 116 | D2 donor estimate | -230 / 181 | 117 | +4 / -2 | +1 |
| NEWCASTLE | 2 | 2 | -233 / 182 | 108 | D2 donor estimate | -218 / 188 | 113 | +15 / +6 | +5 |
| NEWCASTLE | 5 | 3 | -238 / 207 | 119 | D2 donor estimate | -248 / 191 | 124 | -10 / -16 | +5 |
| IVIEW | 0 | 1 | -243 / 200 | 102 | D2 donor estimate | -238 / 176 | 106 | +5 / -24 | +4 |
| IVIEW | 1 | 2 | -221 / 189 | 118 | D2 donor estimate | -231 / 180 | 118 | -10 / -9 | +0 |
| IVIEW | 2 | 3 | -230 / 197 | 129 | D2 donor estimate | -282 / 207 | 137 | -52 / +10 | +8 |
| IVIEW | 5 | 4 | -231 / 177 | 109 | D2 donor estimate | -212 / 199 | 113 | +19 / +22 | +4 |
| IVIEW | 6 | 8 | -211 / 160 | 109 | D2 donor estimate | -217 / 183 | 107 | -6 / +23 | -2 |
| IVIEW | 7 | 9 | -198 / 154 | 110 | D2 donor estimate | -214 / 161 | 106 | -16 / +7 | -4 |
| IVIEW | 8 | 10 | -191 / 166 | 109 | D2 donor estimate | -226 / 176 | 107 | -35 / +10 | -2 |
| TRAIN | 0 | 1 | -243 / 200 | 102 | D2 donor estimate | -238 / 176 | 106 | +5 / -24 | +4 |
| TRAIN | 1 | 2 | -221 / 189 | 118 | D2 donor estimate | -231 / 180 | 118 | -10 / -9 | +0 |
| TRAIN | 2 | 3 | -223 / 171 | 111 | D2 donor estimate | -221 / 196 | 116 | +2 / +25 | +5 |
| TRAIN | 5 | 4 | -231 / 177 | 109 | D2 donor estimate | -212 / 199 | 113 | +19 / +22 | +4 |

Mean change, PS1-record cars (20): front axle 37 units further forward, rear axle 27 further back, tyre centre 15 narrower. Estimated cars (23): front 15 and rear 13 on average, x about unchanged.

## Cars that moved most
* Front axle: NEWYORK 7 (-66), NEWYORK 8 (-59), FRISCO 5 (-57), IVIEW 2 (-52), FRISCO 0 (-51).
* Rear axle: FRISCO 5 (-59), MIAMI 1 (-52), NEWYORK 5 (-52), FRISCO 2 (-47), FRISCO 1 (-46).
* IVIEW 2 is the widest car (hw 158) with the longest wheelbase (489). Worth a look first.

## Not tested / caveats
* Nothing has been run in game. The check was geometric only, from the baked LCF read back.
* BETAMIAMI is not rebaked: there is no EURO43 data in Release_dev. Its bodies come from a different (headerless) reader, so whether the black-poly rule works for them is unchecked.
* Arch centre is taken as the wheel centre. On Driver 2 that holds to about 5 units; D1 low-poly arches may be a little less exact.
* FRISCO 7 and NEWYORK 9 are narrower at the rear arch (109 / 116 versus 130 / 126 at the front). The track follows the wider end for those two.
* Wheel size, ride height (y), `cPoints`, `cog` and `colBox` were not touched. The pc_bank.py `AXLES` table for PC cars is separate and untouched.
* Bonus cars (Buick) still use the donor placement.
* Backup of the previous bake: scratchpad `D1CARS_before`; just rerun `BAKE_D1_CARS.bat` to regenerate.

## Follow-up: Frisco rearward offset, and Newcastle

Detection itself has no rearward bias: the Frisco notch centres are stable (within 1-3 units) from 12% to 30% notch depth, and a wheel centred there fills the notch (notch about 98 wide, tyre diameter 100). The real cause was **cog.z**. The engine draws the body at pos + cog but the wheels from wheelDisp alone, so a non-zero cog.z slides the body along the wheels by that much. The donor-12 cars carried cog.z -19, so their arches sat 19 units ahead of the wheels (wheel on the rear edge of the notch). Affected: FRISCO model 5 (cop), NEWCASTLE 1 and 2, MIAMI/TRAIN models 2 and 5, IVIEW 5. D1 records now write cog.z = 0 (`build_record(..., body_on_wheels=True)`; PC cars via pc_bank are untouched). All baked D1 records now have cog.z 0. Rebaked into Release_dev.

Newcastle (before = earlier estimate with cog.z; after = arch + cog.z 0):

| model | before z | before x | after z | after x | cog.z |
|---|---|---|---|---|---|
| 1 | -234 / 183 | 116 | -230 / 181 | 117 | -19 -> 0 |
| 2 | -233 / 182 | 108 | -218 / 188 | 113 | -19 -> 0 |
| 5 | -238 / 207 | 119 | -248 / 191 | 124 | 2 -> 0 |

Untested in game. Frisco models 0, 1, 2, 6, 7, 8 already had cog.z 0, so they do not gain from this change.
