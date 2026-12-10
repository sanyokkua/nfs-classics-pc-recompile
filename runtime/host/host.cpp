// SPDX-License-Identifier: GPL-3.0-or-later
// host.cpp -- the macOS host for the PC runtime (host.h): an SDL3 window on the main thread (events, keyboard, mouse,
// gamepad, the settings overlay, the Vulkan presenter of host_vk.cpp), SDL3 audio, and the game on its own thread.
// The presenter, the overlay rows and the player folder come from nfs-classics-ps1-recompile (same authors,
// GPL-3.0-or-later); keyboard, mouse and pad as Win32 input are this runtime's own.
//
// Environment (test hooks; settings variables override settings.ini for that run):
//   NFSPC_HEADLESS=1      no window, no GPU, no settings.ini: frames counted, shots written from the last frame
//   NFSPC_SECONDS=n       quit after n seconds (F<n>: after n presented frames)
//   NFSPC_SHOT=file.ppm   with NFSPC_SHOT_AT=s1,s2,...: the game's last frame (at its own size) at those times; with
//                         several times a "%d" in the name is replaced by the shot number; F<n> instead of a time:
//                         when the game has presented n frames (follows the game's pace on a busy machine);
//                         NFSPC_SHOT_RANGE=a-b: every frame from the a-th to the b-th presented, as it is presented
//   NFSPC_KEYS="t:vk:down;..."   (t:m:x:y:button:down moves the mouse to the game's pixel x, y; button -1: move only,
//                         0 left, 1 right) scripted keys: at t seconds press (1) or release (0) Win32 virtual key vk; F<n> instead
//                         of t: when the game has presented n frames (follows the game's pace on a busy machine; a
//                         loading screen presents none); R<t>: race seconds (host_test_race_time)
//   NFSPC_PAD="t:name:value;..." a virtual pad (see parse_pad)
//   NFSPC_WAV=file.wav    every sample the mixer gives (before the volume, so a muted run records it) is written there
//   NFSPC_OVERLAY_SCRIPT, NFSPC_OVERLAY_SHOT   the overlay's test script and shots of the window (overlay_core.cpp)
//   NFSPC_TEST_SET="frame:key=value,...;+ms:key=value;@s:key=value;..."   changes settings rows (settings.ini keys and
//                         values) at those game frames, ms after the previous entry, or s seconds after the start, as
//                         the overlay does (not saved); action=<label> runs an action row (Remaster Preset)
//   NFSPC_FPS_LOG=1 (the game's frames per second in the log, twice a second)
//   NFSPC_INPUT_LOG=1     every key and pad change the game receives (after the Controls map), with the race time
//   NFSPC_WINDOW_SIZE=WxH (points), NFSPC_LOG_STDERR=1 (never redirect the log), NFSPC_VULKAN_LIB=<libMoltenVK path>
//   Settings: NFSPC_FULLSCREEN 0|1, NFSPC_ASPECT 4:3|stretch|integer, NFSPC_FILTER nearest|bilinear|sharp,
//   NFSPC_VSYNC 0|1, NFSPC_FPS_COUNTER 0|1, NFSPC_FXAA 0|1, NFSPC_SHARPEN/BLOOM/VIGNETTE/DEBAND/LENS_FLARE/CHROMATIC/
//   FILM_GRAIN 0..3, NFSPC_COLOR original|vivid|warm|cool|cinematic, NFSPC_BRIGHTNESS/CONTRAST/SATURATION/GAMMA -3..3,
//   NFSPC_CRT 0|1|2, NFSPC_VOLUME 0..100, NFSPC_MUTE 0|1.
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <dirent.h>
#include <pwd.h>
#include <strings.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <SDL3/SDL.h>

#include "host.h"
#include "host_vk.h"
#include "overlay.h"

extern char **environ;

namespace
{
    // ------------------------------------------------------------ settings state (main thread; volume: audio thread)
    std::atomic<int> s_aspect{ 0 }, s_filter{ 1 }, s_crt{ 0 }, s_sharpen{ 0 }, s_bloom{ 0 }, s_color{ 0 }, s_vsync{ 1 };
    std::atomic<int> s_fps{ 0 }, s_volume{ 100 }, s_mute{ 0 }, s_rumble{ 1 };
    float g_fps_fx = 0.5f, g_fps_fy = 1.0f;      // host_set_fps_spot
    std::atomic<int> s_fxaa{ 0 }, s_bright{ 3 }, s_contrast{ 3 }, s_sat{ 3 }, s_gamma{ 3 }, s_vignette{ 0 };
    std::atomic<int> s_chroma{ 0 }, s_grain{ 0 }, s_deband{ 0 }, s_flare{ 0 };   // Off, Low, Medium, High; grading: 3 = 0

    void EnvSet(const char *k, const char *v, int at_start)
    {
        setenv(k, v, !at_start);        // at start a variable set by hand wins
    }

    const char *const kOffOn[] = { "Off", "On" };
    const char *const k01[] = { "0", "1" };

