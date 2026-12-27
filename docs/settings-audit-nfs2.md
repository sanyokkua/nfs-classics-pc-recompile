# Settings audit (NFS II SE, Windows build)

One row per row of the settings menu. A row counts as proven only when its change is seen in this game (a picture, a log line, a measurement). Status: `proven`, `partial`, `not proven`, `not tried`. NFS SE's audit is [settings-audit-nfs1.md](settings-audit-nfs1.md).

Method: the scripted race stands still at step 600 (`NFSPC_TEST_FREEZE`), rain off, drawn by Metal at 2x 16:9 in a window of 1000 x 640 points; a window shot before and after each change made the way the menu makes it. The picture went back to the same one after every row (0.00). Numbers: mean absolute difference per channel (0-255); share of pixels changed by more than 12 / changed at all; change of mean brightness.

## Graphics

| Row (default) | Result | Status |
|---|---|---|
| Display mode (Window) | Full Screen: the shot is 3456 x 2168 instead of 2000 x 1280 | proven |
| Picture in the window (Keep Shape) | Stretch 21.01, 44.8 / 90.5 %, +5.3; Integer Scale 24.54, 51.6 / 81.9 %, -10.5 | proven |
| Scaling Filter (Bilinear) | Nearest 0.56, 1.1 / 30.4 %; Sharp 0.00: it equals Bilinear while the factor is below 2 | proven |
| VSync (On) | no change of a picture; the log shows the value is taken. Effect on pacing not measured | partial |
| Show FPS (Off) | 0.14, 0.1 / 0.1 %. Race at 4x 16:10 in an installed copy: 47.4 pictures a second with it off, 48.8 on (what else ran on the Mac is not noted) | proven |
| FPS Corner, FPS Size | every corner in every size, changed in a race of an installed copy; the choice stood at the next start | proven |
| Resolution Scale (3x) | against 3x, each in a start of its own: 1x, 2x, 4x differ in 45.7, 32.4, 26.3 % of pixels (by more than 8: 3.9, 1.1, 0.6 %); drawn 854 x 480, 1706 x 960, 3414 x 1920 | proven |
| Anisotropic Filtering (Off) | 0.00 in the still picture: it counts from the next picture the game draws; the log shows the value is taken | not proven |
| Anti-Aliasing (MSAA) (Off) | 0.00, as above; the log shows `MSAA 4x` set up | not proven |
| Cut-out Edges (Original) | 0.00, as above | not proven |
| Aspect Ratio (16:9) | against 16:9: 4:3 differs in 91.8 % of pixels (60.2 % by more than 8), 16:10 in 89.2 % (50.1 %); drawn 1920 x 1440 and 2304 x 1440 at 3x | proven |
| Post Anti-Aliasing (FXAA) (Off) | 0.12, 0.2 / 3.2 %, brightness 0.0 | proven |
| Sharpening (Off) | High: 1.08, 1.3 / 56.5 %, 0.0 | proven |
| Bloom (Off) | High: 0.09, 0.0 / 6.6 %, +0.1. This night scene has almost nothing bright | partial (bright scene) |
| Debanding (Off) | High: 0.61, 0.0 / 49.0 %, 0.0 | proven |
| Vignette (Off) | High: 3.35, 6.1 / 77.1 %, -3.3 | proven |
| Lens Flare (Off) | High: 0.04, 0.0 / 4.4 %, 0.0 | partial (bright scene) |
| Chromatic Aberration (Off) | High: 0.96, 3.9 / 34.6 %, 0.0 | proven |
| Film Grain (Off) | High: 3.17, 0.0 / 84.7 %, 0.0 | proven |
| CRT Effect (Off) | Scanlines 6.03, 18.9 / 77.8 %, -5.2; CRT 8.67, 38.5 / 84.6 %, -5.2 | proven |
| Picture Look (Original) | Vivid 1.17, Warm 1.93, Cool 1.88, Cinematic 1.15; brightness +0.7, -0.3, +0.1, +0.1 | proven |
| Brightness (0) | +3: 21.06, 82.9 / 84.6 %, +21.1 | proven |
| Contrast (0) | +3: 7.71, -7.4 | proven |
| Saturation (0) | -3: 4.22, -1.8; +3: 1.91, +1.1 | proven |
| Gamma (0) | +3: 13.36, 80.3 / 84.6 %, +13.4 | proven |
| Warmth (0) | the drawing test (`engine/pc/tests/host_test.mm`) only | not tried |
| Remaster Preset | 1.03, 0.1 / 67.6 %. It sets Sharpening, Bloom, Debanding Low, the other effects off, Anisotropic 8x, MSAA 4x, Cut-out Edges Smooth | proven |
| Original Look | | not tried |

