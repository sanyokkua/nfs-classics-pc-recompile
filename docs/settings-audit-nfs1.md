# Settings audit (NFS SE, Windows build)

One row per row of the settings menu of version 0.2.0. A row is **proven** when the change was seen in this game (a picture, a log line, a measurement); **partial** says what is missing; **not tried** rows have only the shared tests. Names and choices: [player guide](player-guide.md#settings-menu).

## Method

- **Picture rows:** the menu Control Central, which stands still (two shots without a change differ by 0.00), one window shot before and one after each change made as the menu makes it. Numbers: mean absolute difference per channel (0-255), share of pixels changed by more than 12, change of mean brightness.
- **Race rows:** race pictures and the simulation compared with 0.1.2 ([port log](PORTING-nfs1.md#same-race-as-012)).
- **Sound rows:** the samples the sound device gets (`NFSPC_WAV_OUT`), tested with a window.

## Measured picture rows

| Row, choice | Mean difference | Pixels changed by more than 12 | Brightness |
|---|---|---|---|
| Picture in the window: Stretch / Integer Scale (2000 x 1280 pixel window) | 40.5 / 63.2 | 68.8 / 79.2 % | +12.7 / -32.4 |
| Scaling Filter: Nearest / Sharp Bilinear | 4.68 / 2.25 | 16.9 / 5.2 % | 0.0 |
| Show FPS | 0.19 | 0.2 % | 0.0 |
| Post Anti-Aliasing (FXAA); Sharpening High; Bloom High | 0.22; 1.91; 1.32 | 0.5; 3.8; 1.8 % | 0.0; +0.1; +1.3 |
| Picture Look: Vivid / Warm / Cool / Cinematic | 3.04 / 3.47 / 3.43 / 3.72 | 7.9 / 12.1 / 15.7 / 19.4 % | -0.5 / +0.3 / -0.8 / +1.1 |
| Brightness +3; Contrast +3; Gamma +3 | 18.4; 6.59; 13.1 | 79.7; 0.0; 72.0 % | +18.4; -4.2; +13.1 |
| Saturation -3 / +3 | 13.5 / 5.48 | 59.4 / 25.6 % | +0.5 / -0.7 |
| Vignette High; Debanding High; Lens Flare High | 6.89; 0.34; 1.79 | 25.1; 0.0; 4.4 % | -6.9; 0.0; +1.8 |
| Chromatic Aberration High; Film Grain High | 3.93; 3.96 | 18.0; 0.0 % | 0.0; -0.1 |
| CRT Effect: Scanlines / CRT | 11.4 / 16.2 | 36.6 / 67.6 % | -10.1 / -10.5 |
| Remaster Preset | 1.06 | 0.2 % | +0.5 |

## Every row

| Section | Row | What it does in this game | Proof | Status |
|---|---|---|---|---|
| Graphics | Display mode | window or full screen; Cmd+F switches | not measured with this menu | not tried |
| Graphics | Picture in the window | Keep Shape, Stretch, Integer Scale | table above | proven |
| Graphics | Scaling Filter | Nearest, Bilinear, Sharp Bilinear | table above | proven |
| Graphics | VSync | Off, On | not measured with this menu | not tried |
| Graphics | Show FPS, FPS Corner, FPS Size | pictures each second and the slowest picture in milliseconds; corner and size show only while it is on | installed copy: its menu, top left, Medium | partial: other corners and sizes seen only in NFS II SE |
| Graphics | Race Resolution | the race's 3D at 1 to 4 times 640 x 480 | race pictures at 4x 16:9 and 2x 16:10, 4 steps each, equal to 0.1.2's in every pixel | proven |
| Graphics | Aspect Ratio | 4:3, 16:10, 16:9 in races | the same pictures; the simulation is the same at 2x and 4x 16:9 | proven |
| Graphics | Race Drawing | GPU (default) or CPU. Without a window and at 1x 4:3 the CPU draws | GPU pictures equal to 0.1.2's (above); the kit's host test compares the row drawing with a CPU drawing | partial: the row was not switched in a race with this menu |
| Graphics | View Distance | Original (28 slices at the far view) or Long (44) | Long at 3x 4:3, 4 steps, equal to 0.1.2's in every pixel; 4x 16:9 adds far road and scenery and the car record stays the same ([log](PORTING-nfs1.md#view-distance)) | proven |
| Graphics | Frame Rate | Original (33), 60, 120: pictures between the steps with cars and camera interpolated; one step of delay | the simulation is the same at 60 and 120; 60 gives 66.9 pictures a second at 3x 16:10 ([log](PORTING-nfs1.md#60-and-120-fps)) | partial: evenness and 120 on a 120 Hz display not measured; marked experimental, Original is the default |
| Graphics | Post Anti-Aliasing (FXAA), Sharpening, Bloom, Debanding, Vignette, Lens Flare, Chromatic Aberration, Film Grain, CRT Effect | picture effects | table above | proven |
| Graphics | Picture Look, Brightness, Contrast, Saturation, Gamma | colours | table above | proven |
| Graphics | Warmth | -3 to +3 | the kit's host test | not tried |
| Graphics | Remaster Preset | Sharpening, Bloom and Debanding Low, other effects off | table above | proven |
| Graphics | Original Look | every picture effect off | not measured with this menu | not tried |
| Sound | Master Volume, Mute | loudness; silence | the device's samples are the mixer's times the volume at 100, 60, 40, 10, 0 % and Mute, in every block | proven |
| Sound | Mute in Background | silence while another app is in front | the kit's host test | not tried |
| Controls | Controller and key rows, Reset Controls | remap every pad control, the stick swap and the game's keys (they swap); saved in `controls.ini` | a `controls.ini` with A and B swapped, sticks swapped and two keys swapped gives the same assignments as 0.1.2; the game receives the same input for W-as-Up as for Up and for A-as-gas as for RT ([remaster-runtime.md](remaster-runtime.md)) | proven |
| Controls | Test controller and keys | shows what the game receives | not tried | not tried |
| Controls | Vibration | the game drives force feedback only through `iforce.dll`, which reports no device | nothing to do | not used |
| Controls | Stick Dead Zone, Trigger Dead Zone | the part of the way that does nothing (default 12 % and 8 %) | the kit's tests | not tried |
| Other | Game files, Saves, Logs, About, All settings | folders, version, reset of every setting | not tried | not tried |

## Notes

- All picture and sound rows apply at once; Race Resolution, Aspect Ratio and Frame Rate at the next race picture; View Distance at the next race or F3.
- `settings.ini` keeps a row under its variable, `NFSPC_<NAME>`: `NFSPC_RACE_SCALE`, `NFSPC_RACE_ASPECT`, `NFSPC_RACE_FPS`, `NFSPC_RACE_DRAWING`, `NFSPC_VIEW_DISTANCE`, and so on.
- Variables that set a race row for one run: `NFSPC_SCALE=1..4`, `NFSPC_WIDE=0|1|2` (4:3, 16:9, 16:10), `NFSPC_FPS60=0|1|2`, `NFSPC_NFS1_FAR=0|1`, `NFSPC_NFS1_CPU=1`.
- Defaults: window, Keep Shape, Bilinear, VSync on, every effect off, Picture Look Original; races at 1x, 4:3, Original 33 fps, GPU, Original view distance.
- Not verified: the rows on a display other than the built-in one; switching Display mode while a race runs.
