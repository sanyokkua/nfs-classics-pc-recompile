// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// Keyboard, mouse and controller as a Windows game sees them, the player's own layout (controls.ini) and the test scripts.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <utility>

#include "core/overlay_core.h"
#include "host_int.h"
#include "overlay.h"

volatile uint64_t host_probe_key_ns;

namespace
{
std::atomic<unsigned char> g_keys[256];
host_key_fn g_key_cb;

int VkOf(SDL_Scancode s, int *sc);

// The player's maps (see "remapping" below).
enum { SRC_LT = HOST_PAD_LT, SRC_RT = HOST_PAD_RT, SRC_COUNT = HOST_PAD_SLOTS };
std::atomic<int> g_pad_map[SRC_COUNT];      // slot -> the physical source that feeds it
std::atomic<int> g_stick_swap{ 0 };         // 1: the right stick is the game's left one and back
std::atomic<int> g_key_map[256];            // physical virtual-key -> the virtual-key the game gets
std::mutex g_map_mu;                        // writers (the overlay's thread, start-up)

// A key as the game gets it (already remapped: pad menu keys, or KeyEvent's result).
// PC_INPUT_LOG=1: every key and pad change the game receives (after the Controls map), with the race time
// (test: a remapped script must give the game the same input as the plain one)
double g_race_t = -1;
const bool g_input_log = pc_env("INPUT_LOG") != nullptr;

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
    static const bool probe = pc_env("LATENCY_PROBE") != nullptr;
    if (probe && down) host_probe_key_ns = host_ticks_ns();
    if (g_input_log)
        fprintf(stderr, "[input] race %.2f key %d %s\n", g_race_t, vk, down ? "down" : "up");
    if (g_key_cb)
        g_key_cb(vk, sc, down);
}

// A key the player pressed (or a scripted one): through the player's key map. The key up goes to the key the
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
    if (!g_mouse_cb || overlay_input_blocked() || !window_picture_rect(r))
        return;
    const float d = SDL_GetWindowPixelDensity(g_window) > 0 ? SDL_GetWindowPixelDensity(g_window) : 1.0f;
    int fw, fh;
    window_mode(&fw, &fh);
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
// U<key>:<x>:<y>:<rrggbb> waits until that pixel of the game's picture has had this colour for 0.7 s and presses the key (0: none) every
// 1.5 s until then: which screen is up decides, not the time. +<seconds> counts from the end of the last such wait.
struct KeyStep { double t; int vk, down; bool frames; int mx, my; bool rel, wait; uint32_t rgb; };   // vk -1: a mouse step (mx, my, button down)
std::vector<KeyStep> g_steps, g_rsteps;
size_t g_step_at, g_rstep_at;
std::mutex g_script_mu;
double g_wall_now;                           // seconds since launch (the host loop's clock, for the log)

