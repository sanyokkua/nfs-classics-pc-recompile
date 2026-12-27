// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// The settings every PC port has, because they act only on this host, and the table the menu shows. Original or off first.
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/overlay_core.h"
#include "host_int.h"
#include "overlay.h"

HostSettings host_settings;

namespace
{
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

std::vector<OverlayRow> g_game, g_table;
bool g_built;

const char *const OFF_ON[] = { "Off", "On" }, *const ZERO_ONE[] = { "0", "1" };
const char *const LEVEL[] = { "Off", "Low", "Medium", "High" }, *const LEVEL_V[] = { "0", "1", "2", "3" };
const char *const STEP[] = { "-3", "-2", "-1", "0 (Original)", "+1", "+2", "+3" };
const char *const STEP_V[] = { "-3", "-2", "-1", "0", "1", "2", "3" };
const char *const PERCENT[] = { "0%", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%" };
const char *const PERCENT_V[] = { "0", "10", "20", "30", "40", "50", "60", "70", "80", "90", "100" };

const char *const DISPLAY[] = { "Window", "Full Screen" };
void set_display(int c, int at_start) { if (!at_start) overlay_request(c ? OVERLAY_REQ_FULLSCREEN_ON : OVERLAY_REQ_FULLSCREEN_OFF, ""); }
const char *const ASPECT[] = { "Keep Shape", "Stretch", "Integer Scale" }, *const ASPECT_V[] = { "4:3", "stretch", "integer" };
const char *const FILTER[] = { "Nearest", "Bilinear", "Sharp Bilinear" }, *const FILTER_V[] = { "nearest", "bilinear", "sharp" };
const char *const CORNER[] = { "Top left", "Top right", "Bottom left", "Bottom right" };
const char *const CORNER_V[] = { "top_left", "top_right", "bottom_left", "bottom_right" };
const char *const SIZE[] = { "Small", "Medium", "Large" }, *const SIZE_V[] = { "small", "medium", "large" };
int fps_shown() { return host_settings.fps; }
const char *const COLOR[] = { "Original", "Vivid", "Warm", "Cool", "Cinematic" };
const char *const COLOR_V[] = { "original", "vivid", "warm", "cool", "cinematic" };
const char *const CRT[] = { "Off", "Scanlines", "CRT (scanlines and mask)" }, *const CRT_V[] = { "0", "1", "2" };

const char *const STICK[] = { "Off", "5%", "10%", "12%", "15%", "20%", "25%" }, *const STICK_V[] = { "0", "5", "10", "12", "15", "20", "25" };
const char *const TRIGGER[] = { "Off", "5%", "8%", "10%", "15%", "20%", "25%" }, *const TRIGGER_V[] = { "0", "5", "8", "10", "15", "20", "25" };
void set_stick_dead(int c, int) { host_settings.stick_dead = atoi(STICK_V[c]); }
void set_trigger_dead(int c, int) { host_settings.trigger_dead = atoi(TRIGGER_V[c]); }
template <std::atomic<int> HostSettings::*FIELD, int SCALE = 1, int FIRST = 0> void set(int c, int) { host_settings.*FIELD = c * SCALE + FIRST; }
void set_rumble(int c, int) { host_settings.rumble = c; if (!c) host_rumble(0, 0, 0, 0); }

// The presets: rows and values, set as if chosen in the menu. A row the game does not have is left out.
const char *const REMASTER[][2] = { { "SHARPEN", "1" }, { "BLOOM", "1" }, { "DEBANDING", "1" }, { "FXAA", "0" }, { "COLOR", "original" },
                                    { "VIGNETTE", "0" }, { "LENS_FLARE", "0" }, { "CHROMATIC_ABERRATION", "0" }, { "FILM_GRAIN", "0" },
                                    { "CRT", "0" }, { "ANISOTROPIC", "8" }, { "MSAA", "4" }, { "CUTOUT_EDGES", "1" } };
const char *const ORIGINAL[][2] = { { "SHARPEN", "0" }, { "BLOOM", "0" }, { "DEBANDING", "0" }, { "FXAA", "0" }, { "COLOR", "original" },
                                    { "BRIGHTNESS", "0" }, { "CONTRAST", "0" }, { "SATURATION", "0" }, { "GAMMA", "0" }, { "WARMTH", "0" },
                                    { "VIGNETTE", "0" }, { "LENS_FLARE", "0" }, { "CHROMATIC_ABERRATION", "0" }, { "FILM_GRAIN", "0" },
                                    { "CRT", "0" }, { "ANISOTROPIC", "1" }, { "MSAA", "1" }, { "CUTOUT_EDGES", "0" } };
template <size_t N> void preset(const char *const (&rows)[N][2])
{
    for (const auto &r : rows) settings_choose((std::string(PC_PREFIX "_") + r[0]).c_str(), r[1]);
}
void apply_remaster() { preset(REMASTER); }
void apply_original() { preset(ORIGINAL); }

OverlayRow row(int section, const char *group, const char *label, const char *what, const char *see, const char *risk,
               const char *const *choices, const char *const *values, int n, int def, const char *key, void (*apply)(int, int))
{
    OverlayRow r = {};
    r.section = section; r.group = group; r.label = label; r.what = what; r.see = see; r.risk = risk;
    r.choices = choices; r.values = values; r.n = n; r.def = def; r.key = key; r.apply = apply;
    return r;
}
OverlayRow action(const char *label, const char *what, const char *see, const char *risk, void (*run)())
{
    OverlayRow r = {};
    r.section = OV_GRAPHICS; r.group = "Presets"; r.label = label; r.what = what; r.see = see; r.risk = risk;
    r.action = run; r.action_label = "Apply";
    return r;
}

const OverlayRow *find(const char *key)
{
    for (const OverlayRow &r : g_table)
        if (r.key && !strcmp(r.key, key)) return &r;
    return nullptr;
}

void folders(OverlayPaths *p)
{
    static const std::string game = pc_env("GAME_DIR") ? pc_env("GAME_DIR") : player_root + "/game";
    static const std::string saves = pc_env("SAVE_DIR") ? pc_env("SAVE_DIR") : player_save;
    p->game = game.c_str(); p->saves = saves.c_str(); p->logs = player_logs.c_str();
}
}   // namespace

int host_add_row(const OverlayRow *r)
{
    if (g_built || !r) return -1;
    g_game.push_back(*r);
    return 0;
}

void settings_build()
{
    using S = HostSettings;
    g_built = true;
    auto &t = g_table;
    const auto game_rows = [&](int section) { for (const OverlayRow &r : g_game) if (r.section == section) t.push_back(r); };
    const auto level = [](const char *label, const char *what, const char *see, const char *risk, const char *key, void (*apply)(int, int)) {
        return row(OV_GRAPHICS, "Effects", label, what, see, risk, LEVEL, LEVEL_V, 4, 0, key, apply);
    };
    const auto step = [](const char *label, const char *what, const char *see, const char *key, void (*apply)(int, int)) {
        return row(OV_GRAPHICS, "Colors", label, what, see, "Far from 0, light or dark detail is lost.", STEP, STEP_V, 7, 3, key, apply);
    };
    t = {
        row(OV_GRAPHICS, "Display", "Display mode", "Shows the game in a window or on the whole screen.", "Full Screen covers the whole display.",
            "None. Cmd+F also switches.", DISPLAY, ZERO_ONE, 2, 0, PC_VAR("FULLSCREEN"), set_display),
        row(OV_GRAPHICS, "Display", "Picture in the window", "How the game's picture fills the window.",
            "Keep Shape: undistorted, with bars where the shapes differ. Integer Scale: a whole multiple of the game's size.",
            "Stretch distorts the picture.", ASPECT, ASPECT_V, 3, 0, PC_VAR("ASPECT"), set<&S::aspect>),
        row(OV_GRAPHICS, "Display", "Scaling Filter", "How the picture is enlarged to the window.",
            "Nearest: hard pixels. Bilinear: smooth. Sharp Bilinear: clear pixels with smooth edges.", "None.", FILTER, FILTER_V, 3, 1,
            PC_VAR("FILTER"), set<&S::filter>),
        row(OV_GRAPHICS, "Display", "VSync", "Shows each picture only when the screen is ready for it.",
            "On: no torn pictures. Off: a line may run across the picture in fast turns.", "Off answers the controls a little sooner.",
            OFF_ON, ZERO_ONE, 2, 1, PC_VAR("VSYNC"), set<&S::vsync>),
        row(OV_GRAPHICS, "Display", "Show FPS", "Shows two numbers in a corner: the game's pictures each second, and the slowest of that second in milliseconds.",
            "Small numbers with a dark outline.", "None.", OFF_ON, ZERO_ONE, 2, 0, PC_VAR("FPS_COUNTER"), set<&S::fps>),
        row(OV_GRAPHICS, "Display", "FPS Corner", "Chooses the corner for the two numbers.", "The numbers move there.", "They can cover a gauge of the race.",
            CORNER, CORNER_V, 4, 0, PC_VAR("FPS_CORNER"), set<&S::fps_corner>),
        row(OV_GRAPHICS, "Display", "FPS Size", "Chooses how big the two numbers are.", "Small is the least in the way. Large is easy to read from a distance.",
            "None.", SIZE, SIZE_V, 3, 1, PC_VAR("FPS_SIZE"), set<&S::fps_size>),
    };
    for (OverlayRow &r : t)
        if (!strcmp(r.label, "FPS Corner") || !strcmp(r.label, "FPS Size")) r.visible = fps_shown;
    game_rows(OV_GRAPHICS);
    const OverlayRow effects[] = {
        row(OV_GRAPHICS, "Effects", "Post Anti-Aliasing (FXAA)", "Smooths jagged edges in the finished picture.", "Softer stair steps everywhere.",
            "Fine text gets a little softer.", OFF_ON, ZERO_ONE, 2, 0, PC_VAR("FXAA"), set<&S::fxaa>),
        level("Sharpening", "Brings back detail that enlarging softens.", "Crisper textures and edges.", "High can look harsh.", PC_VAR("SHARPEN"), set<&S::sharpen>),
        level("Bloom", "A soft glow around bright parts.", "Sky, lights and sun on the road glow.", "High washes out a bright sky.", PC_VAR("BLOOM"), set<&S::bloom>),
        level("Debanding", "Smooths the steps in skies and dark gradients.", "Even skies instead of stripes.", "Very fine texture can get softer.", PC_VAR("DEBANDING"), set<&S::deband>),
        level("Vignette", "Darkens the corners like a camera lens.", "The picture's corners.", "Gauges in the corners get darker too.", PC_VAR("VIGNETTE"), set<&S::vignette>),
        level("Lens Flare", "Ghosts and a halo from bright lights and the sun.", "Colored spots across the picture.", "The original has none.", PC_VAR("LENS_FLARE"), set<&S::flare>),
        level("Chromatic Aberration", "Splits red and blue a little, like a cheap lens.", "Colored edges near the sides.", "Text at the sides gets less clear.", PC_VAR("CHROMATIC_ABERRATION"), set<&S::chromatic>),
        level("Film Grain", "Fine moving noise, like film.", "Strongest in the middle tones.", "Hides fine detail.", PC_VAR("FILM_GRAIN"), set<&S::grain>),
        row(OV_GRAPHICS, "Effects", "CRT Effect", "Looks like a tube monitor.", "Dark lines between the picture's lines; with the mask also darker corners.",
            "The picture gets darker.", CRT, CRT_V, 3, 0, PC_VAR("CRT"), set<&S::crt>),
        row(OV_GRAPHICS, "Colors", "Picture Look", "Ready-made colors for the whole picture.",
            "Original: the game's colors. Vivid lifts dull ones, Warm and Cool shift the balance, Cinematic adds a soft film curve.", "None.",
            COLOR, COLOR_V, 5, 0, PC_VAR("COLOR"), set<&S::color>),
        step("Brightness", "Makes the picture lighter or darker.", "The whole picture, at once.", PC_VAR("BRIGHTNESS"), set<&S::brightness, 1, -3>),
        step("Contrast", "The difference between light and dark.", "The whole picture, at once.", PC_VAR("CONTRAST"), set<&S::contrast, 1, -3>),
        step("Saturation", "How strong the colors are.", "-3 is close to black and white.", PC_VAR("SATURATION"), set<&S::saturation, 1, -3>),
        step("Gamma", "The brightness of the middle tones; black and white stay.", "The whole picture, at once.", PC_VAR("GAMMA"), set<&S::gamma, 1, -3>),
        step("Warmth", "Moves the colors towards orange or blue.", "Above 0 warmer, like evening light; below 0 colder.", PC_VAR("WARMTH"), set<&S::warmth, 1, -3>),
        action("Remaster Preset", "Sets the rows that make the picture finer without changing its look.",
               "Sharpening, Bloom and Debanding Low; with 3D card graphics also 8x filtering, 4x MSAA and smooth cut-out edges.",
               "Your own choices in these rows are replaced.", apply_remaster),
        action("Original Look", "Turns every picture effect off again.", "The game's own picture. Resolution and shape stay.",
               "Your own choices in these rows are replaced.", apply_original),
    };
    t.insert(t.end(), effects, effects + COUNT(effects));
    t.push_back(row(OV_SOUND, "Volume", "Master Volume", "The whole game's sound, before the Mac's volume.", "All sound, at once.", "None.", PERCENT, PERCENT_V, 11, 10,
                    PC_VAR("VOLUME"), set<&S::volume, 10>));
    t.push_back(row(OV_SOUND, "Volume", "Mute", "Silences the game; the volume stays as it is.", "All sound, at once.", "None.", OFF_ON, ZERO_ONE, 2, 0,
                    PC_VAR("MUTE"), set<&S::mute>));
    t.push_back(row(OV_SOUND, "Volume", "Mute in Background", "Turns the sound off while another app is in front.", "Silence when you switch away; the sound is back when you return.",
                    "The game itself goes on: pause it first.", OFF_ON, ZERO_ONE, 2, 0, PC_VAR("MUTE_BACKGROUND"), set<&S::mute_background>));
    game_rows(OV_SOUND);
    for (const OverlayRow &r : controls_rows()) t.push_back(r);
    t.push_back(row(OV_CONTROLS, "Vibration", "Vibration", "The controller shakes when the game asks for it.", "The controller, at once.", "None.", OFF_ON, ZERO_ONE,
                    2, 1, PC_VAR("RUMBLE"), set_rumble));
    t.push_back(row(OV_CONTROLS, "Dead zones", "Stick Dead Zone", "Ignores small stick movements around the middle.", "Higher stops drift from a worn stick.",
                    "Too high makes steering feel slow. Off can drift.", STICK, STICK_V, COUNT(STICK), 3, PC_VAR("DEAD_ZONE"), set_stick_dead));
    t.push_back(row(OV_CONTROLS, "Dead zones", "Trigger Dead Zone", "Ignores the first bit of the way of both triggers.", "Higher helps with a trigger that never comes fully to rest.",
                    "Too high: a light press does nothing.", TRIGGER, TRIGGER_V, COUNT(TRIGGER), 2, PC_VAR("TRIGGER_DEAD_ZONE"), set_trigger_dead));
    game_rows(OV_CONTROLS);
    game_rows(OV_TWEAKS);
    game_rows(OV_OTHER);
}

void settings_choose(const char *key, const char *value)
{
    if (const OverlayRow *r = find(key))
        for (int i = 0; i < r->n; i++)
            if (value == (r->values ? std::string(r->values[i]) : std::to_string(i))) {
                if (ov::row_value(r) != i) ov::row_choose(r, i);
                return;
            }
}

bool settings_action(const char *label)
{
    for (const OverlayRow &r : g_table)
        if (r.action && !strcmp(r.label, label)) { r.action(); return true; }
    return false;
}

int settings_value(const char *key)
{
    const OverlayRow *r = find(key);
    return r ? ov::row_value(r) : 0;
}

// ---- what the menu asks for
const OverlayRow *overlay_game_rows(int *n) { *n = (int)g_table.size(); return g_table.data(); }
const OverlayControl *overlay_game_controls(int *n) { return controls_list(n); }
const char *const *overlay_game_about(void) { return nullptr; }
const OverlayGameInfo *overlay_game_info(void)
{
    static const OverlayGameInfo info = { player_title.c_str(), "Windows PC", OV_PAD_X360, folders, 0 };
    return &info;
}