    const char *const kDisplay[] = { "Window", "Full Screen" };
    void ApplyDisplay(int c, int at_start)
    {
        EnvSet("NFSPC_FULLSCREEN", k01[c], at_start);
        if (!at_start)
            overlay_request(c ? OVERLAY_REQ_FULLSCREEN_ON : OVERLAY_REQ_FULLSCREEN_OFF);
    }
    const char *const kAspect[] = { "Keep Shape", "Stretch", "Integer Scale" };
    const char *const kAspectV[] = { "4:3", "stretch", "integer" };
    void ApplyAspect(int c, int at_start) { EnvSet("NFSPC_ASPECT", kAspectV[c], at_start); s_aspect = c; }
    const char *const kFilter[] = { "Nearest", "Bilinear", "Sharp Bilinear" };
    const char *const kFilterV[] = { "nearest", "bilinear", "sharp" };
    void ApplyFilter(int c, int at_start) { EnvSet("NFSPC_FILTER", kFilterV[c], at_start); s_filter = c; }
    const char *const kLevel[] = { "Off", "Low", "Medium", "High" };
    const char *const kLevelV[] = { "0", "1", "2", "3" };
    void ApplySharpen(int c, int at_start) { EnvSet("NFSPC_SHARPEN", kLevelV[c], at_start); s_sharpen = c; }
    void ApplyBloom(int c, int at_start) { EnvSet("NFSPC_BLOOM", kLevelV[c], at_start); s_bloom = c; }
    const char *const kColor[] = { "Original", "Vivid", "Warm", "Cool", "Cinematic" };
    const char *const kColorV[] = { "original", "vivid", "warm", "cool", "cinematic" };
    void ApplyColor(int c, int at_start) { EnvSet("NFSPC_COLOR", kColorV[c], at_start); s_color = c; }
    void ApplyFxaa(int c, int at_start) { EnvSet("NFSPC_FXAA", k01[c], at_start); s_fxaa = c; }
    const char *const kStep[] = { "-3", "-2", "-1", "0 (Original)", "+1", "+2", "+3" };
    const char *const kStepV[] = { "-3", "-2", "-1", "0", "1", "2", "3" };
    void ApplyBright(int c, int at_start) { EnvSet("NFSPC_BRIGHTNESS", kStepV[c], at_start); s_bright = c; }
    void ApplyContrast(int c, int at_start) { EnvSet("NFSPC_CONTRAST", kStepV[c], at_start); s_contrast = c; }
    void ApplySat(int c, int at_start) { EnvSet("NFSPC_SATURATION", kStepV[c], at_start); s_sat = c; }
    void ApplyGamma(int c, int at_start) { EnvSet("NFSPC_GAMMA", kStepV[c], at_start); s_gamma = c; }
    void ApplyVignette(int c, int at_start) { EnvSet("NFSPC_VIGNETTE", kLevelV[c], at_start); s_vignette = c; }
    void ApplyChroma(int c, int at_start) { EnvSet("NFSPC_CHROMATIC", kLevelV[c], at_start); s_chroma = c; }
    void ApplyGrain(int c, int at_start) { EnvSet("NFSPC_FILM_GRAIN", kLevelV[c], at_start); s_grain = c; }
    void ApplyDeband(int c, int at_start) { EnvSet("NFSPC_DEBAND", kLevelV[c], at_start); s_deband = c; }
    void ApplyFlare(int c, int at_start) { EnvSet("NFSPC_LENS_FLARE", kLevelV[c], at_start); s_flare = c; }
    const char *const kCrt[] = { "Off", "Scanlines", "CRT (scanlines and mask)" };
    const char *const kCrtV[] = { "0", "1", "2" };
    void ApplyCrt(int c, int at_start) { EnvSet("NFSPC_CRT", kCrtV[c], at_start); s_crt = c; }
    void ApplyVsync(int c, int at_start) { EnvSet("NFSPC_VSYNC", k01[c], at_start); s_vsync = c; }
    void ApplyFps(int c, int at_start) { EnvSet("NFSPC_FPS_COUNTER", k01[c], at_start); s_fps = c; }
    const char *const kPct[] = { "0%", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%" };
    const char *const kPctV[] = { "0", "10", "20", "30", "40", "50", "60", "70", "80", "90", "100" };
    void ApplyVolume(int c, int at_start) { EnvSet("NFSPC_VOLUME", kPctV[c], at_start); s_volume = c * 10; }
    void ApplyMute(int c, int at_start) { EnvSet("NFSPC_MUTE", k01[c], at_start); s_mute = c; }

    int EnvChoice(const char *name, const char *const *vals, int n, int def)
    {
        const char *v = getenv(name);
        for (int i = 0; v && i < n; i++)
            if (!strcmp(v, vals[i]))
                return i;
        return def;
    }

    // After overlay_settings_load: the environment is now the truth (settings.ini value, or what was set by hand).
    void StateFromEnv()
    {
        s_aspect = EnvChoice("NFSPC_ASPECT", kAspectV, 3, s_aspect);
        s_filter = EnvChoice("NFSPC_FILTER", kFilterV, 3, s_filter);
        s_sharpen = EnvChoice("NFSPC_SHARPEN", kLevelV, 4, s_sharpen);
        s_bloom = EnvChoice("NFSPC_BLOOM", kLevelV, 4, s_bloom);
        s_color = EnvChoice("NFSPC_COLOR", kColorV, 5, s_color);
        s_fxaa = EnvChoice("NFSPC_FXAA", k01, 2, s_fxaa);
        s_bright = EnvChoice("NFSPC_BRIGHTNESS", kStepV, 7, s_bright);
        s_contrast = EnvChoice("NFSPC_CONTRAST", kStepV, 7, s_contrast);
        s_sat = EnvChoice("NFSPC_SATURATION", kStepV, 7, s_sat);
        s_gamma = EnvChoice("NFSPC_GAMMA", kStepV, 7, s_gamma);
        s_vignette = EnvChoice("NFSPC_VIGNETTE", kLevelV, 4, s_vignette);
        s_chroma = EnvChoice("NFSPC_CHROMATIC", kLevelV, 4, s_chroma);
        s_grain = EnvChoice("NFSPC_FILM_GRAIN", kLevelV, 4, s_grain);
        s_deband = EnvChoice("NFSPC_DEBAND", kLevelV, 4, s_deband);
        s_flare = EnvChoice("NFSPC_LENS_FLARE", kLevelV, 4, s_flare);
        s_crt = EnvChoice("NFSPC_CRT", kCrtV, 3, s_crt);
        s_vsync = EnvChoice("NFSPC_VSYNC", k01, 2, s_vsync);
        s_fps = EnvChoice("NFSPC_FPS_COUNTER", k01, 2, s_fps);
        s_mute = EnvChoice("NFSPC_MUTE", k01, 2, s_mute);
        s_rumble = EnvChoice("NFSPC_RUMBLE", k01, 2, s_rumble);
        if (const char *v = getenv("NFSPC_VOLUME"))
            s_volume = std::max(0, std::min(100, atoi(v)));
    }

    // ------------------------------------------------------------ folders and log
    std::string g_title = "Game";
    std::string g_root, g_player, g_save, g_logs;

    std::string g_migrate_note;             // what MigrateOldFolder did or why not; logged once the log is open

    // The platform of a player folder's game/: 'C' (a PC game: an MZ .exe at the top), 'P' (a PS1 disc image:
    // disc.cue), 'M' (both: PC and PS1 Porsche Unleashed shared one folder before 2026-12-09), 0 (neither).
    char GamePlatform(const std::string &game)
    {
        bool pc = false;
        const bool ps1 = access((game + "/disc.cue").c_str(), F_OK) == 0;
        if (DIR *d = opendir(game.c_str())) {
            while (struct dirent *e = readdir(d)) {
                const char *dot = strrchr(e->d_name, '.');
                if (!dot || strcasecmp(dot, ".exe") != 0)
                    continue;
                if (FILE *f = fopen((game + "/" + e->d_name).c_str(), "rb")) {
                    char mz[2] = {};
                    pc |= fread(mz, 1, 2, f) == 2 && mz[0] == 'M' && mz[1] == 'Z';
                    fclose(f);
                }
            }
            closedir(d);
        }
        return pc && ps1 ? 'M' : pc ? 'C' : ps1 ? 'P' : 0;
    }

    // Since 2026-12-09 a title ends in its platform ("<title> (PC)"). On the first start under the new name (no save/
    // or player/ yet; the installer has already made game/), save/ and player/ are copied, never moved, from the
    // old-name folder, but only when its game/ is this PC game: the PS1 port used the same old name for Porsche
    // Unleashed. Unsure: nothing is copied and the log says why.
    void MigrateOldFolder(const std::string &app, const std::string &title)
    {
        static const std::string suffix = " (PC)";
        if (title.size() <= suffix.size() || title.compare(title.size() - suffix.size(), suffix.size(), suffix) != 0)
            return;
        const std::string root = app + "/" + title, old = app + "/" + title.substr(0, title.size() - suffix.size());
        struct stat st;
        if (stat(old.c_str(), &st) != 0 || !S_ISDIR(st.st_mode))
            return;
        if (stat((root + "/save").c_str(), &st) == 0 || stat((root + "/player").c_str(), &st) == 0)
            return;                                         // not the first start under the new name
        const char p = GamePlatform(old + "/game");
        if (p != 'C') {
            g_migrate_note = "[host] saves and settings not copied from " + old + ": its game/ " +
                             (p == 'M' ? "holds both PC and PS1 files" : p == 'P' ? "is the PS1 game" : "holds no PC game");
            return;
        }
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::create_directories(root, ec);
        std::string done;
        for (const char *sub : { "save", "player" }) {
            if (stat((old + "/" + sub).c_str(), &st) != 0 || !S_ISDIR(st.st_mode))
                continue;
            fs::copy(old + "/" + sub, root + "/" + sub, fs::copy_options::recursive | fs::copy_options::skip_existing, ec);
            done += std::string(done.empty() ? "" : ", ") + sub + (ec ? " (failed: " + ec.message() + ")" : "");
            ec.clear();
        }
        g_migrate_note = "[host] copied " + (done.empty() ? std::string("nothing (no save/ or player/)") : done) +
                         " from " + old + " (the old name; it is left as it was)";
    }

    bool MakeDirs(const char *title)
    {
        const char *home = getenv("HOME");
        if (!home || !*home) {
            struct passwd *pw = getpwuid(getuid());
            home = pw ? pw->pw_dir : nullptr;
        }
        if (!home)
            return false;
        std::string app = std::string(home) + "/Library/Application Support";
        mkdir(home, 0755);                      // a test's throwaway HOME may not exist yet
        mkdir((std::string(home) + "/Library").c_str(), 0755);
        mkdir(app.c_str(), 0755);
        MigrateOldFolder(app, title);
        g_root = app + "/" + title;
        g_player = g_root + "/player";
        g_save = g_root + "/save";
        g_logs = g_root + "/logs";
        for (const std::string *d : { &g_root, &g_player, &g_save, &g_logs })
            if (mkdir(d->c_str(), 0755) != 0 && errno != EEXIST) {
                fprintf(stderr, "[host] cannot make %s: %s\n", d->c_str(), strerror(errno));
                return false;
            }
        return true;
    }

    // A windowed run not started from a terminal (Finder): the log goes to logs/game.log (the last run's to
    // game.prev.log).
    void RedirectLog()
    {
        if (isatty(STDERR_FILENO) || getenv("NFSPC_LOG_STDERR"))
            return;
        std::string log = g_logs + "/game.log";
        rename(log.c_str(), (g_logs + "/game.prev.log").c_str());
        if (freopen(log.c_str(), "w", stderr))
            dup2(fileno(stderr), STDOUT_FILENO);
        setvbuf(stderr, nullptr, _IOLBF, 0);
    }

    // A windowed run works in player/ (settings.ini there, as in every port): paths given in the environment for
    // tests are made absolute first.
    void AbsoluteEnv(const char *name)
    {
        const char *v = getenv(name);
        if (!v || !*v || v[0] == '/')
            return;
        char cwd[1024];
        if (getcwd(cwd, sizeof cwd))
            setenv(name, (std::string(cwd) + "/" + v).c_str(), 1);
    }

    void OpenFolder(const std::string &path)
    {
        const char *argv[] = { "/usr/bin/open", path.c_str(), nullptr };
        pid_t pid;
        fprintf(stderr, "[host] open %s\n", path.c_str());
        if (posix_spawn(&pid, argv[0], nullptr, nullptr, const_cast<char *const *>(argv), environ) == 0)
            waitpid(pid, nullptr, 0);
    }
    std::atomic<int> g_open_saves{ 0 };

    // ------------------------------------------------------------ the overlay's table
    // Built-in rows, then the game's (host_add_option), then About.
    std::vector<OverlayOption> g_user;
    std::vector<OverlayOption> g_table;
    std::deque<const char *> g_info_text;       // one-choice rows that show a mapping
    const char *const (*g_controls)[3];         // the game's Controls rows (host_controls_info)
    int g_controls_n;
    const char *const *g_about_extra;
    bool g_started;

    int InfoGet() { return 0; }
    void OpenLogs() { overlay_request(OVERLAY_REQ_OPEN_LOGS); }
    void OpenSaves() { g_open_saves = 1; }       // save/, not the overlay's saves/: the main loop opens it

    OverlayOption Row(const char *page, const char *label, const char *help, const char *where, const char *const *choices,
                      int n, int def, const char *key, const char *const *values, void (*apply)(int, int))
    {
        OverlayOption o = {};
        o.page = page; o.label = label; o.help = help; o.where = where; o.choices = choices; o.n = n; o.def = def;
        o.key = key; o.values = values; o.apply = apply;
        return o;
    }

    void Info(std::vector<OverlayOption> &t, const char *label, const char *keys, const char *help)
    {
        g_info_text.push_back(keys);
        OverlayOption o = {};
        o.page = "Controls"; o.label = label; o.help = help; o.where = "Fixed; the settings menu shows it.";
        o.choices = &g_info_text.back(); o.n = 1; o.get = InfoGet;
        t.push_back(o);
    }

    // The Graphics page's presets (action rows): settings.ini keys and values, set as if chosen in the menu. A key the
    // game does not have (the Glide rows in NFS SE) is skipped.
    const char *const kRemaster[][2] = { { "sharpen", "1" }, { "bloom", "1" }, { "debanding", "1" }, { "fxaa", "0" },
                                         { "color", "original" }, { "vignette", "0" }, { "lens_flare", "0" },
                                         { "chromatic_aberration", "0" }, { "film_grain", "0" }, { "crt", "0" },
                                         { "anisotropic", "8" }, { "msaa", "4" }, { "cutout_edges", "1" } };
    const char *const kOriginal[][2] = { { "sharpen", "0" }, { "bloom", "0" }, { "debanding", "0" }, { "fxaa", "0" },
                                         { "color", "original" }, { "brightness", "0" }, { "contrast", "0" },
                                         { "saturation", "0" }, { "gamma", "0" }, { "vignette", "0" }, { "lens_flare", "0" },
                                         { "chromatic_aberration", "0" }, { "film_grain", "0" }, { "crt", "0" },
                                         { "anisotropic", "1" }, { "msaa", "1" }, { "cutout_edges", "0" } };
    template <size_t N> void ApplyPreset(const char *const (&kv)[N][2])
    {
        for (const auto &e : kv)
            overlay_set_value(e[0], e[1]);
    }
    void ApplyRemaster() { ApplyPreset(kRemaster); }
    void ApplyOriginal() { ApplyPreset(kOriginal); }

    void ControlRows(std::vector<OverlayOption> &t, const char *const (*rows)[3], int n);
    void BuildTable()
    {
        static const char *const kBuiltin[] = { "Display", "Graphics", "Audio", "Controls" };
        g_table.clear();
        auto &t = g_table;
        auto user_rows = [&](const char *page) {
            for (const OverlayOption &o : g_user)
                if (o.page && !strcmp(o.page, page))
                    t.push_back(o);
        };
        t.push_back(Row("Display", "Display", "A window, or the whole screen. Cmd+F or Alt+Enter switches it for this run.",
                        "The window: at once.", kDisplay, 2, 0, "fullscreen", k01, ApplyDisplay));
        t.push_back(Row("Display", "Aspect Ratio", "How the game's picture fills the window. Keep Shape shows it at its own shape (4:3, or 16:9 when the game draws 16:9) with bars at the sides or top; Stretch fills the whole window and distorts it; Integer Scale shows it at a whole-number multiple of its size.",
                        "The picture: at once.", kAspect, 3, 0, "aspect", kAspectV, ApplyAspect));
        t.push_back(Row("Display", "Scaling Filter", "How the picture is scaled to the window. Nearest keeps every pixel sharp; Bilinear smooths the scaling; Sharp Bilinear keeps pixels crisp with smooth edges between them.",
                        "The picture: at once.", kFilter, 3, 1, "filter", kFilterV, ApplyFilter));
        t.push_back(Row("Display", "VSync", "On waits for the screen's refresh (no tearing). Off shows frames as soon as they are ready.",
                        "Smoothness and delay: at once.", kOffOn, 2, 1, "vsync", k01, ApplyVsync));
        t.push_back(Row("Display", "Show FPS", "The game's own frames per second (not the screen's refreshes), in a bar beside or under the picture, or where the race HUD leaves room.",
                        "Beside or under the picture: at once.", kOffOn, 2, 0, "fps_counter", k01, ApplyFps));
        user_rows("Display");
        t.push_back(Row("Graphics", "Post Anti-Aliasing (FXAA)", "Smooths jagged edges in the scaled picture. Costs almost nothing; softens fine text a little.",
                        "Edges in the whole picture: at once.", kOffOn, 2, 0, "fxaa", k01, ApplyFxaa));
        t.push_back(Row("Graphics", "Sharpening", "Brings back detail that scaling softens (contrast-adaptive, no halos on flat areas).",
                        "The picture: at once.", kLevel, 4, 0, "sharpen", kLevelV, ApplySharpen));
        t.push_back(Row("Graphics", "Bloom", "A soft glow around bright parts: sky, lights, sun on the road.",
                        "Bright parts of the picture: at once.", kLevel, 4, 0, "bloom", kLevelV, ApplyBloom));
        t.push_back(Row("Graphics", "Color Style", "Original as the game made it; Vivid lifts dull colours; Warm and Cool shift the colour balance; Cinematic adds a soft film curve.",
                        "The picture's colours: at once.", kColor, 5, 0, "color", kColorV, ApplyColor));
        t.push_back(Row("Graphics", "Brightness", "Lifts or lowers the whole picture.",
                        "The picture: at once.", kStep, 7, 3, "brightness", kStepV, ApplyBright));
        t.push_back(Row("Graphics", "Contrast", "Spreads or narrows the difference between dark and bright.",
                        "The picture: at once.", kStep, 7, 3, "contrast", kStepV, ApplyContrast));
        t.push_back(Row("Graphics", "Saturation", "Stronger or weaker colours; -3 is close to black and white.",
                        "The picture's colours: at once.", kStep, 7, 3, "saturation", kStepV, ApplySat));
        t.push_back(Row("Graphics", "Gamma", "Brightens (+) or darkens (-) the mid-tones and keeps black and white.",
                        "The picture: at once.", kStep, 7, 3, "gamma", kStepV, ApplyGamma));
        t.push_back(Row("Graphics", "Vignette", "Darkens the corners of the picture a little, like a camera lens.",
                        "The picture's corners: at once.", kLevel, 4, 0, "vignette", kLevelV, ApplyVignette));
        t.push_back(Row("Graphics", "Debanding", "Smooths the steps in skies and dark gradients (the game draws with 256 colours).",
                        "Smooth areas of the picture: at once.", kLevel, 4, 0, "debanding", kLevelV, ApplyDeband));
        t.push_back(Row("Graphics", "Lens Flare", "Ghosts and a halo from bright lights and the sun, mirrored across the picture like a camera lens.",
                        "Bright parts of the picture: at once.", kLevel, 4, 0, "lens_flare", kLevelV, ApplyFlare));
        t.push_back(Row("Graphics", "Chromatic Aberration", "Splits red and blue a little towards the edges, like a cheap lens.",
                        "The picture's edges: at once.", kLevel, 4, 0, "chromatic_aberration", kLevelV, ApplyChroma));
        t.push_back(Row("Graphics", "Film Grain", "Fine moving noise, like film; strongest in the mid-tones.",
                        "The picture: at once.", kLevel, 4, 0, "film_grain", kLevelV, ApplyGrain));
        t.push_back(Row("Graphics", "CRT Effect", "Scanlines, or scanlines with a shadow mask and darker corners, like a tube monitor.",
                        "The picture: at once.", kCrt, 3, 0, "crt", kCrtV, ApplyCrt));
        user_rows("Graphics");
        OverlayOption remaster = {};
        remaster.page = "Graphics"; remaster.label = "Remaster Preset";
        remaster.help = "Sets the rows that improve the picture without changing its look: Sharpening Low, Bloom Low, "
                        "Debanding Low and, where the game draws through Glide, Anisotropic Filtering 8x, MSAA 4x and "
                        "smooth cut-out edges. Colours, vignette, grain and lens effects stay off.";
        remaster.where = "The picture: at once."; remaster.action = ApplyRemaster; remaster.action_label = "Apply";
        t.push_back(remaster);
        OverlayOption original = {};
        original.page = "Graphics"; original.label = "Original Look";
        original.help = "Turns every picture effect off again (resolution and aspect stay).";
        original.where = "The picture: at once."; original.action = ApplyOriginal; original.action_label = "Apply";
        t.push_back(original);
        t.push_back(Row("Audio", "Master Volume", "The whole game's sound, before the Mac's volume.",
                        "All the game's sound: at once.", kPct, 11, 10, "volume", kPctV, ApplyVolume));
        t.push_back(Row("Audio", "Mute", "Silences the game; the volume stays as it is.",
                        "All the game's sound: at once.", kOffOn, 2, 0, "mute", k01, ApplyMute));
        user_rows("Audio");
        // The game's own rows (host_controls_info), else the pad profile of games/nfs1 (nfs1_pad and its host_pad_key
        // calls): remap rows for the pad controls they name, the key rows, Vibration, Reset Controls.
        static const char *const nfs1_rows[][3] = {
            { "Steering", "Left stick", "Steers by degrees (the game sees an analog joystick)." },
            { "Gas", "Right trigger (RT)", "Accelerates by how far the trigger is pressed." },
            { "Brake", "Left trigger (LT)", "Brakes by how far the trigger is pressed." },
            { "Shift Up / Down", "RB  /  LB", "Gear up and down with manual shifting (the game's joystick buttons 1 and 2)." },
            { "Change View", "Y", "The game's joystick button 3." },
            { "Button 4", "X", "The game's joystick button 4; its use is set in the game's own Controls menu." },
            { "Menu: Accept", "A  (Enter)", "Chooses in the game's menus, as the Enter key." },
            { "Menu: Back", "B  /  Start  (Esc)", "Goes back in the game's menus and pauses a race, as the Esc key." },
            { "Menu: Move", "D-pad  (arrow keys)", "Moves in the game's menus, as the arrow keys." },
            { "Keyboard", "The game's own keys", "Arrows, Enter and Esc in menus; set the driving keys in the game's Controls menu." },
        };
        if (g_controls_n)
            ControlRows(t, g_controls, g_controls_n);
        else
            ControlRows(t, nfs1_rows, (int)(sizeof nfs1_rows / sizeof nfs1_rows[0]));
        Info(t, "Full Screen", "Cmd+F  /  Alt+Enter", "Switches window and full screen for this run.");
        Info(t, "Settings", "F1  /  Cmd+,  /  Back + Start", "Opens and closes this menu. The game sees no input while it is open.");
        user_rows("Controls");

        for (const OverlayOption &o : g_user) {
            bool builtin = !o.page;
            for (const char *b : kBuiltin)
                builtin |= o.page && !strcmp(o.page, b);
            if (!builtin)
                t.push_back(o);
        }

        OverlayOption saves = {};
        saves.page = "About"; saves.label = "Saves"; saves.help = "The game's saved files and its configuration (save/), in Finder: to back them up.";
        saves.where = "Opens a Finder window."; saves.action = OpenSaves; saves.action_label = "Open";
        t.push_back(saves);
        OverlayOption logs = {};
        logs.page = "About"; logs.label = "Logs"; logs.help = "The game's log, in Finder (for a bug report).";
        logs.where = "Opens a Finder window."; logs.action = OpenLogs; logs.action_label = "Open";
        t.push_back(logs);
    }

    // ------------------------------------------------------------ the picture
    // The game thread hands frames over under g_fm; the main thread takes the newest one (swap) and shows it.
    std::mutex g_fm;
    std::vector<uint32_t> g_latest;             // newest frame (tight), under g_fm
    int g_lw, g_lh;
    float g_laspect = 4.0f / 3.0f;
    bool g_fresh;
    std::vector<uint32_t> g_front;              // main thread: the frame on screen
    int g_fw_, g_fh_;
    float g_faspect = 4.0f / 3.0f;
    std::atomic<int> g_mode_w{ 640 }, g_mode_h{ 480 };
    std::vector<uint32_t> g_conv;               // game thread: present8/16 converted
    std::atomic<unsigned long long> g_frames{ 0 };

    // The newest frame as a PPM, at its own size (NFSPC_SHOT). Main thread.
    void WriteShot(const char *path)
    {
        std::lock_guard<std::mutex> l(g_fm);
        const bool latest = g_fresh || g_front.empty();
        const std::vector<uint32_t> &px = latest ? g_latest : g_front;
        const int w = latest ? g_lw : g_fw_, h = latest ? g_lh : g_fh_;
        FILE *f = fopen(path, "wb");
        if (!f)
            return;
        if (!px.empty() && w > 0 && h > 0) {
            fprintf(f, "P6\n%d %d\n255\n", w, h);
            std::vector<uint8_t> row((size_t)w * 3);
            for (int y = 0; y < h; y++) {
                for (int x = 0; x < w; x++) {
                    const uint32_t c = px[(size_t)y * w + x];
                    row[x * 3] = (uint8_t)c;
                    row[x * 3 + 1] = (uint8_t)(c >> 8);
                    row[x * 3 + 2] = (uint8_t)(c >> 16);
                }
                fwrite(row.data(), 1, row.size(), f);
            }
        }
        fclose(f);
    }

    // ------------------------------------------------------------ keyboard
    std::atomic<unsigned char> g_keys[256];
    host_key_fn g_key_cb;

    int VkOf(SDL_Scancode s, int *sc);

    // The Controls page's maps (see "remapping" below).
    enum { SRC_LT = HOST_PAD_COUNT, SRC_RT, SRC_COUNT };
    std::atomic<int> g_pad_map[SRC_COUNT];      // slot -> the physical source that feeds it
    std::atomic<int> g_stick_swap{ 0 };         // 1: the right stick is the game's left one and back
    std::atomic<int> g_key_map[256];            // physical virtual-key -> the virtual-key the game gets
    std::mutex g_map_mu;                        // writers (the overlay's thread, start-up)

    // A key as the game gets it (already remapped: pad menu keys, or KeyEvent's result).
    // NFSPC_INPUT_LOG=1: every key and pad change the game receives (after the Controls map), with the race time
    // (test: a remapped script must give the game the same input as the plain one)
    double g_race_t = -1;
    const bool g_input_log = getenv("NFSPC_INPUT_LOG") != nullptr;

    void KeyEventRaw(int vk, int sc, int down)
    {
        if (vk <= 0 || vk > 255)
            return;
        // The overlay owns the input while it is open: no key downs; a key up only for a key the game saw go down.
        if (overlay_input_blocked() && (down || !g_keys[vk].load()))
            return;
        if (!sc)                                     // scripted keys: the scan code that key has on a PC keyboard
            for (int k = 0; k < SDL_SCANCODE_COUNT && !sc; k++) {
                int s2, v = VkOf((SDL_Scancode)k, &s2);
                if (v == vk)
                    sc = s2;
            }
        g_keys[vk] = (unsigned char)down;
        static const bool probe = getenv("NFSPC_LATENCY_PROBE") != nullptr;
        if (probe && down) host_probe_key_ns = host_ticks_ns();
        if (g_input_log)
            fprintf(stderr, "[input] race %.2f key %d %s\n", g_race_t, vk, down ? "down" : "up");
        if (g_key_cb)
            g_key_cb(vk, sc, down);
    }

    // A key the player pressed (or a scripted one): through the Controls page's key map. The key up goes to the key the
    // down went to, even when the map changed in between.
    uint8_t g_key_sent[256];
    void KeyEvent(int vk, int sc, int down)
    {
        if (vk <= 0 || vk > 255)
            return;
        int to = down ? g_key_map[vk].load() : (g_key_sent[vk] ? g_key_sent[vk] : vk);
        if (down)
            g_key_sent[vk] = (uint8_t)to;
        KeyEventRaw(to, to == vk ? sc : 0, down);
    }

    // SDL scancode -> (Win32 VK, PC set-1 scan code)
    int VkOf(SDL_Scancode s, int *sc)
    {
        *sc = 0;
        if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) {
            static const uint8_t set1[26] = { 0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,
                                              0x31, 0x18, 0x19, 0x10, 0x13, 0x1f, 0x14, 0x16, 0x2f, 0x11, 0x2d, 0x15, 0x2c };
            *sc = set1[s - SDL_SCANCODE_A];
            return 'A' + (s - SDL_SCANCODE_A);
        }
        if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_9) { *sc = 2 + (s - SDL_SCANCODE_1); return '1' + (s - SDL_SCANCODE_1); }
        if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F10) { *sc = 0x3b + (s - SDL_SCANCODE_F1); return 0x70 + (s - SDL_SCANCODE_F1); }
        switch (s) {
        case SDL_SCANCODE_0: *sc = 0x0b; return '0';
        case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: *sc = 0x1c; return 0x0d;
        case SDL_SCANCODE_ESCAPE: *sc = 0x01; return 0x1b;
        case SDL_SCANCODE_BACKSPACE: *sc = 0x0e; return 0x08;
        case SDL_SCANCODE_TAB: *sc = 0x0f; return 0x09;
        case SDL_SCANCODE_SPACE: *sc = 0x39; return 0x20;
        case SDL_SCANCODE_LSHIFT: *sc = 0x2a; return 0x10;
        case SDL_SCANCODE_RSHIFT: *sc = 0x36; return 0x10;
        case SDL_SCANCODE_LCTRL: case SDL_SCANCODE_RCTRL: *sc = 0x1d; return 0x11;
        case SDL_SCANCODE_LALT: case SDL_SCANCODE_RALT: *sc = 0x38; return 0x12;
        case SDL_SCANCODE_UP: *sc = 0x48; return 0x26;
        case SDL_SCANCODE_DOWN: *sc = 0x50; return 0x28;
        case SDL_SCANCODE_LEFT: *sc = 0x4b; return 0x25;
        case SDL_SCANCODE_RIGHT: *sc = 0x4d; return 0x27;
        case SDL_SCANCODE_PAGEUP: *sc = 0x49; return 0x21;
        case SDL_SCANCODE_PAGEDOWN: *sc = 0x51; return 0x22;
        case SDL_SCANCODE_HOME: *sc = 0x47; return 0x24;
        case SDL_SCANCODE_END: *sc = 0x4f; return 0x23;
        case SDL_SCANCODE_INSERT: *sc = 0x52; return 0x2d;
        case SDL_SCANCODE_DELETE: *sc = 0x53; return 0x2e;
        case SDL_SCANCODE_F11: *sc = 0x57; return 0x7a;
        case SDL_SCANCODE_F12: *sc = 0x58; return 0x7b;
        case SDL_SCANCODE_MINUS: *sc = 0x0c; return 0xbd;
        case SDL_SCANCODE_EQUALS: *sc = 0x0d; return 0xbb;
        case SDL_SCANCODE_COMMA: *sc = 0x33; return 0xbc;
        case SDL_SCANCODE_PERIOD: *sc = 0x34; return 0xbe;
        case SDL_SCANCODE_SLASH: *sc = 0x35; return 0xbf;
        case SDL_SCANCODE_SEMICOLON: *sc = 0x27; return 0xba;
        case SDL_SCANCODE_APOSTROPHE: *sc = 0x28; return 0xde;
        case SDL_SCANCODE_LEFTBRACKET: *sc = 0x1a; return 0xdb;
        case SDL_SCANCODE_RIGHTBRACKET: *sc = 0x1b; return 0xdd;
        case SDL_SCANCODE_GRAVE: *sc = 0x29; return 0xc0;
        default: return 0;
        }
    }

    // ------------------------------------------------------------ mouse: window points -> the game's mode pixels
    host_mouse_fn g_mouse_cb;
    SDL_Window *g_window;
    float g_ptr_x = -1, g_ptr_y = -1;            // the pad pointer, in the game's mode pixels (-1: not used yet)

    void MouseEvent(float wx, float wy, int button, int down)
    {
        float r[4];
        if (!g_mouse_cb || overlay_input_blocked() || !vkr_picture_rect(r))
            return;
        const float d = SDL_GetWindowPixelDensity(g_window) > 0 ? SDL_GetWindowPixelDensity(g_window) : 1.0f;
        const int fw = g_mode_w, fh = g_mode_h;
        int x = (int)((wx * d - r[0]) * (float)fw / r[2]), y = (int)((wy * d - r[1]) * (float)fh / r[3]);
        x = std::clamp(x, 0, fw - 1);
        y = std::clamp(y, 0, fh - 1);
        g_mouse_cb(x, y, button, down);
        g_ptr_x = (float)x; g_ptr_y = (float)y;   // the pad pointer goes on from where the mouse left it
    }

    // ------------------------------------------------------------ scripted keys for tests
    // A time written R<seconds> counts from the start of the game's race clock (host_test_race_time), not from launch:
    // those steps are applied by the game thread at its own steps, so a scripted race is the same in every run.
    // F<frames> counts the game's presented frames: menus and movies keep their pace when the machine is busy (the
    // steps go in order, each waits for its own time or frame).
    struct KeyStep { double t; int vk, down; bool frames; int mx, my; };   // vk -1: a mouse step (mx, my, button down)
    std::vector<KeyStep> g_steps, g_rsteps;
    size_t g_step_at, g_rstep_at;
    std::mutex g_script_mu;
    double g_wall_now;                           // seconds since launch (the host loop's clock, for the log)

    void ParseKeys(const char *s)
    {
        while (s && *s && g_steps.size() < 256) {
            KeyStep k;
            const bool race = *s == 'R';
            k.frames = *s == 'F';
            int mb;
            if (sscanf(s + (race || k.frames), "%lf:m:%d:%d:%d:%d", &k.t, &k.mx, &k.my, &mb, &k.down) == 5) {
                k.vk = -2 - mb;                  // mouse: at the game's mode pixel (mx, my); button -1 = move only
                (race ? g_rsteps : g_steps).push_back(k);
            } else if (sscanf(s + (race || k.frames), "%lf:%i:%d", &k.t, &k.vk, &k.down) == 3)
                (race ? g_rsteps : g_steps).push_back(k);
            s = strchr(s, ';');
            if (s) s++;
        }
        // race steps in time order (entries may be appended out of order); launch steps keep the written order,
        // since seconds and F<frames> can be mixed there
        std::stable_sort(g_rsteps.begin(), g_rsteps.end(), [](const KeyStep &a, const KeyStep &b) { return a.t < b.t; });
    }

    // ------------------------------------------------------------ gamepad
    SDL_Gamepad *g_pad;
    std::mutex g_pm;
    HostJoy g_joy;
    int g_pad_keys[HOST_PAD_COUNT];

    // stick pair -> 0..65535 each, radial dead zone of 12 %: exactly 32768 at rest (games compare the centre)
    void Stick(int ax, int ay, uint32_t *ox, uint32_t *oy)
    {
        float x = ax / 32767.0f, y = ay / 32767.0f, m = sqrtf(x * x + y * y), dz = 0.12f;
        if (m < dz) { *ox = *oy = 32768; return; }
        float k = (m > 1 ? 1 : (m - dz) / (1 - dz)) / m;
        x *= k; y *= k;
        *ox = (uint32_t)lroundf(32768 + std::clamp(x, -1.0f, 1.0f) * 32767);
        *oy = (uint32_t)lroundf(32768 + std::clamp(y, -1.0f, 1.0f) * 32767);
    }
    uint32_t Trigger(int v)                      // 0..32767 -> 0..65535, 8 % dead zone
    {
        float t = v / 32767.0f;
        t = t < 0.08f ? 0 : (t - 0.08f) / 0.92f;
        return (uint32_t)lroundf(std::min(t, 1.0f) * 65535);
    }

    const SDL_GamepadButton kPadOrder[HOST_PAD_COUNT] = {
        SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH,
        SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_BACK,
        SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK,
        SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT,
        SDL_GAMEPAD_BUTTON_DPAD_RIGHT };

    // Test hook NFSPC_PAD="t:name:value;...": a virtual pad (present from the start). Names lx ly rx ry lt rt (0..65535)
    // and a b x y lb rb back start ls rs up down left right (1/0).
    const char *const kPadNames[HOST_PAD_COUNT] = { "a", "b", "x", "y", "lb", "rb", "back", "start", "ls", "rs",
                                                    "up", "down", "left", "right" };
    struct PadStep { double t; char name[8]; int v; };
    std::vector<PadStep> g_psteps, g_rpsteps;
    size_t g_pstep_at, g_rpstep_at;
    bool g_vpad;
    HostJoy g_vjoy = { 32768, 32768, 32768, 32768, 0, 0, 0, 1 };

    void ParsePad(const char *s)
    {
        g_vpad = s && *s;
        while (s && *s && g_psteps.size() < 256) {
            PadStep k;
            const bool race = *s == 'R';
            if (sscanf(s + race, "%lf:%7[a-z]:%d", &k.t, k.name, &k.v) == 3)
                (race ? g_rpsteps : g_psteps).push_back(k);
            s = strchr(s, ';');
            if (s) s++;
        }
        for (auto *v : { &g_psteps, &g_rpsteps })
            std::stable_sort(v->begin(), v->end(), [](const PadStep &a, const PadStep &b) { return a.t < b.t; });
    }

    // ------------------------------------------------------------ remapping (the Controls page)
    // The game sees a "virtual" pad: each of its controls (a slot: a button, LT, RT) is fed by one physical control (a
    // source). The map is a permutation, so a control the player moves swaps with the one it took the place of: no
    // physical control ever drives two of the game's. The same for keys: the key the player presses (physical) reaches
    // the game as another one (virtual). Identity by default: the default layout is unchanged.
    const char *const kSrcNames[SRC_COUNT] = { "A", "B", "X", "Y", "LB", "RB", "Back", "Start", "Left stick press",
                                               "Right stick press", "D-pad up", "D-pad down", "D-pad left", "D-pad right",
                                               "LT (left trigger)", "RT (right trigger)" };
    const char *const kSrcIds[SRC_COUNT] = { "a", "b", "x", "y", "lb", "rb", "back", "start", "ls", "rs", "up", "down",
                                             "left", "right", "lt", "rt" };

    void MapsIdentity()
    {
        std::lock_guard<std::mutex> l(g_map_mu);
        for (int k = 0; k < SRC_COUNT; k++) g_pad_map[k] = k;
        for (int k = 0; k < 256; k++) g_key_map[k] = k;
        g_stick_swap = 0;
    }

    // slot gets source; the slot that had source gets slot's old one
    void PadSwap(int slot, int src)
    {
        std::lock_guard<std::mutex> l(g_map_mu);
        const int old = g_pad_map[slot];
        for (int k = 0; k < SRC_COUNT; k++)
            if (g_pad_map[k] == src) g_pad_map[k] = old;
        g_pad_map[slot] = src;
    }

    // the game's key `target` comes from physical key `phys`; the key that sent target before now sends what phys sent
    void KeySwap(int target, int phys)
    {
        std::lock_guard<std::mutex> l(g_map_mu);
        int q = target;
        for (int k = 0; k < 256; k++)
            if (g_key_map[k] == target) q = k;
        const int w = g_key_map[phys];
        g_key_map[q] = w;
        g_key_map[phys] = target;
    }

    uint32_t SrcValue(const HostJoy &p, int s)
    {
        return s < HOST_PAD_COUNT ? ((p.buttons >> s & 1) ? 65535u : 0u) : s == SRC_LT ? p.lt : p.rt;
    }

    HostJoy Remap(const HostJoy &p)
    {
        HostJoy v = p;
        if (g_stick_swap.load()) {
            v.lx = p.rx; v.ly = p.ry; v.rx = p.lx; v.ry = p.ly;
        }
        v.buttons = 0;
        for (int k = 0; k < HOST_PAD_COUNT; k++)
            if (SrcValue(p, g_pad_map[k]) >= 32768)
                v.buttons |= 1u << k;
        v.lt = SrcValue(p, g_pad_map[SRC_LT]);
        v.rt = SrcValue(p, g_pad_map[SRC_RT]);
        return v;
    }

    // A pad button's key (host_pad_key). Back + Start opens the menu, so while one of the two is held the other one's
    // key does not reach the game (Start = Esc would otherwise pause or leave the screen just before the menu opens).
    // `phys`: the physical buttons held.
    bool g_pad_key_held[HOST_PAD_COUNT];
    void KeyEventRaw(int vk, int sc, int down);
    void PadKey(int k, int down, uint32_t phys)
    {
        if (!g_pad_keys[k])
            return;
        if (down) {
            const int src = g_pad_map[k];
            const bool combo = (src == HOST_PAD_START && (phys >> HOST_PAD_BACK & 1)) ||
                               (src == HOST_PAD_BACK && (phys >> HOST_PAD_START & 1));
            if (combo || g_pad_key_held[k])
                return;
            g_pad_key_held[k] = true;
            KeyEventRaw(g_pad_keys[k], 0, 1);
        } else if (g_pad_key_held[k]) {
            g_pad_key_held[k] = false;
            KeyEventRaw(g_pad_keys[k], 0, 0);
        }
    }

    // The pad the game reads from the physical one (remapped; at rest while the menu has the input), and the menu keys
    // of the buttons that went down or up since the last call. Main thread (PollPad) and the game thread (race-timed
    // test steps).
    std::mutex g_padkey_mu;
    uint32_t g_vbuttons_prev;

    // The pad pointer (host_pad_pointer): the left stick moves it, faster the further it is pushed (full: across the
    // screen in about a second), the d-pad at half speed; A is the left button. Off while the settings menu has the pad.
    int (*g_ptr_active)(void);
    bool g_ptr_a;
    uint64_t g_ptr_t;
    void PadPointer(const HostJoy &v)
    {
        const uint64_t now = host_ticks_ns();
        const float dt = g_ptr_t ? std::min((float)(now - g_ptr_t) / 1e9f, 0.05f) : 0.0f;
        g_ptr_t = now;
        const bool on = g_ptr_active && g_mouse_cb && v.present && !overlay_input_blocked() && g_ptr_active();
        const int fw = g_mode_w, fh = g_mode_h;
        if (g_ptr_x < 0) { g_ptr_x = fw / 2.0f; g_ptr_y = fh / 2.0f; }
        const bool a = on && (v.buttons >> HOST_PAD_A & 1);
        if (!on) {
            if (g_ptr_a && g_mouse_cb) g_mouse_cb((int)g_ptr_x, (int)g_ptr_y, 0, 0);
            g_ptr_a = false;
            return;
        }
        auto curve = [](uint32_t axis) {
            const float s = ((float)axis - 32768.0f) / 32767.0f;
            return s * fabsf(s);
        };
        float sx = curve(v.lx), sy = curve(v.ly);
        if (v.buttons >> HOST_PAD_LEFT & 1) sx = -0.5f;
        if (v.buttons >> HOST_PAD_RIGHT & 1) sx = 0.5f;
        if (v.buttons >> HOST_PAD_UP & 1) sy = -0.5f;
        if (v.buttons >> HOST_PAD_DOWN & 1) sy = 0.5f;
        if (sx != 0 || sy != 0) {
            const float speed = (float)fw;   // mode pixels a second at full deflection
            g_ptr_x = std::clamp(g_ptr_x + sx * speed * dt, 0.0f, (float)(fw - 1));
            g_ptr_y = std::clamp(g_ptr_y + sy * speed * dt, 0.0f, (float)(fh - 1));
            g_mouse_cb((int)g_ptr_x, (int)g_ptr_y, -1, 0);
        }
        if (a != g_ptr_a) {
            g_ptr_a = a;
            g_mouse_cb((int)g_ptr_x, (int)g_ptr_y, 0, a);
        }
    }

    void SetJoy(const HostJoy &phys)
    {
        HostJoy v = Remap(phys);
        if (overlay_input_blocked() && v.present)       // the menu has the pad: the game sees one at rest
            v = HostJoy{ 32768, 32768, 32768, 32768, 0, 0, 0, 1 };
        {
            std::lock_guard<std::mutex> l(g_pm);
            if (g_input_log && memcmp(&g_joy, &v, sizeof v))
                fprintf(stderr, "[input] race %.2f pad lx %u ly %u rx %u ry %u lt %u rt %u buttons %x present %d\n", g_race_t,
                        (unsigned)v.lx, (unsigned)v.ly, (unsigned)v.rx, (unsigned)v.ry, (unsigned)v.lt, (unsigned)v.rt,
                        (unsigned)v.buttons, (int)v.present);
            g_joy = v;
        }
        std::lock_guard<std::mutex> l(g_padkey_mu);   // not under g_pm: a key goes to the game's window procedure
        PadPointer(v);
        const uint32_t changed = v.buttons ^ g_vbuttons_prev;
        g_vbuttons_prev = v.buttons;
        for (int k = 0; k < HOST_PAD_COUNT; k++)
            if (changed >> k & 1)
                PadKey(k, v.buttons >> k & 1, phys.buttons);
    }

    // The physical pad now. Hot-plug: once a pad was seen, a pad that went away reads as one at rest, still present, so
    // the game never loses its joystick (no crash; it works again when one comes back). The virtual test pad does the
    // same with its "unplug" step.
    bool g_pad_seen, g_vunplugged;
    HostJoy PhysPad()
    {
        const HostJoy rest = { 32768, 32768, 32768, 32768, 0, 0, 0, 1 };
        HostJoy j = {};
        if (g_vpad)
            return g_vunplugged ? rest : g_vjoy;
        if (!g_pad)
            return g_pad_seen ? rest : j;
        j.present = 1;
        Stick(SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_LEFTX), SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_LEFTY), &j.lx, &j.ly);
        Stick(SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_RIGHTX), SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_RIGHTY), &j.rx, &j.ry);
        j.lt = Trigger(SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
        j.rt = Trigger(SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
        for (int k = 0; k < HOST_PAD_COUNT; k++)
            if (SDL_GetGamepadButton(g_pad, kPadOrder[k]))
                j.buttons |= 1u << k;
        return j;
    }
    void PollPad() { SetJoy(PhysPad()); }

    void VpadStep(const PadStep &p)
    {
        uint32_t *ax[6] = { &g_vjoy.lx, &g_vjoy.ly, &g_vjoy.rx, &g_vjoy.ry, &g_vjoy.lt, &g_vjoy.rt };
        static const char *const axn[6] = { "lx", "ly", "rx", "ry", "lt", "rt" };
        for (int k = 0; k < 6; k++)
            if (!strcmp(p.name, axn[k]))
                *ax[k] = (uint32_t)p.v;
        for (int k = 0; k < HOST_PAD_COUNT; k++)
            if (!strcmp(p.name, kPadNames[k]))
                g_vjoy.buttons = p.v ? g_vjoy.buttons | 1u << k : g_vjoy.buttons & ~(1u << k);
        if (!strcmp(p.name, "unplug")) {        // test: the pad goes away (1) and comes back (0)
            g_vunplugged = p.v != 0;
            fprintf(stderr, "[host] test pad %s\n", p.v ? "removed" : "back");
        }
    }

    void OpenPad(SDL_JoystickID id)
    {
        if (g_pad || !(g_pad = SDL_OpenGamepad(id)))
            return;
        g_pad_seen = true;
        fprintf(stderr, "[host] gamepad: %s%s\n", SDL_GetGamepadName(g_pad),
                SDL_GetBooleanProperty(SDL_GetGamepadProperties(g_pad), SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false)
                    ? " (rumble)" : "");
    }

    void OpenFirstPad()
    {
        int n = 0;
        SDL_JoystickID *ids = SDL_GetGamepads(&n);
        if (ids && n > 0)
            OpenPad(ids[0]);
        SDL_free(ids);
    }

    // ------------------------------------------------------------ the Controls page's rows
    // Built from the game's own Controls rows (host_controls_info, or the NFS SE rows of BuildTable): a row whose keys
    // name pad controls ("Right trigger (RT)", "RB  /  LB", "A  (Enter)") becomes a remap row per control; "Left stick"
    // becomes the steering-stick row; the rest stay information. Saved in player/controls.ini (not settings.ini: one
    // row changes another when two controls swap).
    struct PadRow { int slot; };                 // slot < SRC_COUNT, or -1: the sticks row
    std::vector<PadRow> g_pad_rows;
    std::deque<std::string> g_strings;           // labels and help made here
    const char *Keep(const std::string &t) { g_strings.push_back(t); return g_strings.back().c_str(); }

    const char *const kSticks[] = { "Left stick", "Right stick" };
    struct KeyChoice { const char *name; int vk; };
    const KeyChoice kKeyChoices[] = {
        { "Up arrow", 0x26 }, { "Down arrow", 0x28 }, { "Left arrow", 0x25 }, { "Right arrow", 0x27 }, { "Space", 0x20 },
        { "Enter", 0x0d }, { "Tab", 0x09 }, { "Backspace", 0x08 }, { "Shift", 0x10 }, { "Control", 0x11 },
        { "Option (Alt)", 0x12 }, { "A", 'A' }, { "B", 'B' }, { "C", 'C' }, { "D", 'D' }, { "E", 'E' }, { "F", 'F' },
        { "G", 'G' }, { "H", 'H' }, { "I", 'I' }, { "J", 'J' }, { "K", 'K' }, { "L", 'L' }, { "M", 'M' }, { "N", 'N' },
        { "O", 'O' }, { "P", 'P' }, { "Q", 'Q' }, { "R", 'R' }, { "S", 'S' }, { "T", 'T' }, { "U", 'U' }, { "V", 'V' },
        { "W", 'W' }, { "X", 'X' }, { "Y", 'Y' }, { "Z", 'Z' }, { "0", '0' }, { "1", '1' }, { "2", '2' }, { "3", '3' },
        { "4", '4' }, { "5", '5' }, { "6", '6' }, { "7", '7' }, { "8", '8' }, { "9", '9' }, { "-", 0xbd }, { "=", 0xbb },
        { "[", 0xdb }, { "]", 0xdd }, { ";", 0xba }, { "'", 0xde }, { ",", 0xbc }, { ".", 0xbe }, { "/", 0xbf },
        { "`", 0xc0 }, { "Home", 0x24 }, { "End", 0x23 }, { "Page Up", 0x21 }, { "Page Down", 0x22 }, { "Insert", 0x2d },
        { "Delete", 0x2e }, { "F2", 0x71 }, { "F3", 0x72 }, { "F4", 0x73 }, { "F5", 0x74 }, { "F6", 0x75 }, { "F7", 0x76 },
        { "F8", 0x77 }, { "F9", 0x78 }, { "F10", 0x79 }, { "F11", 0x7a }, { "F12", 0x7b } };
    enum { NKEYS = (int)(sizeof kKeyChoices / sizeof kKeyChoices[0]), NKEYROWS = 6 };
    const char *g_key_names[NKEYS];
    // the keys with a row: the menus' keys, which every one of these games also drives with by default
    const int kKeyRowVk[NKEYROWS] = { 0x26, 0x28, 0x25, 0x27, 0x20, 0x0d };
    int KeyIndex(int vk)
    {
        for (int i = 0; i < NKEYS; i++)
            if (kKeyChoices[i].vk == vk) return i;
        return -1;
    }

    void SaveControls()
    {
        if (host_headless() || g_player.empty())
            return;
        FILE *f = fopen((g_player + "/controls.ini").c_str(), "w");
        if (!f)
            return;
        fprintf(f, "; %s: the Controls page's remapping (F1 > Controls). Pad: the game's control = the physical one.\n",
                g_title.c_str());
        for (int k = 0; k < SRC_COUNT; k++)
            if (g_pad_map[k] != k)
                fprintf(f, "pad.%s=%s\n", kSrcIds[k], kSrcIds[g_pad_map[k].load()]);
        if (g_stick_swap)
            fprintf(f, "sticks=swapped\n");
        for (int k = 1; k < 256; k++)
            if (g_key_map[k] != k)
                fprintf(f, "key.0x%02x=0x%02x\n", k, g_key_map[k].load());
        fclose(f);
    }

    int SrcId(const std::string &id)
    {
        for (int k = 0; k < SRC_COUNT; k++)
            if (id == kSrcIds[k]) return k;
        return -1;
    }

    // "pad.<slot>=<source>", "sticks=swapped", "key.0x<physical>=0x<game's>" lines (controls.ini), or the same items
    // separated by commas (NFSPC_CONTROLS, a test hook: applied after controls.ini, not saved). Pad items are applied
    // as swaps, so any list keeps the map a permutation.
    void ApplyControlItems(const std::string &text, char sep)
    {
        for (size_t s = 0; s < text.size();) {
            size_t e = text.find(sep, s);
            if (e == std::string::npos) e = text.size();
            std::string kv = text.substr(s, e - s);
            s = e + 1;
            while (!kv.empty() && (kv.back() == '\r' || kv.back() == ' ')) kv.pop_back();
            const size_t eq = kv.find('=');
            if (kv.empty() || kv[0] == ';' || eq == std::string::npos) continue;
            const std::string k = kv.substr(0, eq), v = kv.substr(eq + 1);
            if (k.rfind("pad.", 0) == 0 && SrcId(k.substr(4)) >= 0 && SrcId(v) >= 0)
                PadSwap(SrcId(k.substr(4)), SrcId(v));
            else if (k == "sticks")
                g_stick_swap = v == "swapped";
            else if (k.rfind("key.", 0) == 0) {
                const int phys = (int)strtol(k.c_str() + 4, nullptr, 0), to = (int)strtol(v.c_str(), nullptr, 0);
                if (phys > 0 && phys < 256 && to > 0 && to < 256)
                    KeySwap(to, phys);
            } else
                fprintf(stderr, "[host] controls: what is \"%s\"?\n", kv.c_str());
        }
    }

    void LoadControls()
    {
        MapsIdentity();
        if (!host_headless() && !g_player.empty())
            if (FILE *f = fopen((g_player + "/controls.ini").c_str(), "r")) {
                std::string text;
                char line[256];
                while (fgets(line, sizeof line, f)) text += line;
                fclose(f);
                ApplyControlItems(text, '\n');
            }
        if (const char *t = getenv("NFSPC_CONTROLS"))
            ApplyControlItems(t, ',');
        for (int k = 0; k < SRC_COUNT; k++)
            if (g_pad_map[k] != k)
                fprintf(stderr, "[host] controls: the game's %s is the pad's %s\n", kSrcIds[k], kSrcIds[g_pad_map[k].load()]);
        for (int k = 1; k < 256; k++)
            if (g_key_map[k] != k)
                fprintf(stderr, "[host] controls: key 0x%02x reaches the game as 0x%02x\n", k, g_key_map[k].load());
    }

    // one get/set pair per row (OverlayOption's callbacks have no context)
    template <int I> int PadGet()
    {
        const PadRow &r = g_pad_rows[I];
        return r.slot < 0 ? g_stick_swap.load() : g_pad_map[r.slot].load();
    }
    template <int I> void PadSet(int c)
    {
        const PadRow &r = g_pad_rows[I];
        if (r.slot < 0) g_stick_swap = c;
        else PadSwap(r.slot, c);
        SaveControls();
    }
    template <int I> int KeyGet()
    {
        for (int k = 1; k < 256; k++)
            if (g_key_map[k] == kKeyRowVk[I]) {
                const int i = KeyIndex(k);
                return i >= 0 ? i : KeyIndex(kKeyRowVk[I]);
            }
        return KeyIndex(kKeyRowVk[I]);
    }
    template <int I> void KeySet(int c)
    {
        KeySwap(kKeyRowVk[I], kKeyChoices[c].vk);
        SaveControls();
    }
    template <int... I> constexpr std::array<int (*)(), sizeof...(I)> Getters(std::integer_sequence<int, I...>) { return { PadGet<I>... }; }
    template <int... I> constexpr std::array<void (*)(int), sizeof...(I)> Setters(std::integer_sequence<int, I...>) { return { PadSet<I>... }; }
    template <int... I> constexpr std::array<int (*)(), sizeof...(I)> KGetters(std::integer_sequence<int, I...>) { return { KeyGet<I>... }; }
    template <int... I> constexpr std::array<void (*)(int), sizeof...(I)> KSetters(std::integer_sequence<int, I...>) { return { KeySet<I>... }; }
    enum { MAX_PAD_ROWS = 32 };
    const auto kPadGet = Getters(std::make_integer_sequence<int, MAX_PAD_ROWS>());
    const auto kPadSet = Setters(std::make_integer_sequence<int, MAX_PAD_ROWS>());
    const auto kKeyGet = KGetters(std::make_integer_sequence<int, NKEYROWS>());
    const auto kKeySet = KSetters(std::make_integer_sequence<int, NKEYROWS>());

    void ResetControls()
    {
        MapsIdentity();
        SaveControls();
        fprintf(stderr, "[host] controls: reset to the defaults\n");
    }

    std::string Trim(std::string t)
    {
        while (!t.empty() && t.front() == ' ') t.erase(t.begin());
        while (!t.empty() && t.back() == ' ') t.pop_back();
        return t;
    }
    std::vector<std::string> Split(const std::string &t, const char *sep)
    {
        std::vector<std::string> out;
        size_t s = 0;
        for (size_t e; (e = t.find(sep, s)) != std::string::npos; s = e + strlen(sep))
            out.push_back(Trim(t.substr(s, e - s)));
        out.push_back(Trim(t.substr(s)));
        return out;
    }
    // a pad control's name in the game's rows -> its slot (-2: the left stick, -3: the right stick, -1: none)
    int SlotOf(std::string name)
    {
        const size_t paren = name.find('(');
        if (paren != std::string::npos) name = Trim(name.substr(0, paren));
        static const struct { const char *n; int slot; } names[] = {
            { "A", HOST_PAD_A }, { "B", HOST_PAD_B }, { "X", HOST_PAD_X }, { "Y", HOST_PAD_Y }, { "LB", HOST_PAD_LB },
            { "RB", HOST_PAD_RB }, { "Back", HOST_PAD_BACK }, { "Start", HOST_PAD_START },
            { "Left stick press", HOST_PAD_LSTICK }, { "Right stick press", HOST_PAD_RSTICK },
            { "Left trigger", SRC_LT }, { "Right trigger", SRC_RT }, { "LT", SRC_LT }, { "RT", SRC_RT },
            { "Left stick", -2 }, { "Right stick", -3 } };
        for (const auto &n : names)
            if (name == n.n) return n.slot;
        return -1;
    }

    // The Controls page: remap rows (and the information rows that are not pad controls), the key rows, Vibration and
    // Reset Controls.
    const char *const kRumble[] = { "Off", "On" };
    void ApplyRumble(int c, int at_start) { EnvSet("NFSPC_RUMBLE", k01[c], at_start); s_rumble = c; }
    void ControlRows(std::vector<OverlayOption> &t, const char *const (*rows)[3], int n)
    {
        static const char *const where = "Races and menus: at once. Saved in controls.ini in the player folder.";
        for (int i = 0; i < n; i++) {
            const std::string label = rows[i][0], keys = rows[i][1], help = rows[i][2];
            std::vector<std::string> ks = Split(keys, "/"), ls = Split(label, " / ");
            std::vector<int> slots;
            for (const std::string &k : ks)
                slots.push_back(SlotOf(k));
            const bool all = std::all_of(slots.begin(), slots.end(), [](int v) { return v >= 0; });
            const bool stick = slots.size() == 1 && slots[0] <= -2;
            if ((!all && !stick) || g_pad_rows.size() + slots.size() > MAX_PAD_ROWS) {
                Info(t, rows[i][0], rows[i][1], rows[i][2]);
                continue;
            }
            for (size_t j = 0; j < slots.size(); j++) {
                std::string l = ls.size() == slots.size() ? ls[j] : label;
                // "Shift Up / Down": the second part takes the first one's leading words
                if (ls.size() == slots.size() && j > 0 && l.find(' ') == std::string::npos &&
                    ls[0].find(' ') != std::string::npos)
                    l = ls[0].substr(0, ls[0].rfind(' ')) + " " + l;
                const int row = (int)g_pad_rows.size();
                g_pad_rows.push_back(PadRow{ stick ? -1 : slots[j] });
                OverlayOption o = {};
                o.page = "Controls";
                o.label = Keep(l);
                o.help = Keep((help.empty() ? std::string() : help + " ") +
                              (stick ? "The stick that steers; the other one takes the first one's place."
                                     : "The pad control for it. The control it had goes to the one you took (they swap)."));
                o.where = where;
                o.choices = stick ? kSticks : kSrcNames;
                o.n = stick ? 2 : SRC_COUNT;
                o.def = stick ? 0 : slots[j];
                o.get = kPadGet[row];
                o.set = kPadSet[row];
                t.push_back(o);
            }
        }
        for (int i = 0; i < NKEYS; i++)
            g_key_names[i] = kKeyChoices[i].name;
        for (int i = 0; i < NKEYROWS; i++) {
            OverlayOption o = {};
            o.page = "Controls";
            o.label = Keep(std::string("Key for ") + kKeyChoices[KeyIndex(kKeyRowVk[i])].name);
            o.help = "The key that acts as this one, in menus and races (what it does in a race is set in the game's own "
                     "Controls menu). The key it had goes to the one you took (they swap).";
            o.where = where;
            o.choices = g_key_names;
            o.n = NKEYS;
            o.def = KeyIndex(kKeyRowVk[i]);
            o.get = kKeyGet[i];
            o.set = kKeySet[i];
            t.push_back(o);
        }
        t.push_back(Row("Controls", "Vibration", "The pad's rumble when the game asks for force feedback.",
                        "The pad: at once.", kRumble, 2, 1, "rumble", k01, ApplyRumble));
        OverlayOption reset = {};
        reset.page = "Controls"; reset.label = "Reset Controls";
        reset.help = "Puts every pad control, the sticks and the keys back to the default layout.";
        reset.where = "At once."; reset.action = ResetControls; reset.action_label = "Reset";
        t.push_back(reset);
    }

    // ------------------------------------------------------------ audio
    host_mix_fn g_mix;
    void *g_mix_user;
    SDL_AudioStream *g_astream;
    FILE *g_wav;
    std::atomic<int> g_audio_period{0};

    // NFSPC_WAV (the mixer's output), then Master Volume and Mute.
    void AudioOut(int16_t *buf, int frames_n)
    {
        static bool tried;
        if (!tried) {
            tried = true;
            const char *p = getenv("NFSPC_WAV");
            if (p && (g_wav = fopen(p, "wb"))) {
                static const uint8_t hdr[44] = { 'R','I','F','F',0xff,0xff,0xff,0x7f,'W','A','V','E','f','m','t',' ',16,0,0,0,
                                                 1,0,2,0,0x44,0xac,0,0,0x10,0xb1,2,0,4,0,16,0,'d','a','t','a',0xff,0xff,
                                                 0xff,0x7f };
                fwrite(hdr, 1, 44, g_wav);
            }
        }
        if (g_wav) {
            fwrite(buf, 4, (size_t)frames_n, g_wav);
            fflush(g_wav);
        }
        /* NFSPC_WAV: what the mixer gives, before the volume (a muted test run still records it) */
        const int vol = s_mute.load() ? 0 : s_volume.load();
        if (vol != 100)
            for (int k = 0; k < frames_n * 2; k++)
                buf[k] = (int16_t)((int32_t)buf[k] * vol / 100);
    }

    void SDLCALL AudioCb(void *, SDL_AudioStream *s, int need, int)
    {
        static const bool log = getenv("NFSPC_AUDIO_LOG") != nullptr;
        if (log) {   // the callback's size and spacing, once a second (NFSPC_AUDIO_LOG)
            static uint64_t t0, last; static int n, maxneed; static double maxgap;
            const uint64_t now = host_ticks_ns();
            if (last) maxgap = std::max(maxgap, (now - last) / 1e6);
            last = now; n++; maxneed = std::max(maxneed, need / 4);
            if (!t0) t0 = now;
            if (now - t0 >= 1000000000ull) {
                fprintf(stderr, "[host] audio callbacks %d, largest %d frames, largest gap %.1f ms\n", n, maxneed, maxgap);
                t0 = now; n = 0; maxneed = 0; maxgap = 0;
            }
        }
        int16_t buf[4096];
        while (need > 0) {
            int frames_n = std::min(need / 4, 1024);
            if (frames_n <= 0)
                break;
            g_mix(buf, frames_n, g_mix_user);
            AudioOut(buf, frames_n);
            SDL_PutAudioStreamData(s, buf, frames_n * 4);
            need -= frames_n * 4;
        }
    }

    // headless: a thread pulls the mix at the real rate and drops it, so audio-paced code (FMV, waveOut) runs
    void *NullAudio(void *)
    {
        int16_t buf[441 * 2];
        uint64_t next = host_ticks_ns();
        for (;;) {
            g_mix(buf, 441, g_mix_user);
            AudioOut(buf, 441);
            next += 10000000ull;
            uint64_t now = host_ticks_ns();
            if (next > now) host_sleep_ns(next - now);
            else if (now - next > 100000000ull) next = now;
        }
        return nullptr;
    }

    // ------------------------------------------------------------ run
    int g_headless, g_quit_code;
    std::atomic<int> g_quitting{ 0 };

    struct GameStart { int (*fn)(void *); void *arg; };
    void *GameThread(void *p)
    {
        GameStart *g = (GameStart *)p;
        host_quit(g->fn(g->arg));
        return nullptr;
    }

    // A game, not a background job: no App Nap, no timer coalescing. NSProcessInfo beginActivityWithOptions:
    // user-initiated | latency-critical, held for the whole run.
    void HoldLatencyCriticalActivity()
    {
        using MsgId = id (*)(id, SEL);
        using MsgStr = id (*)(id, SEL, const char *);
        using MsgBegin = id (*)(id, SEL, unsigned long long, id);
        id info = ((MsgId)objc_msgSend)((id)objc_getClass("NSProcessInfo"), sel_registerName("processInfo"));
        id reason = ((MsgStr)objc_msgSend)((id)objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"), "Game");
        const unsigned long long kUserInitiated = 0x00FFFFFFull | (1ull << 20), kLatencyCritical = 0xFF00000000ull;
        id activity = info && reason ? ((MsgBegin)objc_msgSend)(info, sel_registerName("beginActivityWithOptions:reason:"),
                                                                 kUserInitiated | kLatencyCritical, reason) : nullptr;
        if (activity)
            ((MsgId)objc_msgSend)(activity, sel_registerName("retain"));
    }

    // NFSPC_TEST_SET (see the top of the file). Main thread.
    void TestSet(double now)
    {
        static const char *test_set = getenv("NFSPC_TEST_SET");
        static int test_next;
        static uint64_t test_last_ns;
        int test_i = 0;
        for (const char *p = test_set; p && *p; test_i++) {
            const bool rel = *p == '+', clock = *p == '@';
            const uint64_t at = strtoull(rel || clock ? p + 1 : p, nullptr, 10);
            const double at_s = clock ? atof(p + 1) : 0;
            const char *colon = strchr(p, ':'), *end = strchr(p, ';');
            if (!end) end = p + strlen(p);
            if (test_i == test_next && colon && colon < end &&
                (clock ? now >= at_s : rel ? host_ticks_ns() - test_last_ns >= at * 1000000ull : g_frames.load() >= at)) {
                test_next++;
                test_last_ns = host_ticks_ns();
                std::string kvs(colon + 1, end);
                for (size_t s = 0; s < kvs.size();) {
                    size_t c = kvs.find(',', s);
                    if (c == std::string::npos) c = kvs.size();
                    std::string kv = kvs.substr(s, c - s), k = kv.substr(0, kv.find('=')), v = kv.substr(kv.find('=') + 1);
                    if (k == "action")                   // an action row by its label (the presets, Reset Controls)
                        for (const OverlayOption &o : g_table)
                            if (o.action && v == o.label) {
                                fprintf(stderr, "[host] test: frame %llu action %s\n", g_frames.load(), o.label);
                                o.action();
                            }
                    for (const OverlayOption &o : g_table)
                        for (int i = 0; o.key && o.apply && i < o.n; i++)
                            if (k == o.key && v == o.values[i]) {
                                fprintf(stderr, "[host] test: frame %llu %s=%s\n", g_frames.load(), o.key, o.values[i]);
                                o.apply(i, 0);
                            }
                    s = c + 1;
                }
                break;
            }
            p = *end ? end + 1 : end;
        }
    }
}

// ================================================================ the C API

extern "C" {

uint64_t host_ticks_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}

void host_controls_info(const char *const (*rows)[3], int n)
{
    g_controls = rows;
    g_controls_n = n;
}

void host_test_race_time(double t)
{
    if (g_rsteps.empty() && g_rpsteps.empty())
        return;
    std::lock_guard<std::mutex> l(g_script_mu);
    static bool started;
    if (!started) {
        started = true;
        fprintf(stderr, "[host] race clock starts (launch + %.2f s)\n", g_wall_now - t);
    }
    g_race_t = t;
    while (g_rstep_at < g_rsteps.size() && g_rsteps[g_rstep_at].t <= t) {
        KeyEvent(g_rsteps[g_rstep_at].vk, 0, g_rsteps[g_rstep_at].down);
        g_rstep_at++;
    }
    bool pad = false;
    while (g_rpstep_at < g_rpsteps.size() && g_rpsteps[g_rpstep_at].t <= t) {
        VpadStep(g_rpsteps[g_rpstep_at++]);
        pad = true;
    }
    if (pad)
        SetJoy(PhysPad());
}

void host_sleep_ns(uint64_t ns)
{
    struct timespec t = { (time_t)(ns / 1000000000ull), (long)(ns % 1000000000ull) };
    nanosleep(&t, nullptr);
}

void host_set_fps_spot(float fx, float fy)
{
    g_fps_fx = fx;
    g_fps_fy = fy;
}

int host_headless(void) { return g_headless; }
uint64_t host_frames(void) { return g_frames.load(); }
void host_count_frame(void) { g_frames++; }

int host_init(const char *title)
{
    if (!g_root.empty())
        return 0;
    g_title = title && *title ? title : "Game";
    return MakeDirs(g_title.c_str()) ? 0 : -1;
}

const char *host_dir(const char *which)
{
    if (!which || g_root.empty()) return nullptr;
    if (!strcmp(which, "root")) return g_root.c_str();
    if (!strcmp(which, "player")) return g_player.c_str();
    if (!strcmp(which, "save")) return g_save.c_str();
    if (!strcmp(which, "logs")) return g_logs.c_str();
    return nullptr;
}

int host_add_option(const OverlayOption *opt)
{
    if (g_started || !opt)
        return -1;
    g_user.push_back(*opt);
    return 0;
}

void host_set_about(const char *const *lines) { g_about_extra = lines; }

// ---- picture (game thread)
void host_set_mode(int w, int h, int bpp)
{
    (void)bpp;
    g_mode_w = w > 0 ? w : 1;
    g_mode_h = h > 0 ? h : 1;
}

void host_present_rgba(const uint32_t *px, int w, int h, int pitch, float aspect)
{
    if (!px || w <= 0 || h <= 0)
        return;
    {
        std::lock_guard<std::mutex> l(g_fm);
        g_latest.resize((size_t)w * h);
        for (int y = 0; y < h; y++)
            memcpy(&g_latest[(size_t)y * w], px + (size_t)y * pitch, (size_t)w * 4);
        g_lw = w;
        g_lh = h;
        g_laspect = aspect > 0 ? aspect : 4.0f / 3.0f;
        g_fresh = true;
    }
    g_frames++;
    // NFSPC_SHOT_RANGE=a-b (with NFSPC_SHOT): every presented frame from a to b, written as it is presented (CPU frames)
    static long long range_lo = -2, range_hi = -1;
    if (range_lo == -2) {
        range_lo = -1;
        if (getenv("NFSPC_SHOT_RANGE") && getenv("NFSPC_SHOT"))
            sscanf(getenv("NFSPC_SHOT_RANGE"), "%lld-%lld", &range_lo, &range_hi);
    }
    const long long n = (long long)g_frames.load();
    if (range_lo >= 0 && n >= range_lo && n <= range_hi) {
        char name[1300];
        snprintf(name, sizeof name, getenv("NFSPC_SHOT"), (int)n);
        WriteShot(name);
    }
}

void host_present8(const uint8_t *px, int pitch, const uint32_t pal[256])
{
    const int fw = g_mode_w, fh = g_mode_h;
    g_conv.resize((size_t)fw * fh);
    for (int y = 0; y < fh; y++)
        for (int x = 0; x < fw; x++)
            g_conv[(size_t)y * fw + x] = pal[px[y * pitch + x]];
    host_present_rgba(g_conv.data(), fw, fh, fw, 4.0f / 3.0f);
}

void host_present16(const uint16_t *px, int pitch, int r5g6b5)
{
    const int fw = g_mode_w, fh = g_mode_h;
    g_conv.resize((size_t)fw * fh);
    for (int y = 0; y < fh; y++) {
        const uint16_t *row = (const uint16_t *)((const uint8_t *)px + y * pitch);
        for (int x = 0; x < fw; x++) {
            uint32_t v = row[x], r, g, b;
            if (r5g6b5) { r = v >> 11 & 31; g = v >> 5 & 63; b = v & 31; g = g << 2 | g >> 4; }
            else { r = v >> 10 & 31; g = v >> 5 & 31; b = v & 31; g = g << 3 | g >> 2; }
            r = r << 3 | r >> 2;
            b = b << 3 | b >> 2;
            g_conv[(size_t)y * fw + x] = r | g << 8 | b << 16 | 0xff000000u;
        }
    }
    host_present_rgba(g_conv.data(), fw, fh, fw, 4.0f / 3.0f);
}

// ---- input
void host_on_key(host_key_fn fn) { g_key_cb = fn; }
volatile uint64_t host_probe_key_ns;
int host_key_down(int vk) { return vk >= 0 && vk < 256 && g_keys[vk].load(); }
void host_on_mouse(host_mouse_fn fn) { g_mouse_cb = fn; }
void host_pad_pointer(int (*active)(void)) { g_ptr_active = active; }
void host_pad_key(int button, int vk) { if (button >= 0 && button < HOST_PAD_COUNT) g_pad_keys[button] = vk; }

void host_joystick(int index, HostJoy *out)
{
    std::lock_guard<std::mutex> l(g_pm);
    *out = index == 0 ? g_joy : HostJoy{};
}

void host_rumble(int index, float low, float high, int ms)
{
    static const bool trace = getenv("NFSPC_RUMBLE_TRACE") != nullptr;
    if (trace)
        fprintf(stderr, "[host] rumble %.2f %.2f %d ms%s\n", low, high, ms, s_rumble.load() ? "" : " (Vibration Off)");
    if (!s_rumble.load())
        low = high = 0;
    if (index == 0 && g_pad)
        SDL_RumbleGamepad(g_pad, (Uint16)(low * 65535), (Uint16)(high * 65535), (Uint32)ms);
}

// ---- audio
void host_audio_start(host_mix_fn fn, void *user)
{
    static bool started;
    g_mix = fn;
    g_mix_user = user;
    if (g_headless && !started) {
        started = true;
        pthread_t t;
        pthread_create(&t, nullptr, NullAudio, nullptr);
        pthread_detach(t);
        g_audio_period = 441;
    }
    if (g_headless || g_astream)
        return;
    SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 44100 };
    // a short device period (256 frames, 5.8 ms): the mixer is pulled in small steps, so a game that writes its
    // stream just ahead of the play cursor (Porsche Unleashed: 30 ms) is never overtaken by one large pull (1024
    // frames by default: the last lap of its ring was heard again, an echo). The device may give another size.
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "256");
    g_astream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, AudioCb, nullptr);
    if (g_astream) {
        SDL_AudioSpec dev; int frames = 0;
        if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(g_astream), &dev, &frames))
        {
            fprintf(stderr, "[host] audio device %d Hz, %d frames a period\n", dev.freq, frames);
            g_audio_period = frames > 0 && dev.freq > 0 ? (int)((int64_t)frames * 44100 / dev.freq) : 1024;
        } else g_audio_period = 1024;
        SDL_ResumeAudioStreamDevice(g_astream);
    }
    else
        fprintf(stderr, "[host] no audio: %s\n", SDL_GetError());
}