void ParseKeys(const char *s)
{
    while (s && *s && g_steps.size() < 256) {
        KeyStep k = {};
        const bool race = *s == 'R';
        k.frames = *s == 'F';
        k.rel = *s == '+';
        k.wait = *s == 'U' && sscanf(s + 1, "%i:%d:%d:%x", &k.vk, &k.mx, &k.my, &k.rgb) == 4;
        int mb;
        if (k.wait)
            g_steps.push_back(k);
        else if (sscanf(s + (race || k.frames), "%lf:m:%d:%d:%d:%d", &k.t, &k.mx, &k.my, &mb, &k.down) == 5) {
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
SDL_Gamepad *g_pads[2];                      // opened and closed on the main thread
int g_ports = 1;                             // host_pad_ports
std::mutex g_pad_mu;                         // held for that, and while the game thread rumbles it
std::mutex g_pm;
HostJoy g_joy, g_joy2;
int g_pad_keys[HOST_PAD_COUNT];

// stick pair -> 0..65535 each, radial dead zone (Stick Dead Zone, 12 %): exactly 32768 at rest (games compare the centre)
void Stick(int ax, int ay, uint32_t *ox, uint32_t *oy)
{
    float x = ax / 32767.0f, y = ay / 32767.0f, m = sqrtf(x * x + y * y), dz = host_settings.stick_dead / 100.0f;
    if (m <= dz) { *ox = *oy = 32768; return; }
    float k = (m > 1 ? 1 : (m - dz) / (1 - dz)) / m;
    x *= k; y *= k;
    *ox = (uint32_t)lroundf(32768 + std::clamp(x, -1.0f, 1.0f) * 32767);
    *oy = (uint32_t)lroundf(32768 + std::clamp(y, -1.0f, 1.0f) * 32767);
}
uint32_t Trigger(int v)                      // 0..32767 -> 0..65535, with a dead zone (Trigger Dead Zone, 8 %)
{
    const float dz = host_settings.trigger_dead / 100.0f;
    float t = v / 32767.0f;
    t = t < dz ? 0 : (t - dz) / (1 - dz);
    return (uint32_t)lroundf(std::min(t, 1.0f) * 65535);
}

const SDL_GamepadButton kPadOrder[HOST_PAD_COUNT] = {
    SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH,
    SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_BACK,
    SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK,
    SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT,
    SDL_GAMEPAD_BUTTON_DPAD_RIGHT };

// Test hook PC_PAD="t:name:value;...": a virtual pad (present from the start). Names lx ly rx ry lt rt (0..65535)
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

// ------------------------------------------------------------ remapping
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
    int fw, fh;
    window_mode(&fw, &fh);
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
bool g_pad_seen[2], g_vunplugged;
const HostJoy kRest = { 32768, 32768, 32768, 32768, 0, 0, 0, 1 };
HostJoy PhysPad(int port = 0)
{
    SDL_Gamepad *const pad = g_pads[port];
    HostJoy j = {};
    if (g_vpad && port == 0)
        return g_vunplugged ? kRest : g_vjoy;
    if (!pad)
        return g_pad_seen[port] ? kRest : j;
    j.present = 1;
    Stick(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX), SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY), &j.lx, &j.ly);
    Stick(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX), SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY), &j.rx, &j.ry);
    j.lt = Trigger(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
    j.rt = Trigger(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
    for (int k = 0; k < HOST_PAD_COUNT; k++)
        if (SDL_GetGamepadButton(pad, kPadOrder[k]))
            j.buttons |= 1u << k;
    return j;
}
// Main thread. Under g_script_mu: a race-timed step (game thread) sets the virtual pad and hands it over as one.
void PollPad()
{
    std::lock_guard<std::mutex> l(g_script_mu);
    SetJoy(PhysPad());
    if (g_ports > 1) {
        HostJoy v = Remap(PhysPad(1));
        if (overlay_input_blocked() && v.present) v = kRest;
        std::lock_guard<std::mutex> p(g_pm);
        g_joy2 = v;
    }
}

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
    int port = 0;
    {
        std::lock_guard<std::mutex> l(g_pad_mu);
        for (SDL_Gamepad *p : g_pads)
            if (p && SDL_GetGamepadID(p) == id) return;
        while (port < g_ports && g_pads[port]) port++;
        if (port == g_ports || !(g_pads[port] = SDL_OpenGamepad(id)))
            return;
    }
    g_pad_seen[port] = true;
    fprintf(stderr, "[host] gamepad%s: %s%s\n", port ? " 2" : "", SDL_GetGamepadName(g_pads[port]),
            SDL_GetBooleanProperty(SDL_GetGamepadProperties(g_pads[port]), SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false)
                ? " (rumble)" : "");
}

void OpenPads()                              // every free port takes one
{
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    for (int i = 0; ids && i < n; i++)
        OpenPad(ids[i]);
    SDL_free(ids);
}

// ------------------------------------------------------------ the rows of the Controls section
// A row per control the game names (host_controls), then the keys. Kept in player/controls.ini (not settings.ini: one
// row changes another when two controls swap).
const HostControl *g_controls;
int g_controls_n;
std::vector<OverlayControl> g_list;          // the table under the controller's picture: what each control does now
void UpdateList();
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
    UpdateList();
    if (host_headless() || player_dir.empty())
        return;
    FILE *f = fopen((player_dir + "/controls.ini").c_str(), "w");
    if (!f)
        return;
    fprintf(f, "; %s: the player's remapping (F1 > Controls). Pad: the game's control = the physical one.\n",
            player_title.c_str());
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
// separated by commas (PC_CONTROLS, a test hook: applied after controls.ini, not saved). Pad items are applied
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
    if (!host_headless() && !player_dir.empty())
        if (FILE *f = fopen((player_dir + "/controls.ini").c_str(), "r")) {
            std::string text;
            char line[256];
            while (fgets(line, sizeof line, f)) text += line;
            fclose(f);
            ApplyControlItems(text, '\n');
        }
    if (const char *t = pc_env("CONTROLS"))
        ApplyControlItems(t, ',');
    for (int k = 0; k < SRC_COUNT; k++)
        if (g_pad_map[k] != k)
            fprintf(stderr, "[host] controls: the game's %s is the pad's %s\n", kSrcIds[k], kSrcIds[g_pad_map[k].load()]);
    for (int k = 1; k < 256; k++)
        if (g_key_map[k] != k)
            fprintf(stderr, "[host] controls: key 0x%02x reaches the game as 0x%02x\n", k, g_key_map[k].load());
}

