# Settings audit (Need for Speed: Porsche Unleashed, Windows build)

One row per setting. A row ships only if it is proven in this game: the change must be seen (a frame, a log line, a
measurement). Status: `proven`, `partial` (say what is missing), `not tried`. Method (Apple M1 Pro): scripted runs without
a window (`NFSPC_HEADLESS=1`, drawn on the CPU), fresh save folder, quick race (Côte d'Azur, 356 A), mouse clicks and keys
from `NFSPC_KEYS`, shots from `NFSPC_SHOT_AT`. Drawn on the CPU, the race picture is the same as 0.1.2's
([log](PORTING-nfs5.md), section 12). The rows' pictures with Metal are not measured.

## The port's rows

| Page | Row | What it does in this game | How proven | Status |
|---|---|---|---|---|
| Graphics | Resolution Scale | the game drawn at 1-4 x 640 x 480, default 3x | `NFSPC_SCALE=1` gives 640 x 480 / 854 x 480 shots, the default larger shots of the same picture | partial: only the shot sizes compared, no crop comparison |
| Graphics | Aspect Ratio | 4:3, 16:10, 16:9 (default) in races, Hor+ (`render.c`) | the same race moment at 4:3 and 16:9 (clock 0:07.07): the 16:9 shot shows more rock and road at each side, the same vertical view (the house's roof at the same height); HUD, map, standings and gauges stay in the middle 640 x 480; the rear-view mirror stays centred with its own view filling its frame. Menus and movies stay 4:3 in the middle | proven (16:9); 16:10 drawn in races, not compared with 4:3 |
| Graphics | Show FPS, FPS Corner, FPS Size | two numbers: pictures each second, and the slowest picture of that second in milliseconds; corner and size show only while it is on | installed copy, the menu: top left, Medium; corners and sizes in NFS II SE | proven |
| Graphics | Warmth | -3..3 | the shared drawing test (`engine/pc/tests/host_test.mm`) | not tried in this game |
| Graphics | Anisotropic Filtering, Anti-Aliasing (MSAA), Cut-out Edges | the Glide layer's rows (`engine/pc/glide`) | shared with NFS III / High Stakes; no picture comparison here | not tried |
| Graphics | the other shared picture rows ([player guide](player-guide.md#settings-menu)) | | | not tried in this game |
| Sound | Mute in Background | silence while another window is in front | the shared rows test | not tried in this game |
| Controls | Stick Dead Zone, Trigger Dead Zone | the part of the way that does nothing | the shared rows test | not tried in this game |
| Controls | the action rows (Steering, Accelerate, Brake, Handbrake and the others) | defaults: RT/LT accelerate/brake, left stick steering, A handbrake, RB/LB shift, Y camera, X look behind, Back reset car, B and Start Esc | a player on the Gamepad controller, a race with only the pad: RT held from race second 2 gives about 50 km/h and high revs at 0:08, the left stick steers | partial: buttons other than RT and the stick not checked |
| Other | Skip Logo Movies | leaves out `earts-av.mad` and `inPC-av.mad` | seen to work | partial: no measurement kept |

There is no Frame Rate row: the race's picture rate is not capped. A saved `race_fps` is ignored.

## The game's own settings (Options)

A new player gets the highest details: car detail and car chrome 2, special effects 3, view distance 3, textures 2, sky 2.
A saved player that still has exactly the lowest values the game once picked is raised once (`details_raised.txt` beside
`settings.ini`); any other choice stays. The player that is marked on the first page before you made one of your own is the
game's default player. The game writes it anew at each start, so its options do not last, as on the PC. Evidence:
[the log](PORTING-nfs5.md), section 6.

| Setting | In this port | How proven | Status |
|---|---|---|---|
| car detail, car lighting, world rendering quality, view distance: high | work | all four set to high on the game's page (shot), then a race: it loads and drives (shot at 0:31); view distance 0 against 3 compared at 16 moments | partial: no low/high picture comparison for the other three |
| screen size 1024 x 768, 1600 x 1200 | works: the game opens the size (log `grSstWinOpen 1024 x 768`), the Glide layer draws it at the Resolution Scale, Hor+ holds; the HUD is drawn smaller at 1024 x 768, and at native pixels at 1600 x 1200 (the game's look) | race shot at 16:9 (1024 x 768); race drives (1600 x 1200); not run with Metal at 1600 x 1200 | proven (CPU drawing at 1024 x 768); 1280 x 1024 and 856 x 480 not tried |
| wide screen | the game's letterbox (640 x 336 view). Held off while Aspect Ratio is 16:10 or 16:9 (`render.c`, flag 0x657d5c); at 4:3 it works as the game made it | wide screen on + 16:9: the normal widened race, no bars or doubled gauges (shot) | proven (held off under 16:9) |
| Display > rear view mirror on | works, also at 16:9 | shot | proven |
| Controllers > default controller Gamepad | works only with "reset defaults" after it: Gamepad alone leaves every control on the keyboard | page shots before and after; race with the test pad: RT held, about 90 km/h at 0:22 | proven (test pad) |
| (port) pad pointer in menus | outside races, and in a race standing still, the left stick and d-pad move the game's pointer, A clicks | test pad: pointer on "continue", A opens the main menu; in the pause menu A on "continue" resumes | partial: not tried with a real pad by hand |
| (port) pad set up once per player | a player on the keyboard gets the game's "reset defaults" for Gamepad once (`pad_switched.txt`) | test pad: fresh player switched, RT drives; kept after the game's exit; switched again if closed without it; no pad: nothing changes | proven (test pad) |
| advanced settings (lens flare, headlights, triple buffer, gamma, sky, reflections, shadows, shadow mapping, textured damage, texture detail, mip mapping, car chrome, special FX) | | | not tried |

Open:
- Triple buffer: in High Stakes the same THRASH option made the game quit (no mode with 3 buffers); not tried here.
