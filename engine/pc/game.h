/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * What a game gives the runtime: every port defines all of these in its own files. */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
extern const char game_title[];      /* the app's and the player folder's name */
extern const char game_exe[];        /* the executable's file name */
extern const char game_folder[];     /* the folder it was installed in, as it sees itself: C:\<game_folder>\<game_exe> */
void game_setup(void);               /* before the game starts: what its installer wrote, its rows, its controls */
#ifdef __cplusplus
}
#endif
