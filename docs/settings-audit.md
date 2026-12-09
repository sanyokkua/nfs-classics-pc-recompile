# Settings audit (NFS SE, Windows build)

One row per row of the overlay menu. A row ships only if it is proven in this game: the change must be seen (a frame, a
log line, a measurement). Status: `proven`, `partial` (say what is missing), `broken`, `not tried`.

Method (2026-12-07, Apple M1 Pro, macOS 27): a scripted race (race-timed input, `NFSPC_KEYS`/`NFSPC_PAD` `R<seconds>`
steps), windowed on the GPU path, 2x race resolution, Original frame rate, one window shot (`NFSPC_OVERLAY_SHOT`) at
66 s, each row against a base run of the same batch. Two runs without a change give the same picture (mean
difference 0.00), so every difference below is the row's own. Numbers: mean absolute difference per channel (0-255),
share of pixels changed by more than 12, change of mean brightness.

| Page | Row | What it does in this game | How proven | Status |
|---|---|---|---|---|
| Display | Display | Window or full screen; Cmd+F / F11 switch it | `NFSPC_FULLSCREEN=1`: the race fills the 3456 x 2104 display, 4:3 pillarboxed | proven |
| Display | Aspect Ratio | 4:3, stretch, integer | 2000 x 1240 window: stretch 90.3 / 61 %, integer 115.2 / 68 % against 4:3; in a 4:3 window all three are the same (expected) | proven |
| Display | Scaling Filter | nearest, bilinear, sharp (whole-factor prescale, then bilinear) | 1x race in a 2000 x 1240 window: nearest 8.5, sharp 4.2 against bilinear. At 2x race resolution in that window sharp equals bilinear: the factor is below 2 | proven |
| Display | VSync | FIFO or immediate | log: `swapchain ... 2 images, vsync` and `3 images, immediate` with `NFSPC_VSYNC=0` | proven |
| Display | Show FPS | presented pictures a second, bottom left | full-frame difference 0.85 / 0.2 % of pixels (the counter only) | proven |
| Graphics | Race resolution | The race's 3D at 1-4 x 640 x 480; dashboard, mirror and texts stay 1x | race shots at each step (PORTING-nfs1.md, race picture) | proven |
| Graphics | Race aspect | 4:3, 16:10 or 16:9 (Hor+: same vertical view, wider sides; HUD pieces at the screen's edges, unstretched; in the cockpit the dashboard's outer edges stretch to the screen sides; in the map's rows the map stays next to the wheel and only the dash right of it stretches); the steering wheel keeps its shape in all 8 cars (fixed again after 0.1.0: the Diablo's and Viper's rims reach under the map). The start lights are 5 equal boxes over the whole width. 16:10 fills a MacBook screen with Aspect Ratio 4:3 (keep shape) | race shots in chase and cockpit view at 1x, 2x, 4x; sky complete to the right edge (PORTING-nfs1.md, owner's video). 4x sky corners fixed. 16:10 (2026-12-08): chase, bumper and cockpit shots at 1x-4x complete to both edges, dashboard to the edges; GPU vs CPU same-frame 0 px except one 1x/2x frame also off at 16:9; car position identical to 16:9; 4x 16:10 60 fps (median 60, 5% low 58). After 0.1.0: all 8 cars' cockpits at 1x 16:9 and 16:10 (wheel round), start lights at 16:9 and 16:10; at 4:3 the layout code returns every column unchanged | proven |
| Graphics | Race frame rate | Original (33), 60, 120: pictures between simulation steps with the cars and the camera interpolated (transforms; cuts and a confidence check fall back to the step's own picture; one step, 30 ms, of delay) | Rebuilt 2026-12-09 after the play-test (car vanished or jumped). Forced 60/120 fps in 3 races (1x 16:10, 1x 16:9, 2x 16:10 120): 0 vanish, 0 jump, 0 out of line in 598 comparable pictures (before: 13 vanish in 182). Every car's state identical every 100 steps over 2,000-2,100 steps in Original, 60 and 120, chase and cockpit (constant input). Real pacing on an idle machine not measured after the rebuild (this machine was loaded: it stayed at 33); marked Experimental in the help, Original stays the default | partial |
| Graphics | View distance | Original: the game's track and scenery distance (28 slices at the far view); Long: 44 slices | 4x 16:9 shots at the same steps: far road and scenery added (up to 6,558 px), no glitches in 27 steps; car record identical in both; 4x 60 fps median 59 both (PORTING-nfs1.md, view distance) | proven |
| Graphics | Race drawing | GPU (default): the race's 3D drawn on the graphics card from the game's recorded drawing; CPU: drawn by the game as before. Headless runs and `NFSPC_NFS1_CPU=1` use CPU | same-frame shots GPU vs CPU pixel-identical at 1x 16:9 to 4x, 4:3/16:9, chase and cockpit, 4 tracks (2 pixels at the first frames); switched to CPU mid-race (`NFSPC_TEST_SET`) at 4x 16:9 60 fps: 59-61 fps before, 44-55 after; car record identical on both (PORTING-nfs1.md, race 3D on the GPU) | proven |
| Graphics | Post Anti-Aliasing (FXAA) | edge smoothing | same frame: 0.66 / 1.5 % (edges only), brightness unchanged | proven |
| Graphics | Sharpening | unsharp mask | level 3: 5.31 / 14.5 %, brightness +0.05 | proven |
| Graphics | Bloom | glow around bright parts | level 3: 23-32 / 62-70 %, brightness +6 to +7 (clouds, sea) | proven |
| Graphics | Color Style | original, vivid, warm, cool, cinematic | vivid 24.8 / 88 %, cinematic 35.4 / 94 % | proven |
| Graphics | Brightness | -3..3 | +3: brightness +25.8 | proven |
| Graphics | Contrast | -3..3 | +3: 48.0 / 93 % | proven |
| Graphics | Saturation | -3..3 | +3: 24.5 / 58 % | proven |
| Graphics | Gamma | -3..3 | +3: brightness +17.0 | proven |
| Graphics | Vignette | darker corners | level 3: brightness -9.0 | proven |
| Graphics | Debanding | dither on flat gradients | level 3: 0.94 / 1.4 % (sky gradient) | proven |
| Graphics | Lens Flare | flare from bright parts | level 3: brightness +13.8 | proven |
| Graphics | Chromatic Aberration | colour fringes towards the edges | level 3: 5.53 / 11.5 %, brightness unchanged | proven |
| Graphics | Film Grain | noise | level 3: 16-28 / 56-65 % | proven |
| Graphics | CRT Effect | off, scanlines, full CRT | 1: 32.7 / 63 %, 2: 47.9 / 92 %, brightness -8.6 | proven |
| Audio | Master Volume | scales what goes to the speakers | WAV capture (`NFSPC_WAV`) of the race, RMS 55-60 s: 13,570 at 100 %, 6,783 at 50 % | proven |
| Audio | Mute | silence | RMS 0 for the whole run | proven |
| Controls | Pad and key rows, Reset Controls | Remap every pad control, the stick swap and the game's keys (they swap); saved in controls.ini; reset to the defaults | input the game receives (`NFSPC_INPUT_LOG`) identical for W-as-Up vs Up and A-as-gas vs RT; W without the map reaches the game as W [remaster-runtime.md](remaster-runtime.md) | proven |
| Controls | Vibration | Rumble from the game's force feedback | the game drives no force feedback (only through iforce.dll): the row has nothing to do | not used |
| Graphics | Remaster Preset, Original Look | Action rows: a set of safe effects (and Glide rows), or every effect off | shot grids day and night after the effects review [remaster-runtime.md](remaster-runtime.md) | proven |

Notes:
- Headless runs (`NFSPC_HEADLESS=1`) read no settings.ini and leave Volume/Mute out: audio rows are tested windowed.
- Live rows: all of the above apply at once; Race resolution, Race aspect and Race frame rate apply at the next race frame.
- settings.ini keys: `fullscreen`, `aspect`, `filter`, `vsync`, `fps_counter`, `race_scale`, `race_aspect`, `race_fps`, `view_distance`,
  `fxaa`, `sharpen`, `bloom`, `color`, `brightness`, `contrast`, `saturation`, `gamma`, `vignette`, `debanding`,
  `lens_flare`, `chromatic_aberration`, `film_grain`, `crt`, `volume`, `mute`.
- Defaults (2026-12-08): windowed, 4:3, bilinear, vsync on, every effect off, colour Original; race 1x, 4:3, Original.
- Not verified: the rows on a display other than the built-in one; Display switching while a race runs (switched at start).