int host_audio_period(void) { return g_audio_period.load(); }

// ---- the overlay's host part (main thread)
void overlay_host_fullscreen(int on)
{
    fprintf(stderr, "[host] full screen %s\n", on ? "on" : "off");
    SDL_SetWindowFullscreen(g_window, on != 0);
}
void overlay_host_quit(void) { g_quitting = 1; }

const OverlayOption *overlay_game_options(int *count)
{
    *count = (int)g_table.size();
    return g_table.data();
}

const char *overlay_game_title(void) { return g_title.c_str(); }

const char *const *overlay_game_about(void)
{
    static std::vector<const char *> lines;
    if (lines.empty()) {
        static const char *const own[] = {
            "Free software under the GPL-3.0-or-later, with no warranty. See NOTICE for the projects it is built on.",
            "Unofficial fan project. Your own copy of the game, built on your Mac.",
        };
        static std::string head = g_title + " for Mac v" NFSPC_PORT_VERSION " (" NFSPC_PORT_COMMIT "), built " __DATE__ ", macOS arm64";
        lines.push_back(head.c_str());
        for (const char *l : own)
            lines.push_back(l);
        for (const char *const *e = g_about_extra; e && *e; e++)
            lines.push_back(*e);
        lines.push_back(nullptr);
    }
    return lines.data();
}

