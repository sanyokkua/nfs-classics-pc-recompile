# Settings audit (NFS III Hot Pursuit, Windows build)

One row per row of the settings menu. A change must be seen (a frame, a log line, a measurement) to count. The audits of the other
games: [settings-audit-nfs1.md](settings-audit-nfs1.md) (NFS SE), [settings-audit-nfs2.md](settings-audit-nfs2.md).

| Status | Meaning |
|---|---|
| proven | seen in this game on the shared menu and Metal |
| not measured | the row's effect in this game is known, but it is not measured on 0.2.0 |
| shared test | proven only by the shared code's tests (`engine/pc/tests/host_test.mm`), not tried in this game |
| not tried | no proof |

Method: the scripted race (Corvette, Hometown, `NFSPC_KEYS` with `R<seconds>` entries), `NFSPC_TEST_FREEZE=<step>` to hold one
race picture, `NFSPC_TEST_SET=@<s>:<key>=<value>` to change a row as the menu does, `NFSPC_OVERLAY_SHOT` or `NFSPC_SHOT` for
pictures. Compare rows inside one run: between two runs the opponents' places differ, the player's car does not
([how a race runs](PORTING-nfs3.md#how-a-race-runs)).

| Section | Row | What it does in this game | Proof | Status |
|---|---|---|---|---|
| Graphics | Display mode | window or full screen | a full-screen race measured at 3x 16:10 | proven |
| Graphics | Picture in the window | Keep Shape, Stretch, Integer Scale; differ only when the window has another shape than the picture | Stretch and Integer Scale change the full-screen picture | not measured |
| Graphics | Scaling Filter | nearest, bilinear, sharp bilinear | full screen: each gives another picture; at exactly 2x nearest and sharp are equal | not measured |
| Graphics | VSync | waits for the screen or not | log of the presentation mode | not measured |
| Graphics | Show FPS, FPS Corner, FPS Size | pictures a second and the slowest picture in ms; corner and size show only while it is on | an installed copy's menu: top left, Medium; corners and sizes in NFS II SE | proven |
| Graphics | Resolution Scale (default 3x) | the game drawn at 1-4 x 640 x 480 | 2x leaves the race steps as in 0.1.2; 3x in a full-screen race; 1x against 4x: stepped fence and road lines against smooth edges | proven (1x to 3x); 4x not measured |
| Graphics | Aspect Ratio (default 16:9) | the game's own Wide Screen flag plus the width: 4:3, 16:10 or 16:9 in races (Hor+) | 16:9, and 16:10 from a save, leave the race steps as in 0.1.2 | proven; switching it during a race from either menu: not measured |
| Graphics | Fast Loading (default On) | the menu music's fade before loading is 8 audio ticks instead of 100 | RACE to race clock 1.58 s -> 0.70 s, car log the same ([loading](PORTING-nfs3.md#loading)) | proven for the game's code |
| Graphics | Anisotropic Filtering | sharper road far ahead | same-frame shots: slightly sharper | not measured |
| Graphics | Anti-Aliasing (MSAA) | Off, 2x, 4x | same-frame shots: smoother polygon edges and, with Smooth, tree outlines | not measured |
| Graphics | Cut-out Edges | Original or Smooth | same-frame shots: thinner, less stepped tree and fence outlines | not measured |
| Graphics | Post Anti-Aliasing (FXAA) | edge smoothing | changes edges only | not measured |
| Graphics | Sharpening | unsharp mask | slightly crisper fences; brightness unchanged | not measured |
| Graphics | Bloom | glow around bright parts | a brighter sky at High; no visible change at Low on a daylight track | not measured |
| Graphics | Picture Look | Original, Vivid, Warm, Cool, Cinematic | each changes the colours | not measured |
| Graphics | Brightness, Contrast, Saturation, Gamma | -3..3 | each changes the picture at +3 | not measured |
| Graphics | Warmth | -3..3 | the drawing test | shared test |
| Graphics | Vignette | darker corners | lower mean brightness | not measured |
| Graphics | Debanding | dither on flat gradients | small change in the sky gradient | not measured |
| Graphics | Lens Flare | flare from bright parts | High hazes the lower half on a daylight track; Low is the sensible daytime value | not measured |
| Graphics | Chromatic Aberration | colour fringes towards the edges | seen at High | not measured |
| Graphics | Film Grain | noise | seen at High | not measured |
| Graphics | CRT Effect | Off, Scanlines, CRT | both change the picture and darken it | not measured |
| Graphics | Remaster Preset, Original Look | a set of safe rows, or every effect off | shot grids day and night ([remaster-runtime.md](remaster-runtime.md)) | not measured |
| Sound | Master Volume | scales the sound | a race's RMS 5,120 at 100 %, 2,539 at 50 % (`NFSPC_WAV_OUT` records after the volume) | not measured |
| Sound | Mute | silence | RMS 0 for a whole run | not measured |
| Sound | Mute in Background | silence while another app is in front | the rows test | shared test |
| Controls | the controls list, pad rows, key rows, Reset Controls | the pad layout of [Controls](PORTING-nfs3.md#controls); remapping, saved in `controls.ini` | a 0.1.2 `controls.ini` with swaps is applied the same; a scripted-pad race drives | proven for the layout and saved swaps; changing them in the menu: not measured |
| Controls | Vibration (default On) | rumble from the game's DirectInput force feedback | `NFSPC_RUMBLE_TRACE`: requests in a race, marked Off with the row off; felt on a PS4 controller over Bluetooth | not measured |
| Controls | Stick Dead Zone, Trigger Dead Zone | ignore the first part of the way | the rows test | shared test |
| Controls | Test controller and keys | shows what the game receives | - | not tried |
| Other | Skip Logo Movies | from the next start `TITLEAV.MAD` is not opened | main menu at 7 s | not measured; a race afterwards not tried |
| Other | Game files, Saves, Logs, About, All settings | the menu's own rows | - | not tried |

Notes:

- Effect rows are Off by default. Recommended for this game: FXAA on and Sharpening Low. Sharpening High with Bloom High and Vivid
  washes the daylight sky into haze (not measured on 0.2.0).
- settings.ini keys (each with the prefix `NFSPC_`): `FULLSCREEN`, `ASPECT`, `FILTER`, `VSYNC`, `FPS_COUNTER`, `FPS_CORNER`,
  `FPS_SIZE`, `PICTURE_SCALE`, `FAST_LOADING`, `ANISOTROPIC`, `MSAA`, `CUTOUT_EDGES`, `FXAA`, `SHARPEN`, `BLOOM`, `DEBANDING`,
  `VIGNETTE`, `LENS_FLARE`, `CHROMATIC_ABERRATION`, `FILM_GRAIN`, `CRT`, `COLOR`, `BRIGHTNESS`, `CONTRAST`, `SATURATION`,
  `GAMMA`, `WARMTH`, `VOLUME`, `MUTE`, `MUTE_BACKGROUND`, `RUMBLE`, `DEAD_ZONE`, `TRIGGER_DEAD_ZONE`, `SKIP_INTRO`.
- The Aspect Ratio row has no settings.ini key: the flag is in the game's `config.dat`, the width in `wide_shape.ini` (`16:10` or
  `16:9`) in the save folder.
- Not verified: the rows on a display other than the built-in one.

## The game's own Graphics menu

- **Screen Size** shows only `640 x 480 x 16 (z)`, in both builds. The port leaves the larger modes out
  ([why](PORTING-nfs3.md#resolution)). The Resolution Scale row draws the game larger instead.
- **Advanced: Z Buffer, Headlights** are selectable at 640 x 480 (z). The game greys Z Buffer when the picked mode has no z flag,
  and Headlights (projected texture) unless the renderer allows it and Z Buffer is on.
- **Advanced: Perspective, Track Lighting and Alpha Intensity** stay greyed. The game decides this by renderer, not by a caps
  query: the renderer index (0x7a3a54, from the driver name; Voodoo 2 = 4) gives a bit (0x7a3a58 = 1 << index = 0x10);
  Perspective and Track Lighting need bit 1 or 2 (the software renderers), Alpha Intensity needs bit 6 (Direct3D). A real Voodoo 2
  greys them the same way. Forcing them would run code paths of other renderers; not done. Values in a race: 0x7a3a58 = 0x10,
  0x7a3a68 = 1, Z Buffer 0x6fbc34 = 1, Headlights 0x6fbc3c = 1.
