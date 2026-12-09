# Settings audit (Need for Speed: High Stakes, Windows build)

One row per row of the overlay menu. A row ships only if it is proven in this game: the change must be seen (a frame, a
log line, a measurement). Status: `proven`, `partial` (say what is missing), `broken`, `not tried`. The audits of the
other games: [settings-audit.md](settings-audit.md) (NFS SE), [settings-audit-nfs2.md](settings-audit-nfs2.md),
[settings-audit-nfs3.md](settings-audit-nfs3.md).

Method (2026-12-08, Apple M1 Pro, macOS 27): the scripted race (first car, Hometown, `NFSPC_KEYS`), windowed on the GPU
path, window 1280 x 960 points (2560 x 1920 pixels), the defaults (Resolution 3x, the game's Wide Screen on: a 2560 x
1440 picture with bars above and below in the 4:3 window), a fresh save folder. `NFSPC_TEST_FREEZE=1000` stops the game
thread at race step 1000 (race clock 0:07.60), so the window keeps that race picture. In one run each row is set and
reset in turn, 4 s apart: a window shot (`NFSPC_OVERLAY_SHOT`), the row set (`NFSPC_TEST_SET=@<s>:<key>=<value>`), a
second shot 1.5 s later, the row reset. The control row (no change) gives 0.00 at the start and in the middle of the
run, and the first shot and the middle control shot are equal (0.00), so every difference below is the row's own.
Numbers: mean absolute difference per channel (0-255), share of pixels with a channel changed by more than 12, change
of mean brightness.