// ---- run
void host_quit(int code)
{
    g_quit_code = code;
    g_quitting = 1;
    if (g_headless)
        exit(code);
}

int host_run(int (*game_main)(void *), void *arg, const char *title)
{
    g_headless = getenv("NFSPC_HEADLESS") && atoi(getenv("NFSPC_HEADLESS"));
    if (host_init(title) != 0) {
        fprintf(stderr, "[host] cannot make the player folder\n");
        return 1;
    }
    const double seconds = getenv("NFSPC_SECONDS") && *getenv("NFSPC_SECONDS") != 'F' ? atof(getenv("NFSPC_SECONDS")) : 0;
    const long long frames_end = getenv("NFSPC_SECONDS") && *getenv("NFSPC_SECONDS") == 'F' ? atoll(getenv("NFSPC_SECONDS") + 1) : 0;
    if (!g_headless) {
        for (const char *v : { "NFSPC_SHOT", "NFSPC_WAV", "NFSPC_OVERLAY_SHOT", "NFSPC_DUMP_SURFACES" })
            AbsoluteEnv(v);
        RedirectLog();
        if (chdir(g_player.c_str()) != 0)
            fprintf(stderr, "[host] cannot enter %s\n", g_player.c_str());
    }
    fprintf(stderr, "[host] %s, player folder %s%s\n", g_title.c_str(), g_root.c_str(), g_headless ? " (headless)" : "");
    if (!g_migrate_note.empty())
        fprintf(stderr, "%s\n", g_migrate_note.c_str());
    const char *shot = getenv("NFSPC_SHOT");
    double shot_at[64];
    long long shot_frame[64];           // F<n>: when the game has presented n frames (else -1: by time)
    int nshots = 0;
    for (const char *p = getenv("NFSPC_SHOT_AT") ? getenv("NFSPC_SHOT_AT") : "10"; p && *p && nshots < 64;) {
        shot_frame[nshots] = *p == 'F' ? atoll(p + 1) : -1;
        shot_at[nshots++] = *p == 'F' ? 0 : atof(p);
        p = strchr(p, ',');
        if (p) p++;
    }
    ParseKeys(getenv("NFSPC_KEYS"));
    ParsePad(getenv("NFSPC_PAD"));
    g_started = true;
    LoadControls();
    BuildTable();
    if (!g_headless)
        overlay_settings_load();        // settings.ini in player/: before the window and the game
    StateFromEnv();                     // headless test runs take the rows from the environment too
    PollPad();
    if (!g_headless) {
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        SDL_SetHint(SDL_HINT_APP_NAME, g_title.c_str());
        HoldLatencyCriticalActivity();
    }
    if (!SDL_Init(g_headless ? 0 : SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        fprintf(stderr, "[host] SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    if (!g_headless) {
        OpenFirstPad();                         // before the game starts: it looks for joysticks once, at boot
        PollPad();
        SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
        if (EnvChoice("NFSPC_FULLSCREEN", k01, 2, 0))
            flags |= SDL_WINDOW_FULLSCREEN;
        int win_w = 1280, win_h = 960;
        if (const char *ws = getenv("NFSPC_WINDOW_SIZE"))
            if (sscanf(ws, "%dx%d", &win_w, &win_h) != 2 || win_w < 320 || win_h < 240)
                win_w = 1280, win_h = 960;
        g_window = SDL_CreateWindow(g_title.c_str(), win_w, win_h, flags);
        if (!g_window) {
            fprintf(stderr, "[host] window: %s\n", SDL_GetError());
            return 1;
        }
        if (!vkr_init(g_window)) {
            fprintf(stderr, "[host] Vulkan (MoltenVK) did not start\n");
            if (!getenv("NFSPC_SECONDS"))
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, g_title.c_str(), "Vulkan (MoltenVK) did not start. See the log.",
                                         g_window);
            return 1;
        }
        overlay_init(g_window);
    }

    pthread_t th;
    static GameStart g;
    g.fn = game_main;
    g.arg = arg;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 8u << 20);
    // the game's loop is as latency-critical as the Glide raster workers (USER_INTERACTIVE): at a lower class they
    // took its cores at 3x-4x and the race fell behind real time
    pthread_attr_set_qos_class_np(&at, QOS_CLASS_USER_INTERACTIVE, 0);
    pthread_create(&th, &at, GameThread, &g);
    const uint64_t t0 = host_ticks_ns();
    uint64_t fps_t = t0, fps_n = 0, mouse_t = t0;
    double fps = 0;
    bool cursor_shown = true;
    int shot_done = 0;
    char shot_name[1024];
    while (!g_quitting.load()) {
        const double now = (double)(host_ticks_ns() - t0) / 1e9;
        while (g_step_at < g_steps.size() &&
               (g_steps[g_step_at].frames ? (double)g_frames.load() >= g_steps[g_step_at].t : g_steps[g_step_at].t <= now)) {
            if (getenv("NFSPC_KEYS_LOG"))
                fprintf(stderr, "[host] key %d %s at %.2f s, frame %llu\n", g_steps[g_step_at].vk,
                        g_steps[g_step_at].down ? "down" : "up", now, g_frames.load());
            const KeyStep &ks = g_steps[g_step_at];
            if (ks.vk < 0) {
                if (g_mouse_cb) g_mouse_cb(ks.mx, ks.my, -2 - ks.vk, ks.down);
            } else
                KeyEvent(ks.vk, 0, ks.down);
            g_step_at++;
        }
        {
            std::lock_guard<std::mutex> l(g_script_mu);
            g_wall_now = now;
            while (g_pstep_at < g_psteps.size() && g_psteps[g_pstep_at].t <= now)
                VpadStep(g_psteps[g_pstep_at++]);
        }
        if (seconds > 0 && now >= seconds)
            break;
        if (frames_end > 0 && (long long)g_frames.load() >= frames_end)
            break;
        if (shot && shot_done < nshots && (shot_frame[shot_done] >= 0 ? (long long)g_frames.load() >= shot_frame[shot_done]
                                                                       : now >= shot_at[shot_done])) {
            snprintf(shot_name, sizeof shot_name, shot, shot_done);
            WriteShot(shot_name);
            shot_done++;
        }
        if (g_headless) {
            PollPad();
            host_sleep_ns(5000000);
            continue;
        }

        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
                mouse_t = host_ticks_ns();
            if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                g_quitting = 1;
                continue;
            }
            if (e.type == SDL_EVENT_GAMEPAD_ADDED) {
                OpenPad(e.gdevice.which);
                continue;
            }
            if (e.type == SDL_EVENT_GAMEPAD_REMOVED) {
                if (g_pad && SDL_GetGamepadID(g_pad) == e.gdevice.which) {
                    SDL_CloseGamepad(g_pad);
                    g_pad = nullptr;
                    fprintf(stderr, "[host] gamepad removed: the game reads it at rest until one is back\n");
                    OpenFirstPad();             // another pad that is still there
                }
                continue;
            }
            if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat &&
                ((e.key.scancode == SDL_SCANCODE_F && (e.key.mod & SDL_KMOD_GUI)) ||
                 ((e.key.scancode == SDL_SCANCODE_RETURN || e.key.scancode == SDL_SCANCODE_KP_ENTER) && (e.key.mod & SDL_KMOD_ALT)))) {
                overlay_host_fullscreen(!(SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN));
                continue;
            }
            if (overlay_event(&e))
                continue;
            if ((e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) || e.type == SDL_EVENT_KEY_UP) {
                int sc, vk = VkOf(e.key.scancode, &sc);
                if (e.type == SDL_EVENT_KEY_DOWN && vk == 0x0d && (e.key.mod & SDL_KMOD_GUI))
                    continue;
                KeyEvent(vk, sc, e.type == SDL_EVENT_KEY_DOWN);
            } else if (e.type == SDL_EVENT_MOUSE_MOTION) {
                MouseEvent(e.motion.x, e.motion.y, -1, 0);
            } else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                int b = e.button.button == SDL_BUTTON_LEFT ? 0 : e.button.button == SDL_BUTTON_RIGHT ? 1 : -2;
                if (b >= 0)
                    MouseEvent(e.button.x, e.button.y, b, e.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
            } else if ((e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP) && g_pad &&
                       SDL_GetGamepadID(g_pad) == e.gbutton.which) {
                PollPad();                      // the menu keys of the remapped buttons (SetJoy)
            }
        }
        overlay_main_tick();
        if (g_open_saves.exchange(0))
            OpenFolder(g_save);
        // The mouse pointer shows while it moves or the menu is open; 2 s still: hidden.
        const bool want_cursor = overlay_is_open() || host_ticks_ns() - mouse_t < 2000000000ull;
        if (want_cursor != cursor_shown) {
            want_cursor ? SDL_ShowCursor() : SDL_HideCursor();
            cursor_shown = want_cursor;
        }
        PollPad();
        TestSet(now);

        // the newest frame, if the game made one since the last refresh
        bool fresh = false;
        {
            std::lock_guard<std::mutex> l(g_fm);
            if (g_fresh) {
                std::swap(g_front, g_latest);
                g_fw_ = g_lw;
                g_fh_ = g_lh;
                g_faspect = g_laspect;
                g_fresh = false;
                fresh = true;
            }
        }
        const uint64_t tn = host_ticks_ns();
        if (tn - fps_t >= 500000000ull) {       // the game's frames per second, twice a second
            const unsigned long long n = g_frames.load();
            fps = (double)(n - fps_n) * 1e9 / (double)(tn - fps_t);
            static const bool fps_log = getenv("NFSPC_FPS_LOG") != nullptr;
            if (fps_log)
                fprintf(stderr, "[host] %.1f fps\n", fps);
            fps_n = n;
            fps_t = tn;
        }
        char fps_text[32] = "";
        if (s_fps.load())
            snprintf(fps_text, sizeof fps_text, "%.1f FPS", fps);
        VkrParams p = {};
        p.aspect = s_aspect; p.filter = s_filter; p.crt = s_crt; p.vsync = s_vsync; p.sharpen = s_sharpen;
        p.bloom = s_bloom; p.color = s_color; p.display_aspect = g_faspect; p.base_h = g_mode_h;
        p.text = fps_text[0] ? fps_text : nullptr;
        p.text_fx = g_fps_fx;
        p.text_fy = g_fps_fy;
        p.fxaa = s_fxaa; p.vignette = s_vignette; p.chroma = s_chroma; p.grain = s_grain; p.deband = s_deband;
        p.flare = s_flare;
        p.brightness = s_bright - 3; p.contrast = s_contrast - 3; p.saturation = s_sat - 3; p.gamma = s_gamma - 3;
        if (g_fh_ > 0 && p.base_h > g_fh_)
            p.base_h = 0;               // a frame smaller than the mode (not the game's picture): its own height
        vkr_frame(fresh ? g_front.data() : nullptr, g_fw_, g_fh_, g_fw_, p);
        if (!s_vsync.load())
            SDL_Delay(1);               // no vsync: do not spin
    }
    if (shot && !shot_done) {
        snprintf(shot_name, sizeof shot_name, shot, 0);
        WriteShot(shot_name);
    }
    fprintf(stderr, "[host] %llu frames presented\n", g_frames.load());
    fflush(stderr);
    if (!g_headless)
        vkr_shutdown();
    SDL_Quit();
    exit(g_quit_code);
}

}   // extern "C"
