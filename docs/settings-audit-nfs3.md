# Settings audit (NFS III Hot Pursuit, Windows build)

One row per row of the overlay menu. A row ships only if it is proven in this game: the change must be seen (a frame, a
log line, a measurement). Status: `proven`, `partial` (say what is missing), `broken`, `not tried`. The audits of the
other games: [settings-audit.md](settings-audit.md) (NFS SE), [settings-audit-nfs2.md](settings-audit-nfs2.md).

Method (2026-12-07, Apple M1 Pro, macOS 27): the scripted race (Corvette, Hometown, race-timed keys, `NFSPC_KEYS`
`R<seconds>` steps), windowed on the GPU path, window 1280 x 960 points (2560 x 1920 pixels), race resolution 2x 4:3
(the defaults then; since 2026-12-08 the defaults are 3x and 16:9, PORTING-nfs3.md section 10). `NFSPC_TEST_FREEZE=1000` stops the game thread at race step 1000 (race clock 0:07.60), so the window
keeps that race picture. In one run each row is set and reset in turn, 4 s apart: a window shot (`NFSPC_OVERLAY_SHOT`),
the row set (`NFSPC_TEST_SET=@<s>:<key>=<value>`), a second shot 1.5 s later, the row reset. The control row (no change)
gives 0.00 at the start and at the end of the run, and the first and last shots of the run are equal (0.00), so every
difference below is the row's own. Numbers: mean absolute difference per channel (0-255), share of pixels with a channel
changed by more than 12, change of mean brightness.

