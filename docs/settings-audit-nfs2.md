# Settings audit (NFS II SE, Windows build)

One row per row of the overlay menu. A row ships only if it is proven in this game: the change must be seen (a frame, a
log line, a measurement). Status: `proven`, `partial` (say what is missing), `broken`, `not tried`. NFS SE's audit is
[settings-audit.md](settings-audit.md).

Method (2026-12-07, Apple M1 Pro, macOS 27; before the defaults changed to 3x 16:9 60 fps): the scripted race (race-timed keys, `NFSPC_KEYS` `R<seconds>` steps), windowed
on the GPU path, window 1000 x 620 points (2000 x 1240 pixels), race resolution 2x 4:3, Original frame rate.
`NFSPC_TEST_FREEZE=1000` stops the game thread at race step 1000, so the window keeps that race picture; a window shot
(`NFSPC_OVERLAY_SHOT`) is taken at 50 s, the row is changed at 53 s (`NFSPC_TEST_SET=@53:<key>=<value>`), and a second shot
is taken at 56 s. Two runs without a change give the same pair of shots (mean difference 0.00 in both), so every difference
below is the row's own. NFS2's pause screen cannot be used: its camera keeps moving (two shots of one paused race differ by
14.1). Numbers: mean absolute difference per channel (0-255), share of pixels changed by more than 12, change of mean
brightness.