// one get/set pair per row (a row's callbacks have no context)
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

// The pad's controls as the kit names them; what feeds each, after the player's swaps.
void UpdateList()
{
    static const int kit[SRC_COUNT] = { ov::X3_A, ov::X3_B, ov::X3_X, ov::X3_Y, ov::X3_LB, ov::X3_RB, ov::X3_BACK, ov::X3_START,
                                        ov::X3_LCLICK, ov::X3_RCLICK, ov::X3_UP, ov::X3_DOWN, ov::X3_LEFT, ov::X3_RIGHT,
                                        ov::X3_LT, ov::X3_RT };
    g_list.resize((size_t)g_controls_n);
    for (int i = 0; i < g_controls_n; i++) {
        const int slot = g_controls[i].control;
        g_list[(size_t)i] = { slot == HOST_PAD_STICKS ? (g_stick_swap ? (int)ov::X3_RSTICK_X : (int)ov::X3_LSTICK_X) : kit[g_pad_map[slot]],
                              g_controls[i].function, nullptr, nullptr };
    }
}
}   // namespace

const OverlayControl *controls_list(int *n)
{
    *n = (int)g_list.size();
    return g_list.data();
}

std::vector<OverlayRow> controls_rows()
{
    static const char *const see = "Races and menus, at once. The list above shows it.";
    static const char *const risk = "The control it had goes to the one you took: they swap.";
    std::vector<OverlayRow> t;
    for (int i = 0; i < std::min(g_controls_n, (int)MAX_PAD_ROWS); i++) {
        const HostControl &h = g_controls[i];
        const bool stick = h.control == HOST_PAD_STICKS;
        g_pad_rows.push_back(PadRow{ stick ? -1 : h.control });
        OverlayRow o = {};
        o.section = OV_CONTROLS; o.group = "Controller layout"; o.label = h.function; o.what = h.help; o.see = see; o.risk = risk;
        o.choices = stick ? kSticks : kSrcNames; o.n = stick ? 2 : (int)SRC_COUNT; o.def = stick ? 0 : h.control;
        o.get = kPadGet[(size_t)i]; o.set = kPadSet[(size_t)i];
        t.push_back(o);
    }
    for (int i = 0; i < NKEYS; i++)
        g_key_names[i] = kKeyChoices[i].name;
    for (int i = 0; i < NKEYROWS; i++) {
        OverlayRow o = {};
        o.section = OV_CONTROLS; o.group = "Keyboard layout";
        o.label = Keep(std::string("Key for ") + kKeyChoices[KeyIndex(kKeyRowVk[i])].name);
        o.what = "The key that acts as this one. What it does in a race is set in the game's own controls menu.";
        o.see = "Menus and races, at once."; o.risk = risk;
        o.choices = g_key_names; o.n = NKEYS; o.def = KeyIndex(kKeyRowVk[i]);
        o.get = kKeyGet[(size_t)i]; o.set = kKeySet[(size_t)i];
        t.push_back(o);
    }
    OverlayRow reset = {};
    reset.section = OV_CONTROLS; reset.group = "Keyboard layout"; reset.label = "Reset Controls";
    reset.what = "Puts every controller control, the sticks and the keys back."; reset.see = "The rows above, at once.";
    reset.risk = "Your own layout is lost."; reset.action = ResetControls; reset.action_label = "Reset";
    t.push_back(reset);
    return t;
}

void host_controls(const HostControl *list, int n)
{
    g_controls = list;
    g_controls_n = n;
}

