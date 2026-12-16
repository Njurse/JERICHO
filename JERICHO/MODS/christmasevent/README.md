Hidden mod (`hidden = true`): not listed in the mod manager, no pause-menu entry, inert by default.
It wakes only while core's snow cover is on (Snow weather, or `scenery = 1` as an explicit override).

# Christmas Event (testbed)

Prototype home for holiday features before they go into core.

Config: `JERICHO/CONFIG/christmasevent.ini`
- `snow` = 1 / 0  — falling snow on/off (default 0)
- `flakes` = 1..800 — flake count (default 450)
- `scenery` = 1 / 0 — snow-cover recolour of the world (read by core, default 0)
- `ice` = 1 / 0, `grip` = 10..100 — icy roads and the grip percentage they leave (defaults 0, 36)
- `tint_r`, `tint_g`, `tint_b` = -8..8 — tint of the snow cover and of the ambient light, in palette steps
  (the ambient light moves 4 levels per step). `0,0,0` is neutral white, plus is warmer on red/green and colder on blue.
  Defaults `1,0,-1` (a touch warm). The stock core look, for comparison, is roughly `0,1,3`.
  Answered through `JER_EVENT_GET_SNOW_TINT`; needs `scenery = 1`.
- `spray` = 1 / 0 — tyres throw white snow while `scenery` is on (default 1); also in the pause menu
- `spray_speed` = 0..200 — car speed (engine units, about mph) above which a rolling wheel sprays (default 20).
  A skidding wheel always puffs white (no brown or sparks on grass). Answered through `JER_EVENT_TYRE_FX`.

Official servers: while you are in a multiplayer session and the server sends the Snow weather (the official dedicated servers turn `clear` into snow from Dec 16 to Jan 4 with `seasonal_snow: true`), core turns the snow cover on for that level even if your `scenery` is 0. Nothing is written to your ini, so your own setting applies again as soon as you leave the session. Single player and lobbies whose server does not send Snow weather keep your `scenery` setting (default 0). `seasonal_snow` is off by default on a dedicated server, so a community server only sends seasonal snow if its operator turns it on.

These need a core build that has both events (branch `jer/snow-hooks`); on an older core the keys do nothing.

Build: `build.bat` (same helper as debugorbit), enable in `modlist.ini`.

Roadmap: snow particles -> white-tint scenery (core's snow-cover pass, tint via `JER_EVENT_GET_SNOW_TINT`) -> tyre spray (`JER_EVENT_TYRE_FX`) -> fog/sky -> wind loop.
