# Changelog

What changed in each version, newest first. Installed an earlier version? Open the new installer and choose **Rebuild**; your saves and settings stay.

## 0.2.1 (2026-12-30)

A small update that fixes The Need for Speed SE: races on the open roads now end as they should. The other four games are unchanged.

### The Need for Speed SE

- **Game.** Fixed: the game stopped responding at the finish line of City, Coastal and Alpine, before the results.

## 0.2.0 (2026-12-27)

All five games have a new renderer, a new settings menu and a new installer. The update also fixes wrong or missing graphics in II SE, High Stakes and Porsche Unleashed, and pausing in The Need for Speed SE is more reliable. The **Frame Rate** setting is removed in II SE, III, High Stakes and Porsche Unleashed.

### All games

- **Graphics.** Changed: the games draw with Metal. Vulkan and MoltenVK are removed.
- **Settings.** New: a new settings menu. Your settings from 0.1.x are taken over.
- **Settings.** New: **Warmth**, **Mute in Background**, **Stick Dead Zone** and **Trigger Dead Zone**.
- **Settings.** Improved: **Show FPS** also shows the slowest picture of each second, in milliseconds. **FPS Corner** and **FPS Size** place the numbers.
- **Settings.** Changed: **Color Style** is now **Picture Look**, and **Resolution** is **Resolution Scale**.
- **Installer.** New: a new installer. It can take missing movies and music from a disc image inside the folder you choose.
- **Technical.** Changed: the translator, the Windows layer, the settings menu and the installer come from the porting kit's shared code.
- **Technical.** Changed: the project is now under the MIT license. Versions 0.1.0 to 0.1.2 stay under GPL-3.0-or-later.

### The Need for Speed SE

- **Controls.** Improved: far fewer presses of Esc, B and Start are lost when you pause a race or leave the pause menu.

### Need for Speed II SE

- **Graphics.** Fixed: texts of the pause menu and tire smoke were missing with **Cut-out Edges** on **Smooth**.
- **Settings.** Removed: **Frame Rate** with 60 and 120 fps. The game already draws more than 60 pictures a second by itself.

### Need for Speed III: Hot Pursuit

- **Settings.** Removed: **Frame Rate** with 60 and 120 fps. The game already draws more than 60 pictures a second by itself.

### Need for Speed: High Stakes

- **Graphics.** Fixed: new players got the lowest graphics details. They now get high details. Low settings from 0.1.x that you never changed are raised once.
- **Graphics.** Fixed: the tint of car windows was missing with **Cut-out Edges** on **Smooth**.
- **Performance.** Improved: the game draws faster at 4x.
- **Settings.** Removed: **Frame Rate** with 60 and 120 fps. The game already draws more than 60 pictures a second by itself; the cars and the camera move 32 times a second, as in the original.

### Need for Speed: Porsche Unleashed

- **Graphics.** Fixed: new players got the lowest graphics details. They now get high details. Low settings from 0.1.x that you never changed are raised once.
- **Performance.** Improved: the game draws faster at 4x.
- **Settings.** Removed: **Frame Rate** with 60 and 120 fps. The game already draws more than 60 pictures a second by itself.

### Before you update

- **Frame Rate** is gone in II SE, III, High Stakes and Porsche Unleashed. A saved 60 or 120 fps is ignored.

## 0.1.2 (2026-12-10)

Porsche Unleashed fixes. Installed 0.1.1? Open the new installer and choose
Rebuild; your saves and settings stay.

- **Porsche Unleashed, race start:** races start again at 1600 x 1200 and other screen sizes wider than 1024 (the app
  quit as the race began).
- **Porsche Unleashed, sound:** no more echo, and no sound repeating in a loop (menu clicks, race loading, the pause
  menu). The game restarts its sound and leaves its old sound buffer behind; the port kept playing it. It now stops it,
  as Windows does. The port also keeps further ahead of the game's own sound writes.
- **Porsche Unleashed, intro movies:** the pictures come evenly (15 a second) and the sound no longer crackles.
- **Porsche Unleashed, gamepad:** the menus and a race's pause menu are worked with the pad (left stick or d-pad moves
  the pointer, A clicks). In races the pad works without setting it up: with a pad connected, a player still on the
  keyboard is switched to the pad once (as Options > Controllers: Gamepad, then reset defaults). A player set back to
  the keyboard in the game's Options is never switched again.
