# Troubleshooting

## Installing

| Problem | What to do |
|---|---|
| macOS says the installer cannot be opened | Allow it once: see [macOS blocks the installer](#macos-blocks-the-installer) |
| macOS says the file is damaged | Delete it and download it again from [Releases](https://github.com/sanyokkua/nfs-classics-pc-recompile/releases/latest) |
| Command Line Tools are missing | Open Terminal, type `xcode-select --install`, wait until it finishes, press **Try again** in the installer |
| The installer refuses your copy | It must be a supported version: see "Supported discs" in the notes of the game ([list](README.md#for-developers-and-ai-agents)) |
| Not enough disk space | Free the amount the installer asks for. Part of it is needed only while installing |
| The installation stops with an error | Try once more. If it stops again, report it with the installer's log (below) |

### macOS blocks the installer

The installer is not checked by Apple, so macOS blocks it the first time. Do this only with a file from this project's
[Releases](https://github.com/sanyokkua/nfs-classics-pc-recompile/releases/latest) page. The pictures are examples: your installer has another name.

1. Open the installer once and close the message with **Done**.
2. Open **System Settings > Privacy & Security** and scroll down to **Security**. Click **Open Anyway** next to the installer's name.

   <img src="screenshots/macos/1-privacy-and-security.webp" width="480" alt="The Security section of Privacy & Security, with Open Anyway next to the blocked installer">

3. macOS asks once more. Click **Open Anyway**.

   <img src="screenshots/macos/2-open-anyway.webp" width="260" alt="macOS asks whether to open the installer, with the buttons Open Anyway and Done">

4. Confirm with Touch ID or your Mac password. The installer opens, and macOS does not ask for this copy again.

   <img src="screenshots/macos/3-touch-id-or-password.webp" width="260" alt="macOS asks for Touch ID or an administrator's password">

You do not need to change **Allow applications from**.

## Playing

| Problem | What to do |
|---|---|
| The game runs slowly | Lower **Resolution Scale**. In NFS SE lower **Race Resolution**, and set **Race Drawing** to GPU |
| The controller does nothing | Check it in the settings menu: **Controls > Test controller and keys** |
| The settings menu does not open with F1 | On a MacBook press **fn+F1**, or use **Cmd+,** |
| A setting made things worse | **Other > All settings > Reset to default** |

## Known issues

| What you see | When | What to do |
|---|---|---|
| Esc, **B** or **Start** does not pause | NFS SE: in the first 3 seconds after the pause menu (as on the PC), or on a very busy Mac | press again |
| The intro movies cannot be skipped | NFS SE, at the start | wait until they end |
| Changes in the game's own options are lost | NFS SE, after **Cmd+Q** | leave the options, or quit with the game's **Exit** |
| The movement is uneven | NFS SE with 60 or 120 fps | use **Original** |
| The speed falls for a few seconds | High Stakes at 4x, when many transparent surfaces cover the screen | lower **Resolution Scale** |
| The game stops responding at the finish line | NFS SE up to 0.2.0: City, Coastal and Alpine | fixed in the next version; until then quit and start the game again |
| Orange streaks over the sky for a short moment | NFS SE: seen once after a camera change, at 4x 16:10; cause unknown | nothing to do |
| The strip right of the map looks stretched | NFS SE: in the cockpit at 16:9 and 16:10 | use 4:3, or another view |

**Not tested** in this version: most tracks and cars, two controllers at once and a tournament to its end. The speed
was measured in one race of each game.

## Logs and reports

1. Write down what you did, what you expected and what happened.
2. Open the logs: settings menu, **Other > Logs**. The game's log is the newest file. The installer writes a file named
   `install-` with the date and time.
3. Open an [issue](https://github.com/sanyokkua/nfs-classics-pc-recompile/issues) with the game, the port's version, your Mac, the macOS version, a
   screenshot and the log.

Read the log before you attach it: it can contain folder names of your Mac. Never attach game files.
