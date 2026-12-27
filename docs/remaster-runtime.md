# What the shared runtime adds to every game

The runtime (`engine/pc/`) gives the games control remapping, safe handling of a controller that goes away, vibration, extra Glide rows, picture
effects with two presets, an FPS counter and skipping of the logo movies. What each game adds itself is in its own notes. The proofs come from
scripted races with a throwaway `HOME` on an Apple M1 Pro with macOS 27.

## Control remapping

- Every controller button, both triggers and a swap of the sticks; every key the games use. Rows swap: the control a row takes gives its old one back.
  So the layout is always a permutation, and no action is lost.
- The layout is in `controls.ini` in the player folder: `pad.<control>=<controller control>`, `sticks=swapped`, `key.0x<vk>=0x<vk>`, one a line. Without
  the file the default layout is used. **Reset Controls** puts it back.
- The remapping happens below the game. The game's own controls menu still assigns actions as before. A remapped key is also moved in the menus.
- `NFSPC_CONTROLS="pad.rt=a,key.0x57=0x26"` sets a layout for one run; the log names each change.

Proof with `NFSPC_INPUT_LOG=1`, which logs the input the game receives by race time: W as Up gives the same input as Up, A as gas gives the same as the
right trigger, in NFS SE, II SE, III and High Stakes. Without the map W reaches the game as W. Porsche Unleashed uses the same code; it was not compared this way.

Car positions are no proof for this without the lockstep test: the games sample the controls on a clock of their own, so two runs of one program drift apart after the
first steering.

## A controller that goes away

Once a controller was seen, a missing one reads as a controller at rest. The game never sees it vanish, and it works again when it comes back.
`NFSPC_PAD="R16:unplug:1;R18:unplug:0"` does it in a test. The input a game receives is then the same as from a controller at rest for these two seconds (NFS SE,
II SE, III, High Stakes).

## Vibration

DirectInput force feedback becomes vibration (`engine/pc/win32/dinput.c`): constant force, ramp and slow periodic effects drive the low motor, fast periodic ones
the high motor. Springs and dampers play nothing. **Vibration** Off (`NFSPC_RUMBLE=0`) sends nothing to the controller; `NFSPC_FF=0` hides force feedback
from the game; `NFSPC_RUMBLE_TRACE=1` logs each change.

| Game | In a race of 75 seconds |
|---|---|
| NFS SE | nothing: its force feedback needs `iforce.dll`, which the runtime does not load |
| NFS II SE | one hit, full low motor for 201 ms |
| NFS III | about 210 changes: weak (0.09) most of the race, 0.4 to 1.0 on bumps and hits |
| High Stakes | about 400 changes, the same pattern |

The trace shows what is sent to the controller, not what its motors do.

## Glide rows (not NFS SE)

`glide_add_rows()` adds them; they need the Metal renderer.

- **Anisotropic Filtering** (`NFSPC_ANISOTROPIC`): Off, 2x to 16x.
- **Anti-Aliasing (MSAA)** (`NFSPC_MSAA`): Off, 2x, 4x.
- **Cut-out Edges** (`NFSPC_CUTOUT_EDGES`): Original or Smooth. The games cut trees and fences out with the alpha test on textures with 1 bit of alpha, II SE also with
  the chroma key. Smooth tests a filtered edge instead of one texel: for the chroma key each of the four bilinear texels, for alpha the way from a hole's alpha to a full texel's, cut
  at one half, so half transparent surfaces stay. With MSAA the
  result becomes sample coverage, so the edge itself is anti-aliased.

The rows change the drawing, not the game. A Glide setting is drawn by a pipeline made before the menu when it is in the game's `glide_settings.h`; any other is drawn right by the
general function, which costs about four times as much for each pixel and is named in the log.

## Effects and presets

Each effect was looked at in its strongest step on a day track and on a night track for stripes, unreadable texts, lost shadows and washed-out colors. What follows from it:

- Lens Flare is weaker the more of the picture is bright. Otherwise a bright sky turns into a grey haze.
- The Cinematic look keeps the shadows as dark as Original.
- Brightness and Contrast keep black black and white white.
- Vignette stays weak enough for the texts in the corners.
- Gamma -3, Brightness -3 and the CRT effect darken the picture; that is what they are for.

**Remaster Preset** sets Sharpening, Bloom and Debanding to Low, Picture Look to Original and the other effects off; where the game has the Glide rows also
Anisotropic Filtering 8x, MSAA 4x and Cut-out Edges Smooth. **Original Look** turns all of them off and puts the color rows to 0.

## FPS counter

Two numbers in a corner of the picture: the game's new pictures each second, and the slowest of that second in milliseconds
(`overlay/core/fps_meter.h`). **FPS Corner** and **FPS Size** place them. A game that shows nothing new for more than a second has the rate 0.

## Skip Logo Movies

Off by default; it takes effect at the next start (`NFSPC_SKIP_INTRO=1`). A game names its files with `win32_skip_intro_movies()`. Opening one of them for reading
then fails with "file not found", and the game goes on.

| Game | Movies | How |
|---|---|---|
| NFS SE | cannot be skipped | the game needs `TITLE.TGV`, and stops without `EA.TGV` ("OPEN FAILED") |
| NFS II SE | `titleav.dct` | its own hook on the movie player (0x422830), because the game stops when the file is missing. The other known `nfs2sea.exe` has no intro |
| NFS III | `TITLEAV.MAD` | file not found |
| High Stakes | `EATUMBLE.MAD`, `NFSTITLE.MAD` | file not found |
| Porsche Unleashed | `earts-av.mad`, `inPC-av.mad` | file not found |

## Not verified

- High Stakes at night with each effect: which byte of its settings file chooses the night is not known.
- The games' own controls menus, changed while a layout of the settings menu is in place.
