// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// What the files of the host share with each other. Main thread unless a line says otherwise.
#pragma once
#include <SDL3/SDL.h>
#include <atomic>
#include <string>
#include <vector>

#include "../pc.h"
#include "host.h"

// ---- settings.cpp: the rows and their values (any thread reads)
struct HostSettings {
    std::atomic<int> aspect{0}, filter{1}, vsync{1}, fps{0}, fps_corner{0}, fps_size{1}, crt{0}, fxaa{0}, sharpen{0}, bloom{0}, color{0};
    std::atomic<int> brightness{0}, contrast{0}, saturation{0}, gamma{0}, warmth{0};       // -3..3
    std::atomic<int> vignette{0}, chromatic{0}, grain{0}, deband{0}, flare{0};  // 0..3
    std::atomic<int> volume{100}, mute{0}, mute_background{0}, rumble{1};
    std::atomic<int> stick_dead{12}, trigger_dead{8};                           // percent of the way
};
extern HostSettings host_settings;
void settings_build();                          // makes the table: after game_setup, before overlay_settings_load
void settings_choose(const char *key, const char *value);       // as the menu does; an unknown key or value does nothing
bool settings_action(const char *label);        // runs an action row
int settings_value(const char *key);            // the chosen index of a keyed row, 0 for an unknown key
std::vector<OverlayRow> controls_rows();        // input.cpp: the rows of the Controls section
const OverlayControl *controls_list(int *n);    // input.cpp

// ---- player.cpp: the player's folder
extern std::string player_title, player_root, player_dir, player_save, player_logs;
void player_migrate_settings();                 // settings.ini of 0.1.x: its keys become the kit's (any run; does it once)
std::string settings_text_migrated(const std::string &text, const std::string &prefix);     // the same on a text (tests)
void player_open_log();                         // stderr into logs/game.log unless a terminal reads it
void player_absolute_env(const char *name);     // a relative path given in the environment, made absolute

// ---- input.cpp
void input_start();                             // the scripts, controls.ini
bool input_event(const SDL_Event &e);           // keys, mouse, pads
void window_race_time(double t);                // race seconds: a shot due then is taken before the race goes on
void input_poll(double now);                    // scripts that are due, then the pad
void input_open_first_pad();
void input_window(SDL_Window *w);

// ---- window.mm
extern std::atomic<bool> window_in_front;       // no other app is in front (any thread)
bool window_picture_rect(float r[4]);           // where the picture is in the window, in pixels
bool window_pixel(int x, int y, uint32_t *rgb);  // of the game's newest picture; false outside it
void window_mode(int *w, int *h);               // the game's display mode (any thread)