## Sound

| Row (default) | Result | Status |
|---|---|---|
| Master Volume (100%), Mute (Off) | the samples for the sound device are the mixer's times the volume at 100, 60, 40, 10 and 0 %, in every block with sound (60 s, 0 wrong) | proven |
| Mute in Background (Off) | the rows test (`host_test.mm`) only | not tried |

## Controls

| Row (default) | Result | Status |
|---|---|---|
| Test controller and keys | | not tried |
| Pad and key rows, Reset Controls | the layout is set and saved by the shared code (`controls.ini`); a remap has not been measured on 0.2.0 | not tried |
| Vibration (On) | 7 requests in a race, one with strength; the one after Off is marked Off; felt with a PS4 controller over Bluetooth. Off not tried by hand | partial (Off) |
| Stick Dead Zone (12%), Trigger Dead Zone (8%) | the rows test (`host_test.mm`) only | not tried |

## Tweaks: the game's race keys

Drawn by the CPU at 1x 4:3 with no window, changed at 8 s of the race, the picture at step 600 against one without the change; all looked at. How a row works: [PORTING-nfs2.md](PORTING-nfs2.md), section 5. All `proven`.

| Row: choice | Pixels that differ / by more than 8 | Seen |
|---|---|---|
| Rain: On | 2.8 / 1.7 % | streaks and drops |
| Car Detail: Low | 2.1 / 0.7 % | the car |
| View Distance: Near; Middle | 2.8 / 1.1 %; 0.8 / 0.5 % | the ship and the far road are missing or cut |
| Horizon: Off | 29.5 / 29.2 % | black sky |
| HUD: Off; Part | 16.6 / 16.0 %; 4.7 / 4.4 % | dials, bar and map gone; map gone |
| Rear-View Mirror: Off | 17.7 / 3.4 % | the mirror is gone |
| Game Brightness: 1.0; 2.3 | 98.7 / 97.1 %; 98.7 / 98.3 % | darker; brighter |
| Music, Sound Effects: Off, then On | sound recorded | with both off the output is silent (RMS 0); music alone comes back first (5,697), then the effects (9,829 and more) |

## Other

| Row (default) | Result | Status |
|---|---|---|
| Skip Logo Movies (Off; from the next start; not in the other build) | On skips the intro (log), Off does not | proven |
| Game files, Saves, Logs, About, All settings | | not tried |

## Keys and limits

- `settings.ini` keys are the rows' variable names: `NFSPC_FULLSCREEN`, `NFSPC_ASPECT`, `NFSPC_FILTER`, `NFSPC_VSYNC`, `NFSPC_FPS_COUNTER`, `NFSPC_FPS_CORNER`, `NFSPC_FPS_SIZE`, `NFSPC_PICTURE_SCALE`, `NFSPC_PICTURE_ASPECT`, `NFSPC_ANISOTROPIC`, `NFSPC_MSAA`, `NFSPC_CUTOUT_EDGES`, `NFSPC_FXAA`, `NFSPC_SHARPEN`, `NFSPC_BLOOM`, `NFSPC_DEBANDING`, `NFSPC_VIGNETTE`, `NFSPC_LENS_FLARE`, `NFSPC_CHROMATIC_ABERRATION`, `NFSPC_FILM_GRAIN`, `NFSPC_CRT`, `NFSPC_COLOR`, `NFSPC_BRIGHTNESS`, `NFSPC_CONTRAST`, `NFSPC_SATURATION`, `NFSPC_GAMMA`, `NFSPC_WARMTH`, `NFSPC_VOLUME`, `NFSPC_MUTE`, `NFSPC_MUTE_BACKGROUND`, `NFSPC_RUMBLE`, `NFSPC_DEAD_ZONE`, `NFSPC_TRIGGER_DEAD_ZONE`, `NFSPC_SKIP_INTRO`. The race key rows are the game's own values and are not in the file.
- Not verified: the rows on a display other than the built-in one.