- **Every game:** sound goes to the Mac in smaller pieces (5.8 ms instead of 23 ms), and games drawn through Glide let
  their other threads run while they wait for the graphics card. NFS SE, NFS II SE, NFS III and High Stakes were
  checked: menus, intro movies and races run as before.
- **High Stakes tip:** like NFS III, its View Distance defaults to Far; Options > Graphics > View Distance Full keeps
  full detail further ahead.

## 0.1.1 (2026-12-09)

- NFS SE, Race aspect 16:9 and 16:10:
  - the start lights are 5 equal boxes over the whole width (before: 6 boxes of uneven width, cut at the right);
  - in the cockpit, the steering wheel keeps its shape in every car (before: the right part of the Diablo's and the
    Viper's wheel was smeared next to the map). The map now stays next to the wheel instead of at the right edge.
  4:3 looks as before.
- NFS SE, Race resolution 2x to 4x (every aspect): buildings and other scenery at the right of the picture no longer
  vanish too early. Installed 0.1.0? Open the new installer and choose Rebuild; your saves and settings stay.
- **NFS III, 16:9 and 16:10:** the map's route is drawn inside the map again (it sat to the left of the map box), the
  in-car dashboard reaches both edges of the screen (the road showed at its right end, with a thin vertical line), and
  the tachometer and speedometer needles are on their dials again (they were missing or drawn below the steering wheel).
  The cockpit is stretched to the screen's width; the top panels, mirror and standings stay in the 4:3 middle as before.
- **NFS III, far scenery changing shape (pop-in):** not a port bug. It is the game's View Distance (Options > Graphics >
  Advanced): at Far, the CD's choice for a fast PC, the track ahead switches to less detailed shapes from 110 units
  away. Pick Full to keep full detail up to the drawing distance (the Modern Patch's default). Not made the default:
  its cost could not be measured cleanly yet.

## 0.1.0 (2026-12-09)

First public release. All five games (The Need for Speed SE, Need for Speed II SE, Need for Speed III Hot Pursuit, Need
for Speed: High Stakes, Need for Speed Porsche Unleashed) are playable at the Original frame rate, built on your Mac from
your own copy. Everything listed under "Development builds" below was part of the test builds before this release.

- 60 and 120 fps are experimental in every game (pacing can be uneven, pictures can be dropped); Original is the tested
  mode. The in-game labels say "(experimental)".
- The installer takes only the versions it lists and refuses others. High Stakes is
  built from VEG's Modern Patch (`nfs4.exe`), Porsche Unleashed from the 3.5 `Porsche.exe`. The Porsche
  Unleashed disc image can still add the movies, music and Chronicle pictures to an installed game.
- Known: NFS SE hung once and draws the steering wheel wrong in some cars (probably the Lamborghini Diablo
  and the Dodge Viper). Porsche Unleashed stutters (picture and sound). See "Known issues" in the README.

### Before 0.1.0: development builds (2026-12-06 to 2026-12-09)

- **Every game's name now ends in "(PC)"** (2026-12-09), for example "Need for Speed Porsche Unleashed (PC)": the
  app, its window and its folder in `~/Library/Application Support/`. The PS1 ports of the same games get their own
  apps and folders (before, PC and PS1 Porsche Unleashed replaced each other's app and mixed their files). Installed an
  earlier version? Open the new installer and install the game again: on its first start the new app copies
  save/ and player/ (settings) from the old folder when that folder holds this PC game. The old app and folder
  stay until you delete them.
- Need for Speed: Porsche Unleashed (PC, 2000) added (2026-12-09): from an installed game with EA's 3.5 patch (its
  `Porsche.exe`). Resolution 1-4x, 16:9 and 16:10 races (more road to the sides, the dashboard stays 4:3), the effects
  and the settings menu, a controller once Gamepad is picked in the game's Options > Controllers (RT gas, LT brake).
  The menus are worked with the mouse. Race frame rate 60/120 as a test feature, off by default (the cars and the
  camera drawn between the game's 32 steps a second; the pause menu works at every rate).
- Porsche Unleashed from a game folder (2026-12-09): the folder may hold the game in a folder inside it (`Game Files`).
  An installed game leaves its movies, music and Porsche Chronicle pictures on the CD; the installer now says which are
  missing and asks for the disc image too, and takes only those files from it. Without the disc the game plays: no
  intro movies, no music, empty Chronicle pictures.
- Porsche Unleashed (PC, 2026-12-09): any other `Porsche.exe` is refused with a message. The car simulation is the same from run to run: a bit-exact test passed 5 of 5 pairs of scripted
  races (a test for the port's makers, nothing to see in the game).
- The DMG's read-me lists Porsche Unleashed, so all five games (2026-12-09).
- High Stakes: in 16:9 and 16:10 the menus and movies are whole again (their right part was black).
- Installer and DMG for The Need for Speed SE (PC): choose a disc image (`.iso`, `.cue`, `.bin`) or an installed game folder with
  `NFS_WIN.EXE`; the installer checks it by SHA-1, translates and compiles the game on your Mac and puts the app in Applications.
  A folder with only the DOS build is refused with a message.
- Need for Speed II SE (PC, the 3Dfx build `NFS2SEA.EXE`) and Need for Speed III Hot Pursuit (PC, `NFS3.EXE`) added to the
  same installer (2026-12-07): resolution 1-4x, 16:9 races, 60/120 fps for NFS SE and NFS II SE, the effects and the
  settings menu, a controller from the first run.
- Need for Speed: High Stakes (PC, 1999) added to the same installer (2026-12-08): resolution 1-4x drawn on the GPU, the game's own Wide Screen option
  gives 16:9 races (no letterbox, more road to the sides), the effects and the settings menu, a controller from the
  first run (RT gas, LT brake). From a game folder with VEG's Modern Patch (`nfs4.exe`).
- Need for Speed II SE also from a game folder with another known build of `nfs2sea.exe` (no intro movie), and Need for Speed III
  from a game folder with VEG's Modern Patch (`nfs3.exe`): the same port, at 640 x 480 drawn at 1-4x, with the patch's
  top detail (sky and clouds). The patch's own resolution menu has no effect. If the installer refuses a copy, its
  message now lists every executable it takes (2026-12-08).
- High Stakes (2026-12-08): Aspect 16:10 next to 16:9 (the game's Wide Screen option keeps the shape
  last picked); split-screen races are widened too; Race frame rate 60/120 as a test feature, off by default.
- Need for Speed II SE (2026-12-08): 60 and 120 fps rebuilt: the cars and the camera are drawn between
  the game's last two moves, so the camera no longer jumps (Mediterraneo's bridge). Original is the default again until
  this is fully checked; your saved choice stays. The pause screen no longer spins too fast on a 120 Hz screen (it is
  held to 60 pictures a second, as on the original hardware). Missing hills far away come from the game's View
  Distance (F3): set it to Far.
- Installing another copy of a game you already have (a patched build over the CD one, or the other way round)
  replaces the installed game only when the new build succeeds; a failed build leaves the installed game and app as
  they were (2026-12-08).
- High Stakes (2026-12-09): Race frame rate 60/120 reworked: no more cars vanishing or out of line for a
  picture, the camera blended too; still off by default. The game's Screen Size (Modern Patch) stays at 640 x 480 (a
  larger one drew the race smaller, 4:3): use the Resolution row. Turning on the game's Triple Buffer no longer makes
  the game quit.
- Need for Speed SE (2026-12-09): at 60 and 120 fps the car no longer vanishes or jumps for a picture:
  the pictures between the game's steps now move the cars and the camera smoothly (and show the game's own picture
  at camera cuts). In the cockpit at 16:9 and 16:10 the steering wheel is round again (its right side was stretched).
- Need for Speed III (2026-12-09): no more light-blue side bars in 16:9 races and the pause menu's
  Graphics page. They came when the game's own Screen Size was set above 640 x 480; that list now holds only
  640 x 480 (the Resolution row sets the real size). 60/120 fps: the camera and the cars now move together between
  steps (the car no longer jumps or vanishes in the in-between pictures); camera changes show the game's own picture;
  pausing a race at 60/120 fps shows the pause menu again and Esc resumes (the picture used to freeze).
- High Stakes (2026-12-09): the pause menu shows again with Race frame rate 60/120.