| Page | Row | What it does in this game | How proven | Status |
|---|---|---|---|---|
| Display | Display | Window or full screen | `fullscreen=1`: the shot is 3456 x 2168 (the display) instead of 2560 x 1920; log `swapchain 3456x2168` | proven |
| Display | Aspect Ratio | 4:3, stretch, integer | full screen: stretch 35.28 / 54 %, integer 35.12 / 57 % against 4:3. In the 4:3 window all three give the same picture (0.00): the window has the picture's shape and is exactly 2x | proven |
| Display | Scaling Filter | nearest, bilinear, sharp | full screen: nearest 1.41 / 2.9 %, sharp 0.71 / 1.0 % against bilinear. In the 2560 x 1920 window (exactly 2x) nearest and sharp are equal (1.64 / 3.3 % each) | proven |
| Display | VSync | FIFO or immediate | log: `swapchain 2560x1920, 2 images, ... vsync`, then `3 images, ... immediate` after `vsync=0`, and back | proven |
| Display | Show FPS | the counter | 0.27 / 0.2 % of pixels (the counter only) | proven |
| Graphics | Resolution | the game drawn at 1-4 x 640 x 480 | a frozen picture only changes when redrawn, so set from the start (`NFSPC_SCALE`), frozen at the same race moment (clock 0:07.60): crops of the same place show pixel steps on the fence and road lines at 1x and smooth edges at 4x; 1x and 4x against 2x 8.91 and 8.33 (part of that is the opponents, see the notes) | proven |
| Graphics | Aspect | 4:3, 16:10 or 16:9 in races (Hor+; 16:10 since 2026-12-08: Wide Screen On at the width kept in `wide_shape.ini`, PORTING-nfs3.md section 13). Since 2026-12-07 it is the game's own Wide Screen option (Options > Graphics, pause menu > Graphics): the row reads and writes the game's flag and its config.dat, no settings.ini key; the game's letterbox is replaced by the 16:9 view | 2026-12-09, in-car view at 16:9 and 16:10 (CD and Modern Patch, frozen race shots and window shots with Keep Shape and Stretch): the map's route inside its box, the dashboard to both edges with no line at its right end, the big needles on their dials; the car log the same as 0.1.0's (PORTING-nfs3.md section 16). 2026-12-08, 16:10: `NFSPC_WIDE=2` raced at 2304 x 1440 with the car log identical to 16:9's (30 of 30); the game's Wide Screen Off/On and the row agree both ways (4:3 <-> 16:10 after a restart), the Race Summary back at 4:3. 2026-12-07: changed in the overlay during a race: framebuffer 640 x 480 -> 854 x 480, game flag 0 -> 1, config.dat offset 0x10c = 1, read back at the next start; the game's own Wide Screen (pause menu, Enter) switches the picture the same way (PORTING-nfs3.md, section 7). Earlier: set from the start (`NFSPC_WIDE=1`), same race moment: 16:9 shows more road and fence to each side with the same vertical view, the dashboard, mirror, map and standings stay 4:3 in the middle; in the 4:3 window the 16:9 picture has bars above and below. 44.69 / 78 % against 4:3 | proven |
| Graphics | Race frame rate | Original (64 fps), 60 fps, 120 fps: pictures at the screen's rate with the camera object and the cars' transforms blended between the last two steps; cuts and late steps show the game's picture (fps60.c, since 2026-12-09) | 2026-12-09: per-step picture scans (alpha 0..1) of three scripted races, CD and Modern Patch: 0 vanish, 0 out-of-line in 892 steps with the car in view; car log Original = 60 = 120 on both builds; real time 0.94 / 1.87 pictures a step (PORTING-nfs3.md, section 15; pause menu and Esc resume at 60/120, CD and Modern Patch, fixed the same day) | proven (in-car view: no car to scan; quiet-machine judder not measured) |
| Graphics | Fast loading | Off/On: the menu music's fade before loading is 8 audio ticks instead of 100 | RACE to race clock 1.58 s -> 0.70 s, car log Off = On (PORTING-nfs3.md, section 14) | proven |
| Graphics | Post Anti-Aliasing (FXAA) | edge smoothing | 0.15 / 0.2 % (edges only), brightness unchanged | proven |
| Graphics | Sharpening | unsharp mask | level 3: 1.14 / 1.3 %, brightness unchanged | proven |
| Graphics | Bloom | glow around bright parts | level 3: 8.17 / 36 %, brightness +8.17 (the bright sky) | proven |
| Graphics | Color Style | original, vivid, warm, cool, cinematic | vivid 5.43 / 9.0 %, warm 4.66 / 25 %, cool 3.25 / 12 %, cinematic 9.32 / 67 % | proven |
| Graphics | Brightness | -3..3 | +3: brightness +24.0 | proven |
| Graphics | Contrast | -3..3 | +3: 12.08 / 75 % | proven |
| Graphics | Saturation | -3..3 | +3: 3.89 / 25 % | proven |
| Graphics | Gamma | -3..3 | +3: brightness +12.8 | proven |
| Graphics | Vignette | darker corners | level 3: brightness -10.5 | proven |
| Graphics | Debanding | dither on flat gradients | level 3: 0.51, no pixel by more than 12 (the sky gradient) | proven |
| Graphics | Lens Flare | flare from bright parts | level 3: brightness +56.3, 92 % of pixels: on this daylight track the bright sky gives a strong haze over the lower half (seen in the shot); level 1 is the sensible daytime setting | proven |
| Graphics | Chromatic Aberration | colour fringes towards the edges | level 3: 3.67 / 15 %, brightness unchanged | proven |
| Graphics | Film Grain | noise | level 3: 3.85 mean, no pixel by more than 12, brightness -0.25 | proven |
| Graphics | CRT Effect | off, scanlines, full CRT | 1: 12.83 / 37 %, 2: 17.35 / 67 %, brightness -10.4 / -11.5 | proven |
| Audio | Master Volume | scales what goes to the speakers | WAV capture (`NFSPC_WAV`) of the race, RMS over 30-50 s: 5,120 at 100 %, 2,539 at 50 % | proven |
| Audio | Mute | silence | RMS 0 for the whole run | proven |
| Controls | (information) | NFS3's pad: left stick steers, RT gas, LT brake, A handbrake, RB/LB shift, Y camera, X look behind, left stick press horn, Back reset car, right stick press spike strip (pursuit), keyboard L headlights; the menu keys | overlay shot of the page in a race (full screen); the pad itself is tested in PORTING-nfs3.md, section 2 | proven |
| Controls | Pad and key rows, Reset Controls | Remap every pad control, the stick swap and the game's keys (they swap); saved in controls.ini; reset to the defaults | input the game receives (`NFSPC_INPUT_LOG`) identical for W-as-Up vs Up and A-as-gas vs RT; W without the map reaches the game as W [remaster-runtime.md](remaster-runtime.md) | proven |
| Controls | Vibration | Rumble from the game's DirectInput force feedback | `NFSPC_RUMBLE_TRACE`: rumble requests in a race; with Off every request is marked Off and nothing reaches the pad. Not felt on a real pad | partial |
| Graphics | Remaster Preset, Original Look | Action rows: a set of safe effects (and Glide rows), or every effect off | shot grids day and night after the effects review [remaster-runtime.md](remaster-runtime.md) | proven |
| Graphics | Anisotropic Filtering | Off-16x on the GPU path | same-frame shots: distant road slightly sharper | proven |
| Graphics | Anti-Aliasing (MSAA) | Off, 2x, 4x | same-frame shots: polygon and (with Smooth) tree outlines smoothed | proven |
| Graphics | Cut-out Edges | Original or Smooth (filtered alpha-test and colour-key edges; alpha to coverage with MSAA) | same-frame shots: thinner, less stepped tree and fence outlines | proven |
| Display | Skip Intro Movies | Next start: the intro movies are not opened | main menu reached at 7 s with the row on | proven |