| Page | Row | What it does in this game | How proven | Status |
|---|---|---|---|---|
| Display | Display | Window or full screen | `fullscreen=1`: the shot is 3456 x 2168 (the display) instead of 2000 x 1240 | proven |
| Display | Aspect Ratio | Keep Shape (the picture's own shape: 4:3, or 16:9 when the game draws 16:9; settings.ini value `4:3`), Stretch, Integer Scale | stretch 24.11 / 51 %, integer 36.20 / 65 % against 4:3; 2026-12-07: with the game at 16:9, Keep Shape shows the 16:9 picture letterboxed in a 4:3 window (the first choice was labelled "4:3", which made Stretch look like the way to fill a wide screen: the owner's video) | proven |
| Display | Scaling Filter | nearest, bilinear, sharp | race at 1x: nearest 1.48 / 3.6 %, sharp 0.74 / 1.5 % against bilinear. At 2x in this window sharp equals bilinear (0.00): the factor is below 2 | proven |
| Display | VSync | FIFO or immediate | log: `swapchain 2000x1240, 2 images, ... vsync`, then `3 images, ... immediate` after `vsync=0` | proven |
| Display | Show FPS | the counter: a bar beside or under the picture, else bottom centre (clear of RECORD, 2026-12-08) | 0.20 / 0.2 % of pixels (the counter only) | proven |
| Graphics | Resolution | the game drawn at 1-4 x 640 x 480; default 3x (2026-12-07) | a frozen picture only changes when redrawn, so set from the start: crops of the same place show pixel steps at 1x and smooth edges at 4x; 3x and 4x against 2x 21.9 and 20.7 (a later picture: at 3x and 4x the drawing is slower) | proven |
| Graphics | Aspect | 4:3, 16:10 or 16:9 in races (Hor+); default 16:9 (2026-12-07); 16:10 added 2026-12-08 (fills a MacBook screen with Keep Shape: no bars, no stretch; car log identical to 16:9) | set from the start: at the same race moment (race timer 0:23.32 in both) 16:9 shows more road and scenery to each side, the HUD stays 4:3 at the corners; 26.71 / 53 % | proven |
| Graphics | Race frame rate | Original (65 fps), 60, 120; default Original (2026-12-08; was 60) | rebuilt 2026-12-08 (PORTING-nfs2.md, 3b): the game draws 65 half-steps a second; 60 / 120 fps interpolate the cars' and the camera's transforms between the last two. 0 pictures off the path between the game's own two half-step views (direction within 0.005 degrees) and 0 camera or player-car pictures off the line of their neighbours in 6 races (3 tracks, 60 and 120 fps); pictures between leave 0 words of the game's data changed (`NFSPC_FPS60_CHECK`). The car log against Original is open (the machine was too loaded for two Original runs to agree) | experimental until the car log; Original by default |
| Graphics | Post Anti-Aliasing (FXAA) | edge smoothing | 0.15 / 0.3 % (edges only), brightness unchanged | proven |
| Graphics | Sharpening | unsharp mask | level 3: 1.30 / 1.9 %, brightness unchanged | proven |
| Graphics | Bloom | glow around bright parts (threshold 0.8 since 2026-12-08: a day sky no longer veils the picture) | level 3: 2.03 / 3.2 %, brightness +2.03 (threshold 0.55) | proven |
| Graphics | Color Style | original, vivid, warm, cool, cinematic | vivid 4.47 / 9.3 %, warm 2.32 / 2.2 %, cool 2.22 / 2.2 %, cinematic 8.23 / 48 %; vivid darkens the night tracks (mean brightness 38.8 -> 35.4 at 3x 16:9), so it is not a default; 2026-12-08: vivid is colour only (no contrast), mean brightness kept (39.7 -> 40.5) | proven |
| Graphics | Brightness | -3..3 | +3: brightness +22.5 | proven |
| Graphics | Contrast | -3..3 | +3: 11.24 / 56 % | proven |
| Graphics | Saturation | -3..3 | +3: 2.37 / 14 % | proven |
| Graphics | Gamma | -3..3 | +3: brightness +12.4 | proven |
| Graphics | Vignette | darker corners | level 3: brightness -6.95 | proven |
| Graphics | Debanding | dither on flat gradients | level 3: 0.58, no pixel by more than 12 (the night sky gradient) | proven |
| Graphics | Lens Flare | flare from bright parts | level 3: brightness +5.04 | proven |
| Graphics | Chromatic Aberration | colour fringes towards the edges | level 3: 1.63 / 6.7 %, brightness unchanged | proven |
| Graphics | Film Grain | noise | level 3: 3.66 mean, brightness -0.26 | proven |
| Graphics | CRT Effect | off, scanlines, full CRT | 1: 7.55 / 24 %, 2: 10.61 / 48 %, brightness -6.7 | proven |
| Audio | Master Volume | scales what goes to the speakers | WAV capture (`NFSPC_WAV`) of the race, RMS over 25-45 s: 12,925 at 100 %, 6,406 at 50 % | proven |
| Audio | Mute | silence | RMS 0 for the whole run | proven |
| Controls | (information) | NFS2's pad: left stick steers, RT gas, LT brake, A handbrake, RB/LB shift, Y view, X look behind, left stick press horn; the menu rows | overlay shot of the page in a race; the pad itself is tested in PORTING-nfs2.md, section 2 | proven |
| Controls | Pad and key rows, Reset Controls | Remap every pad control, the stick swap and the game's keys (they swap); saved in controls.ini; reset to the defaults | input the game receives (`NFSPC_INPUT_LOG`) identical for W-as-Up vs Up and A-as-gas vs RT; W without the map reaches the game as W [remaster-runtime.md](remaster-runtime.md) | proven |
| Controls | Vibration | Rumble from the game's DirectInput force feedback | `NFSPC_RUMBLE_TRACE`: rumble requests in a race; with Off every request is marked Off and nothing reaches the pad. Not felt on a real pad | partial |
| Graphics | Remaster Preset, Original Look | Action rows: a set of safe effects (and Glide rows), or every effect off | shot grids day and night after the effects review [remaster-runtime.md](remaster-runtime.md) | proven |
| Graphics | Anisotropic Filtering | Off-16x on the GPU path | same-frame shots: distant road slightly sharper | proven |
| Graphics | Anti-Aliasing (MSAA) | Off, 2x, 4x | same-frame shots: polygon and (with Smooth) tree outlines smoothed | proven |
| Graphics | Cut-out Edges | Original or Smooth (filtered alpha-test and colour-key edges; alpha to coverage with MSAA) | same-frame shots: thinner, less stepped tree and fence outlines | proven |
| Display | Skip Intro Movies (shared row) | Off, On (next start; not in the other build of nfs2sea.exe) | Skip: main menu 8 s after start with no key (Play: after the 117 s movie); log `intro movie skipped` | proven |
| Race | Rain, Car Detail, View Distance, Horizon, HUD, Rear-View Mirror, Music, Sound Effects, Game Brightness | the game's own F1-F10 race keys (live value; a change presses the key's action) | each key's value read from a race; each row set in a race (`NFSPC_TEST_SWITCH`, HUD also through the overlay menu): pictures, WAV RMS, brightness (PORTING-nfs2.md, section 6c) | proven |

The game's own graphics options (Options > graphics) are the same values as the Race rows Car Detail, View Distance,
Horizon and Game Brightness (F10: the Glide gamma, 6 = 1.5, applied by the GPU resolve; the overlay's Brightness/Gamma
adjust the finished picture on top, both work together).

Notes:
- Headless runs (`NFSPC_HEADLESS=1`) read no settings.ini and leave Volume/Mute out: these rows were tested windowed.
- Two separate frozen runs differ by 0.34 / 1.0 % (the last picture before the freeze is not always the same one), so rows
  are compared inside one run; Resolution and Aspect, which need new pictures, are compared across runs and checked by
  eye.
- settings.ini keys: `fullscreen`, `aspect`, `filter`, `vsync`, `fps_counter`, `picture_scale`, `picture_aspect`,
  `race_fps`, `fxaa`, `sharpen`, `bloom`, `color`, `brightness`, `contrast`, `saturation`, `gamma`, `vignette`,
  `debanding`, `lens_flare`, `chromatic_aberration`, `film_grain`, `crt`, `volume`, `mute`, `skip_intro` (the Race rows
  are the game's own values: not in settings.ini).
- Not verified: the rows on a display other than the built-in one.