void host_test_race_time(double t)
{
    window_race_time(t);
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

void host_on_key(host_key_fn fn) { g_key_cb = fn; }
int host_key_down(int vk) { return vk >= 0 && vk < 256 && g_keys[vk].load(); }
void host_on_mouse(host_mouse_fn fn) { g_mouse_cb = fn; }
void host_pad_pointer(int (*active)(void)) { g_ptr_active = active; }
void host_pad_key(int button, int vk) { if (button >= 0 && button < HOST_PAD_COUNT) g_pad_keys[button] = vk; }

void host_joystick(int index, HostJoy *out)
{
    std::lock_guard<std::mutex> l(g_pm);
    *out = index == 0 ? g_joy : index == 1 ? g_joy2 : HostJoy{};
}
void host_pad_ports(int n) { g_ports = n > 1 ? 2 : 1; }

void host_rumble(int index, float low, float high, int ms)
{
    static const bool trace = pc_env("RUMBLE_TRACE") != nullptr;
    const bool on = host_settings.rumble;
    if (trace)
        fprintf(stderr, "[host] rumble %.2f %.2f %d ms%s\n", low, high, ms, on ? "" : " (Vibration Off)");
    if (!on)
        low = high = 0;
    std::lock_guard<std::mutex> l(g_pad_mu);
    if (index >= 0 && index < 2 && g_pads[index])
        SDL_RumbleGamepad(g_pads[index], (Uint16)(low * 65535), (Uint16)(high * 65535), (Uint32)ms);
}

void input_window(SDL_Window *w) { g_window = w; }
void input_open_first_pad() { OpenPads(); PollPad(); }

void input_start()
{
    ParseKeys(pc_env("KEYS"));
    ParsePad(pc_env("PAD"));
    LoadControls();
    UpdateList();
    PollPad();
}

// The wait at the front of the script (U): true when it is over. Main thread.
double g_wait_end;
bool WaitOver(const KeyStep &k, double now)
{
    const auto key = [&](int down) { std::lock_guard<std::mutex> l(g_script_mu); KeyEvent(k.vk, 0, down); };
    static double same_since = -1, next_tap, up_at = -1;
    if (up_at >= 0 && now >= up_at) { key(0); up_at = -1; }
    uint32_t c = 0;
    if (!window_pixel(k.mx, k.my, &c) || c != k.rgb) same_since = -1;
    else if (same_since < 0) same_since = now;
    if (same_since >= 0) {
        if (now - same_since < 0.7 || up_at >= 0) return false;
        same_since = -1;
        next_tap = 0;
        g_wait_end = now;
        fprintf(stderr, "[host] script: pixel %d,%d is %06x at %.2f s\n", k.mx, k.my, (unsigned)k.rgb, now);
        return true;
    }
    if (k.vk > 0 && up_at < 0 && now >= next_tap) { key(1); up_at = now + 0.06; next_tap = now + 1.5; }
    return false;
}

void input_poll(double now)
{
    static const bool log = pc_env("KEYS_LOG") != nullptr;
    while (g_step_at < g_steps.size() &&
           (g_steps[g_step_at].wait ? WaitOver(g_steps[g_step_at], now) : g_steps[g_step_at].frames ? (double)host_frames() >= g_steps[g_step_at].t
                                    : g_steps[g_step_at].t + (g_steps[g_step_at].rel ? g_wait_end : 0) <= now)) {
        const KeyStep &k = g_steps[g_step_at++];
        if (k.wait) continue;
        if (log)
            fprintf(stderr, "[host] key %d %s at %.2f s, frame %llu\n", k.vk, k.down ? "down" : "up", now, (unsigned long long)host_frames());
        if (k.vk >= 0) {
            std::lock_guard<std::mutex> l(g_script_mu);
            KeyEvent(k.vk, 0, k.down);
        }
        else if (g_mouse_cb)
            g_mouse_cb(k.mx, k.my, -2 - k.vk, k.down);
    }
    {
        std::lock_guard<std::mutex> l(g_script_mu);
        g_wall_now = now;
        while (g_pstep_at < g_psteps.size() && g_psteps[g_pstep_at].t <= now)
            VpadStep(g_psteps[g_pstep_at++]);
    }
    PollPad();
}

bool input_event(const SDL_Event &e)
{
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        const bool down = e.type == SDL_EVENT_KEY_DOWN;
        if (e.key.repeat) return true;
        int sc, vk = VkOf(e.key.scancode, &sc);
        std::lock_guard<std::mutex> l(g_script_mu);
        KeyEvent(vk, sc, down);
        return true;
    }
    case SDL_EVENT_MOUSE_MOTION: MouseEvent(e.motion.x, e.motion.y, -1, 0); return true;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        const int b = e.button.button == SDL_BUTTON_LEFT ? 0 : e.button.button == SDL_BUTTON_RIGHT ? 1 : -1;
        if (b >= 0) MouseEvent(e.button.x, e.button.y, b, e.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
        return true;
    }
    case SDL_EVENT_GAMEPAD_ADDED: OpenPad(e.gdevice.which); return true;
    case SDL_EVENT_GAMEPAD_REMOVED:
        for (SDL_Gamepad *&pad : g_pads) {
            if (!pad || SDL_GetGamepadID(pad) != e.gdevice.which) continue;
            {
                std::lock_guard<std::mutex> l(g_pad_mu);
                SDL_CloseGamepad(pad);
                pad = nullptr;
            }
            fprintf(stderr, "[host] gamepad removed: the game reads it at rest until one is back\n");
            OpenPads();                 // another pad that is still there and has no port
            break;
        }
        return true;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (g_pads[0] && SDL_GetGamepadID(g_pads[0]) == e.gbutton.which) PollPad();      // at once: the keys of its buttons
        return true;
    default: return false;
    }
}
