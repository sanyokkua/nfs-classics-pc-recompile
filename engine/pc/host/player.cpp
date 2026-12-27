// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// The player's folder: made at the first start, saves and settings of earlier versions taken over, the log.
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <filesystem>
#include <fstream>
#include <pwd.h>
#include <sstream>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "host_int.h"

std::string player_title = "Game", player_root, player_dir, player_save, player_logs;

namespace
{
std::string g_migrate_note;             // what MigrateOldFolder did or why not; logged once the log is open

// The platform of a player folder's game/: 'C' (a PC game: an MZ .exe at the top), 'P' (a PS1 disc image:
// disc.cue), 'M' (both), 0 (neither).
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

// Titles once had no platform in them. On the first start as "<title> (PC)" (no save/ or player/ yet; the installer has
// already made game/), save/ and player/ are copied, never moved, from "<title>", but only when its game/ is a PC game:
// a PlayStation port may have used the same name. Unsure: nothing is copied and the log says why.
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
    player_root = app + "/" + title;
    player_dir = player_root + "/player";
    player_save = player_root + "/save";
    player_logs = player_root + "/logs";
    for (const std::string *d : { &player_root, &player_dir, &player_save, &player_logs })
        if (mkdir(d->c_str(), 0755) != 0 && errno != EEXIST) {
            fprintf(stderr, "[host] cannot make %s: %s\n", d->c_str(), strerror(errno));
            return false;
        }
    return true;
}
}   // namespace

int host_init(const char *title)
{
    if (!player_root.empty())
        return 0;
    player_title = title && *title ? title : "Game";
    return MakeDirs(player_title.c_str()) ? 0 : -1;
}

const char *host_dir(const char *which)
{
    if (!which || player_root.empty()) return nullptr;
    if (!strcmp(which, "root")) return player_root.c_str();
    if (!strcmp(which, "player")) return player_dir.c_str();
    if (!strcmp(which, "save")) return player_save.c_str();
    if (!strcmp(which, "logs")) return player_logs.c_str();
    return nullptr;
}

void player_open_log()
{
    if (!isatty(STDERR_FILENO) && !pc_env("LOG_STDERR")) {
        const std::string log = player_logs + "/game.log";
        rename(log.c_str(), (player_logs + "/game.prev.log").c_str());
        if (freopen(log.c_str(), "w", stderr))
            dup2(fileno(stderr), STDOUT_FILENO);
        setvbuf(stderr, nullptr, _IOLBF, 0);
    }
    if (!g_migrate_note.empty())
        fprintf(stderr, "%s\n", g_migrate_note.c_str());
}

void player_absolute_env(const char *name)
{
    const char *v = getenv(name);
    if (!v || !*v || v[0] == '/')
        return;
    char cwd[1024];
    if (getcwd(cwd, sizeof cwd))
        setenv(name, (std::string(cwd) + "/" + v).c_str(), 1);
}

// The menu of 0.1.x wrote "sharpen=1"; the kit's menu keeps a row under its variable, "<PREFIX>_SHARPEN=1".
std::string settings_text_migrated(const std::string &text, const std::string &prefix)
{
    // One port kept two rows under "aspect": the window's (4:3, stretch, integer) and the race's shape (4:3, 16:10, 16:9).
    std::vector<std::string> shapes;
    { std::istringstream in(text); for (std::string line; std::getline(in, line);) if (line.rfind("aspect=", 0) == 0) shapes.push_back(line.substr(7)); }
    size_t shape = 0;
    const auto is_race = [&](size_t i) {
        if (shapes.size() != 2) return false;
        const std::string &other = shapes[1 - i];
        return shapes[i] != "4:3" ? shapes[i].rfind("16:", 0) == 0 : other == "4:3" ? i == 1 : other.rfind("16:", 0) != 0;
    };
    std::istringstream in(text);
    std::string out;
    for (std::string line; std::getline(in, line);) {
        if (line.rfind("aspect=", 0) == 0 && is_race(shape++)) line = "race_" + line;
        const size_t eq = line.find('=');
        const bool old = eq != std::string::npos && eq > 0 && line[0] >= 'a' && line[0] <= 'z' &&
                         line.substr(0, eq).find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos;
        if (old) {
            std::string key = line.substr(0, eq);
            for (char &c : key) c = (char)toupper((unsigned char)c);
            line = prefix + "_" + key + line.substr(eq);
        }
        out += line + "\n";
    }
    return out;
}

void player_migrate_settings()
{
    const std::string path = player_dir + "/settings.ini", tmp = path + ".tmp";
    std::ifstream in(path);
    if (!in)
        return;
    std::stringstream all;
    all << in.rdbuf();
    std::string before = all.str();
    if (!before.empty() && before.back() != '\n') before += '\n';
    const std::string after = settings_text_migrated(before, PC_PREFIX);
    if (after == before)
        return;
    { std::ofstream out(tmp); out << after; if (!out.flush()) return; }
    if (rename(tmp.c_str(), path.c_str()) == 0)
        fprintf(stderr, "[host] settings.ini of an earlier version taken over\n");
}
