# Settings audit (Need for Speed: High Stakes, Windows build)

One row per row of the settings menu. A row ships only if it is proven in this game: the change must be seen (a frame, a log line, a measurement).
Status: `proven`, `partial` (say what is missing), `broken`, `not tried`. Version 0.2.0 draws with Metal; the effect of most picture rows is not yet
proven in this game. "Kit test" means the porting kit's `engine/pc/tests/host_test.mm`, which checks shared code on test pictures, not in this game.
The audits of the other games: [settings-audit-nfs1.md](settings-audit-nfs1.md) (NFS SE), [settings-audit-nfs2.md](settings-audit-nfs2.md),
[settings-audit-nfs3.md](settings-audit-nfs3.md).

| Section | Row | What it does in this game | How proven | Status |
|---|---|---|---|---|
| Graphics | Display mode | window or full screen | | not tried |
| Graphics | Picture in the window | Keep Shape, Stretch, Integer Scale | kit test (drawn rectangles) | not tried |
| Graphics | Scaling Filter | Nearest, Bilinear, Sharp Bilinear | | not tried |
| Graphics | VSync | Off, On | | not tried |
| Graphics | Show FPS, FPS Corner, FPS Size | pictures each second and the slowest one in milliseconds; corner and size show only while it is on | installed copy, its menu: top left, Medium; corners and sizes in NFS II SE | proven |
| Graphics | Resolution Scale | the game drawn at 1x to 4x 640 x 480; default 3x | log at 3x: `GPU framebuffer 2560 x 1440` for a 16:9 race, 1920 x 1440 for the menus | proven |
| Graphics | Aspect Ratio | 4:3, 16:10, 16:9 in races (default 16:9); the game's own Wide Screen flag, no `settings.ini` key | set from the start: 640 x 480, 768 x 480, 854 x 480 at 1x; the CPU picture in 16:9 at 3x equals 0.1.2's in every pixel. A change from the menu during a race is not checked | partial |
| Graphics | Anisotropic Filtering | Off to 16x | kit test (Glide) | not tried |
| Graphics | Anti-Aliasing (MSAA) | Off, 2x, 4x | kit test (Glide) | not tried |
| Graphics | Cut-out Edges | Original or Smooth edges of trees, fences and signs | kit test (Glide) | not tried |
| Graphics | Post Anti-Aliasing (FXAA), Sharpening, Bloom, Debanding, Vignette, Lens Flare, Chromatic Aberration, Film Grain, CRT Effect | effects on the finished picture | kit test: each changes a test picture | not tried |
| Graphics | Picture Look, Brightness, Contrast, Saturation, Gamma, Warmth | colors of the finished picture | kit test (all but Warmth): each changes a test picture | not tried |
| Graphics | Remaster Preset, Original Look | Remaster: Sharpening, Bloom, Debanding Low, the other effects off, 8x filtering, 4x MSAA, smooth edges. Original Look: every effect off | | not tried |
| Sound | Master Volume, Mute | the loudness of the whole game | | not tried |
| Sound | Mute in Background | no sound while another app is in front | kit test (rows) | not tried |
| Controls | Test controller and keys | shows what the game receives | | not tried |
| Controls | Pad and key rows, Reset Controls | move every pad control, the stick swap and the game's keys; saved in `controls.ini` | a changed `controls.ini` is the same after three starts; the effect in a race is not looked at | partial |
| Controls | Vibration | rumble from the game's DirectInput force feedback | on: about 400 changes in a race of 75 s (`NFSPC_RUMBLE_TRACE`), felt with a PS4 controller over Bluetooth. Off: not tried by hand | partial |
| Controls | Stick Dead Zone, Trigger Dead Zone | the part of the way that does nothing | kit test (rows) | not tried |
| Other | Skip Logo Movies | from the next start the two intro movies are not opened | log: both movies not opened | proven |
| Other | Game files, Saves, Logs, About, All settings | open folders, show the credits, reset | | not tried |

All rows of `settings.ini`: 28 changed values of 0.1.2 are kept after two starts.

The Frame Rate row is not in this game: a race draws 64 pictures a second or more (61 to 116 in a race at 4x), while the cars and camera move 32
times a second ([log](PORTING-nfs4.md), section 9). A saved `race_fps` is ignored.

## Resolution Scale

Base size at 1x: 640 x 480 (4:3), 768 x 480 (16:10), 854 x 480 (16:9). The menus and movies are 4:3. The game's own Screen Size is held at 640 x 480
([log](PORTING-nfs4.md), section 3). Speed at 4x: [log](PORTING-nfs4.md), section 9.

| Scale | 4:3 | 16:10 | 16:9 |
|---|---|---|---|
| 1x | 640 x 480 | 768 x 480 | 854 x 480 |
| 2x | 1280 x 960 | 1536 x 960 | 1708 x 960 |
| 3x | 1920 x 1440 | 2304 x 1440 | 2560 x 1440 |
| 4x | 2560 x 1920 | 3072 x 1920 | 3414 x 1920 |

`settings.ini` keys (each with the prefix `NFSPC_`): `FULLSCREEN`, `ASPECT`, `FILTER`, `VSYNC`, `FPS_COUNTER`, `FPS_CORNER`, `FPS_SIZE`, `PICTURE_SCALE`, `ANISOTROPIC`, `MSAA`,
`CUTOUT_EDGES`, `FXAA`, `SHARPEN`, `BLOOM`, `DEBANDING`, `VIGNETTE`, `LENS_FLARE`, `CHROMATIC_ABERRATION`, `FILM_GRAIN`, `CRT`, `COLOR`,
`BRIGHTNESS`, `CONTRAST`, `SATURATION`, `GAMMA`, `WARMTH`, `VOLUME`, `MUTE`, `MUTE_BACKGROUND`, `RUMBLE`, `DEAD_ZONE`, `TRIGGER_DEAD_ZONE`,
`SKIP_INTRO` (read at the next start). Not verified: the rows on a display other than the built-in one.

## The game's own Advanced Graphics rows

What Fog, Z Buffer, Triple Buffer, Headlights and Perspective do, and that Triple Buffer is kept off: [log](PORTING-nfs4.md), section 7.