| Page | Row | What it does in this game | How proven | Status |
|---|---|---|---|---|
| Display | Display | Window or full screen | `fullscreen=1`: the shot is 3456 x 2168 (the display) instead of 2560 x 1920; log `swapchain 3456x2168` | proven |
| Display | Aspect Ratio | 4:3, stretch, integer | full screen: stretch 23.15 / 42 %, integer 8.65 / 15 % against 4:3 | proven |
| Display | Scaling Filter | nearest, bilinear, sharp | full screen at 1x (854 x 480 shown at about 4x): sharp 1.27 / 3.7 %, nearest 1.67 / 4.5 % against bilinear, control 0.00. At 3x nearest gives 0.68 / 1.7 % and sharp 0.00: the 3x picture fills the screen at less than 2x, and sharp is nearest to the largest whole multiple (1) and then bilinear | proven |
| Display | VSync | FIFO or immediate | log: `swapchain 2560x1920, 2 images, ... vsync`, then `3 images, ... immediate` after `vsync=0`, and back | proven |
| Display | Show FPS | the counter | 0.16 / 0.1 % of pixels (the counter only) | proven |
| Graphics | Resolution | the game drawn at 1-4 x 640 x 480 | a frozen picture only changes when redrawn, so set from the start (`NFSPC_SCALE`), frozen at the same race moment (clock 0:07.60), full screen: a crop of the same place shows blocky road lines, lamp and trees at 1x and smooth edges at 3x; 5.92 / 18 % (part of that is the opponents, see the notes) | proven |
| Graphics | Aspect | 4:3, 16:10 or 16:9 in races (Hor+; 16:10 since 2026-12-08: the game's Wide Screen On gives the wide shape last picked, kept in wide_shape.ini; 16:10 race shot 768 x 480 at 1x with the HUD in the middle 640, PORTING-nfs4.md section 9). It is the game's own Wide Screen option (Options > Graphics, pause menu > Graphics): the row reads and writes the game's flag and its config.dat, no settings.ini key; the game's letterbox is replaced by the 16:9 view | changed in the overlay menu during the frozen race (Graphics, Aspect, left): the menu shows 4:3 and "Applied and saved", game flag 0x7bd9ac 1 -> 0, menu copy 0x722748 0, config.dat offset 0x158 = 0. The picture, set from the start (`NFSPC_WIDE`), frozen at the same moment: 16:9 shows more road, fence and castle to each side with the same vertical view; the map, LAP/TIME, damage, standings and gauges stay where they are in 4:3, inside the middle 4:3 area. 45.13 / 69 % against 4:3 | proven |
| Graphics | Race frame rate | Original (32 fps motion), 60, 120 (`race_fps`, off by default): the cars and camera blended between the game's 32 Hz ticks | headless capture of every picture, retail and Modern Patch (2026-12-09): 0 vanished cars, 0 out-of-line, x-jumps not above Original; car log identical to Original over the whole run at 60 and 120 on both builds; 2-3 one-picture darker cars a race at 120. Windowed GPU pacing not re-measured (PORTING-nfs4.md section 9) | partial |
| Graphics | Post Anti-Aliasing (FXAA) | edge smoothing | 0.28 / 0.8 % (edges only), brightness unchanged | proven |
| Graphics | Sharpening | unsharp mask | level 3: 1.03 / 2.3 %, brightness unchanged | proven |
| Graphics | Bloom | glow around bright parts | level 3: 4.52 / 20 %, brightness +4.52 (the sky) | proven |
| Graphics | Color Style | original, vivid, warm, cool, cinematic | vivid 4.22 / 11 %, warm 2.60 / 17 %, cool 2.13 / 15 %, cinematic 6.66 / 40 % | proven |
| Graphics | Brightness | -3..3 | +3: brightness +19.7 | proven |
| Graphics | Contrast | -3..3 | +3: 9.69 / 54 % | proven |
| Graphics | Saturation | -3..3 | +3: 2.14 / 9.9 % | proven |
| Graphics | Gamma | -3..3 | +3: brightness +8.3 | proven |
| Graphics | Vignette | darker corners | level 3: brightness -5.9 | proven |
| Graphics | Debanding | dither on flat gradients | level 3: 0.48, no pixel by more than 12 (the sky gradient) | proven |
| Graphics | Lens Flare | flare from bright parts | level 3: brightness +21.2, 35 % of pixels (a haze from the bright sky); level 1: brightness +6.8 | proven |
| Graphics | Chromatic Aberration | colour fringes towards the edges | level 3: 2.01 / 5.6 %, brightness unchanged | proven |
| Graphics | Film Grain | noise | level 3: 2.53 mean, no pixel by more than 12, brightness unchanged | proven |
| Graphics | CRT Effect | off, scanlines, full CRT | 1: 6.83 / 19 %, brightness -5.3; 2: 9.08 / 33 %, brightness -5.6 | proven |
| Audio | Master Volume | scales what goes to the speakers | WAV capture (`NFSPC_WAV`) of two runs, 30-80 s: peak 32768 and RMS 5,804 at 100 %, peak 16384 and RMS 3,136 at 50 % | proven |
| Audio | Mute | silence | set during the race: RMS 0 from then on | proven |
| Controls | (information) | NFS4's pad: left stick steers, RT gas, LT brake, A handbrake, RB/LB shift, Y camera, X look behind, left stick press horn (siren), right stick press lights, Back reset car; the menu keys | overlay shot of the page; the pad itself is tested in PORTING-nfs4.md (RT, LT, the stick and Y in a race) | proven |
| Controls | Pad and key rows, Reset Controls | Remap every pad control, the stick swap and the game's keys (they swap); saved in controls.ini; reset to the defaults | input the game receives (`NFSPC_INPUT_LOG`) identical for W-as-Up vs Up and A-as-gas vs RT; W without the map reaches the game as W [remaster-runtime.md](remaster-runtime.md) | proven |
| Controls | Vibration | Rumble from the game's DirectInput force feedback | `NFSPC_RUMBLE_TRACE`: rumble requests in a race; with Off every request is marked Off and nothing reaches the pad. Not felt on a real pad | partial |
| Graphics | Remaster Preset, Original Look | Action rows: a set of safe effects (and Glide rows), or every effect off | shot grids day and night after the effects review [remaster-runtime.md](remaster-runtime.md) | proven |
| Graphics | Anisotropic Filtering | Off-16x on the GPU path | same-frame shots: distant road slightly sharper | proven |
| Graphics | Anti-Aliasing (MSAA) | Off, 2x, 4x | same-frame shots: polygon and (with Smooth) tree outlines smoothed | proven |
| Graphics | Cut-out Edges | Original or Smooth (filtered alpha-test and colour-key edges; alpha to coverage with MSAA) | same-frame shots: thinner, less stepped tree and fence outlines | proven |
| Graphics | Resolution vs the game's Screen Size | the game's Screen Size (Modern Patch) is fixed at 640 x 480; the Resolution row sets the size | Modern Patch at 1600 x 1200: race opened at 640 x 480, widened 854 x 480 at 1x, the game's row reads back 640 x 480 | proven |
| Display | Skip Intro Movies | Next start: the intro movies are not opened | main menu reached at 7 s with the row on | proven |

Race frame rate: the race runs 64 steps a second, but two at each tick of a 32 Hz clock, and the race loop redraws the
same state until the next tick; so 64 pictures a second show 32 moves (PORTING-nfs4.md section 9, which corrects the
earlier note here that nothing needed blending).

Notes:
- Headless runs (`NFSPC_HEADLESS=1`) read no settings.ini and leave Volume/Mute out: these rows were tested windowed.
- Two runs at the same setting differ in the frozen picture: the opponents' places (the standings and the cars ahead)
  differ from run to run, while the player's car is identical (PORTING-nfs4.md). Rows are therefore compared inside one
  run; Resolution and Aspect are compared across runs and checked by eye.
- A row set by `NFSPC_TEST_SET` takes effect but the menu still shows the old value (the hook calls the row's apply
  function directly, the menu keeps its own value). The Aspect row has no settings.ini key, so it was changed through
  the menu itself (`NFSPC_OVERLAY_SCRIPT`).
- At 100 % volume the race reaches full scale (peak 32768): the brief clipping around the race start is the game's own
  mix (PORTING-nfs4.md), not the Volume row.
- settings.ini keys: `fullscreen`, `aspect`, `filter`, `vsync`, `fps_counter`, `picture_scale`, `fxaa`, `sharpen`,
  `bloom`, `color`, `brightness`, `contrast`, `saturation`, `gamma`, `vignette`, `debanding`, `lens_flare`,
  `chromatic_aberration`, `film_grain`, `crt`, `volume`, `mute`.
- Not verified: the rows on a display other than the built-in one.

## The game's own Advanced Graphics rows (2026-12-09)

Same race frame (retail, step 1000), one config.dat word changed per run; noise between two unchanged runs 1.9-2.0
mean, 4.9 % of pixels. Details in PORTING-nfs4.md section 9.

| Row | Result | Port change |
|---|---|---|
| Fog | off: no fog calls, clear distance (8.6 / 18.7 %) | none |
| Z Buffer | off: no visible change (1.5, noise); the same depth modes are set | none |
| Triple Buffer | on: the game quit at start (no mode with 3 colour buffers) | kept off by a hook; the race then runs (proven) |
| Headlights Projected / Vertex | day: no difference (2.0, noise); night not reached headlessly | none; not verified at night |
| Perspective | greyed in the game: software renderer only | none |

## Aspect matrix (D1, 2026-12-09)

Windowed, retail and Modern Patch, window 1280 x 960 and 1280 x 800 points, the Aspect row 4:3 / 16:10 / 16:9, the host
Aspect Ratio Keep Shape / Stretch / Integer, each at the front end, in the race and paused (108 shots, bars measured):
bars appear only where the window and picture shapes differ, Stretch fills the window in races, Integer is centred, no
shot shows clear-colour edges. Example, 1280 x 800 window, 16:10 race: no bars in any mode. The Modern Patch front end
measures 26 px more at the bottom with Integer (its menu's dark bottom edge, judged by eye). Proven.
