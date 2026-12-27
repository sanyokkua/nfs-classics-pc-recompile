/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * The name every environment variable of a port starts with. The build gives it (-DPC_PREFIX="\"NAME\""); the comments of
 * this layer write PC_<NAME> for <prefix>_<NAME>. */
#pragma once
#include <stdlib.h>

#ifndef PC_PREFIX
#define PC_PREFIX "PC"
#endif
#define PC_VAR(name) PC_PREFIX "_" name
#define pc_env(name) getenv(PC_VAR(name))
