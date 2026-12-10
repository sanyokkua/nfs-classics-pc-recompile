# Settings audit (Need for Speed: Porsche Unleashed, Windows build)

One row per setting. A row ships only if it is proven in this game: the change must be seen (a frame, a log line, a
measurement). Status: `proven`, `partial` (say what is missing), `not tried`. Method (2026-12-09, Apple M1 Pro):
headless scripted runs (`NFSPC_HEADLESS=1`, CPU raster), fresh save folder, quick race (Côte d'Azur, 356 A), mouse
clicks and keys from `NFSPC_KEYS`, shots from `NFSPC_SHOT_AT`. Windowed GPU runs were not done for this game.

## The port's rows

| Page | Row | What it does in this game | How proven | Status |
|---|---|---|---|---|
| Graphics | Resolution | the game drawn at 1-4 x 640 x 480 | `NFSPC_SCALE=1` gives 640 x 480 / 854 x 480 shots, the default (3x) larger shots of the same picture | partial: only the shot sizes compared, no crop comparison |
| Graphics | Aspect | 4:3, 16:10, 16:9 (default) in races, Hor+ (`render.c`) | the same race moment at 4:3 and 16:9 (clock 0:07.07): the 16:9 shot shows more rock and road at each side, the same vertical view (the house's roof at the same height); HUD, map, standings and gauges stay in the middle 640 x 480; the rear-view mirror (Display > rear view mirror on) stays centred with its own view filling its frame. Menus and movies stay 4:3 in the middle | proven (16:9); 16:10 not shot |
| Graphics | Anisotropic Filtering, MSAA, Cut-out Edges | the Glide layer's rows (runtime/glide) | shared with NFS III / High Stakes; not re-measured here | not tried |
| Controls | Gamepad | the game's Gamepad controller (Options > Controllers > default controller) gets RT/LT for accelerate/brake, the left stick for steering, A handbrake, RB/LB shift, Y cameras, X look behind, Back reset | Gamepad picked in the game's page (its bindings show "joystick 1 y axis" etc.), then a race with only the pad: RT held from race second 2 gives about 50 km/h and high revs at 0:08, the left stick steers | partial: buttons other than RT and the stick not checked |
| Graphics | Race frame rate | Original (32 fps motion), 60, 120 (`fps60.c`, off by default): 2 or 4 pictures a step with the cars and the main camera between the last two steps; a camera change (C key) or jump shows the step's own picture; the pause menu is the game's own pictures | headless scripted races with `NFSPC_FPS60_CHECK=1 NFSPC_FPS60_FORCE=1 NFSPC_FPS60_TRACE=1`: per 100 steps about 78-95 blended, 1.9 (60) or 3.1 (120) pictures a step, 0 pictures dropped by the triangle check, no car left blended after a picture, every in-between picture's view set through 0x4611a0; Esc at race second 20 opens the pause menu (shot), "continue" clicked resumes and blending starts again (log, shot at 0:26). Builds: 3.5 at 60 and 120, the 3.5 ICD and the 1.0 ICD (see PORTING-nfs5.md §5). | partial: headless (CPU raster) only; smoothness on a 60/120 Hz screen not seen |

## The game's own settings (Options)

Seen on the game's pages (2026-12-09, fresh player): Graphics > settings: screen size 640 x 480 x 16, wide screen off,
car detail low, car lighting low, world rendering quality low, view distance low.

| Setting | In this port | How proven | Status |
|---|---|---|---|
| car detail, car lighting, world rendering quality, view distance: high | work | all four set to high on the game's page (shot), then a race: it loads and drives (shot at 0:31) | partial: no low/high picture comparison at the same moment |
| screen size 1024 x 768 | works: the game opens 1024 x 768 (log `grSstWinOpen 1024 x 768`), the Glide layer draws it at the Resolution row's size, Hor+ holds (the 3D is stretched about the game's own centre); the HUD is drawn smaller (the game's own HUD at 1024 units) | race shot at 16:9; 1600 x 1200 (owner's player, 2026-12-09): the race quit at its start (LFB buffer too small, fixed in `glide.c`), now loads and drives (shots, windowed and headless); HUD and loading screen at native pixels (the game's look) | proven (1024 x 768, 1600 x 1200); 1280 x 1024 and 856 x 480 not tried |
| wide screen | the game's letterbox (a 640 x 336 view, black bars). With the port's 16:10 or 16:9 it drew bars and a second set of gauges at the sides; now held off from the race's set-up while Aspect is not 4:3 (`render.c`, flag 0x657d5c in both builds). At 4:3 it works as the game made it | wide screen on + 16:9: before, bars and doubled gauges (shot); after, the normal widened race (shot) | proven (pinned under 16:9) |
| Display > rear view mirror on | works, also at 16:9 | shot | proven |
| Controllers > default controller Gamepad | only with "reset defaults" after it: picking Gamepad alone leaves every control on the keyboard; reset defaults puts them on the joystick (port's pad layout) | page shots before/after; race with the test pad: RT held, about 90 km/h at 0:22 (2026-12-10) | proven (test pad) |
| (port) pad pointer in menus | outside races, and in a race standing still (its step counter unchanged for 250 ms: the pause menu, the results), the left stick / d-pad move the game's mouse pointer, A clicks | headless, test pad: pointer on "continue", A opens the main menu (2026-12-10); in a race's pause menu, A on "continue" resumes the race (2026-12-10) | partial: not tried with a real pad by hand |
| (port) pad set up once per player | with a pad the game lists, a player whose accelerate is on the keyboard gets the game's own "reset defaults" for Gamepad (0x51d1d0) on the first menu frame after the player's save loads; the port's `player/pad_switched.txt` notes `<save> pending`, and `<save> saved` once the game writes that player's save (0x4deda0). A pending player still on the keyboard is switched again; a saved one never (Keyboard picked in Options stays) | test pad, 2026-12-10: fresh player switched, RT drives (about 100 km/h at 0:22); closed without the game's exit: pending, switched again at the next start; the game's exit saved it: saved, joystick kept, nothing done after; no pad: nothing changes; the owner's saves (old line `1KKK`): joystick already in the save, nothing done | proven (test pad); not with a real pad by hand |
| advanced settings (lens flare, headlights, triple buffer, gamma, sky, reflections, shadows, shadow mapping, textured damage, texture detail, mip mapping, car chrome, special FX) | | | not tried |

Open:
- Why the details start at "low" (the game's CPU-class detection, 0x555fa0 per the nfs5_enhanced notes, is the likely
  cause; not checked).
- Triple buffer: in High Stakes the same THRASH option made the game quit (no mode with 3 buffers); not tried here.