Race frame rate (since 2026-12-08): the race runs at 64 steps a second; 64 pictures judder on 60 and 120 Hz screens,
so 60 and 120 fps blend between steps as NFS II SE does (PORTING-nfs3.md, section 14).

Notes:
- Headless runs (`NFSPC_HEADLESS=1`) read no settings.ini and leave Volume/Mute out: these rows were tested windowed.
- The shot time must come after the freeze: at 4x the menus and loading are slower, and a shot at 50 s caught the race
  at 0:02.53, before step 1000. The 4x shot was taken at 70 s.
- Two runs at the same setting differ by 4.28 / 22 % in the frozen picture: the opponents' places (the standings list
  and the cars ahead) differ from run to run, while the player's car is identical (PORTING-nfs3.md, section 3). Rows
  are therefore compared inside one run; Resolution and Aspect are compared across runs and checked by eye.
- A row set by `NFSPC_TEST_SET` takes effect but the menu still shows the old value (after `fullscreen=1` the Display
  row read "Window" while the screen was full). That is the test hook: `NFSPC_TEST_SET` calls the row's apply function
  directly (host.cpp), while the menu keeps its own value for each row (overlay_core.cpp), so the hook changes the game
  but not the menu's display. A change made in the menu sets both.
- settings.ini keys: `fullscreen`, `aspect`, `filter`, `vsync`, `fps_counter`, `picture_scale`,
  `fxaa`, `sharpen`, `bloom`, `color`, `brightness`, `contrast`, `saturation`, `gamma`, `vignette`, `debanding`,
  `lens_flare`, `chromatic_aberration`, `film_grain`, `crt`, `volume`, `mute`.
- Not verified: the rows on a display other than the built-in one.
- `wide_shape.ini` (save folder, not settings.ini): `16:10` or `16:9`, the width the game's Wide Screen On means.
- `picture_aspect` in an old settings.ini is ignored since 2026-12-07 (the game's config.dat keeps the aspect); a player
  who had 16:9 sets it once more in either menu.
- Effects (2026-12-07, frozen race at 2x, PORTING-nfs3.md section 9): Sharpening High + Bloom High + Vivid together wash
  the daylight sky into haze; recommended for this game: FXAA on, Sharpening Low.

## The game's own Graphics menu (2026-12-09, play-test 2026-12-08)

- **Screen Size** shows only `640 x 480 x 16 (z)` (both builds). The game lists every 4:3 mode the Glide layer reports
  (CD: 512 x 384, 640 x 480, 800 x 600, 1024 x 768; Modern Patch adds 856 x 480, 960 x 720, 1280 x 1024, 1600 x 1200);
  a hook on the list's add function (0x448210) leaves all but 640 x 480 out. Why: a larger pick opened the race at that
  size, the 16:9 view (made for 640 x 480) did not apply, and the race was 4:3 with light-blue side bars, the pause
  menu's Graphics page too (PORTING-nfs3.md, section 15). The Resolution row draws the game larger instead.
- **Advanced: Z Buffer, Headlights** are selectable at 640 x 480 (z). The game greys Z Buffer when the picked mode has
  no z flag, and Headlights (projected texture) unless the renderer allows it and Z Buffer is on.
- **Advanced: Perspective, Track Lighting** stay greyed, and **Alpha Intensity** stays greyed. The game decides this by
  renderer, not by a caps query: the renderer index (0x7a3a54, from the driver name; Voodoo 2 = 4) gives a bit
  (0x7a3a58 = 1 << index = 0x10); Perspective and Track Lighting need bit 1 or 2 (the software renderers), Alpha
  Intensity needs bit 6 (Direct3D). On a real Voodoo 2 they are greyed the same way. Not enabled: forcing them would
  run code paths meant for other renderers, unproven here. Values seen (`NFSPC_WATCH`): 0x7a3a58 = 0x10,
  0x7a3a68 = 1, Z Buffer 0x6fbc34 = 1, Headlights 0x6fbc3c = 1, mode z flag = 1.
- High Stakes uses the same scheme (2026-12-09, High Stakes): Perspective's handler (0x485b50) needs bit 0 of
  [0x822f60] = 1 << renderer index (0 = softtria.dll); on the 3Dfx path the index is 1, so it stays greyed whatever
  caps the Glide layer answers. Perspective correction is a software-renderer option; a 3D card always draws
  perspective-correct.
