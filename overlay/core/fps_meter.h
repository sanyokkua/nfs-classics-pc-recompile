// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// The FPS meter: two numbers in a corner, as in our other ports. The top one is the game's pictures shown each second, the bottom
// one the slowest of that second in milliseconds. What it measures and where its pixels go; the port's renderer only fills the boxes.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

class FpsMeter {
public:
    // One picture reached the screen, at now seconds.
    void shown(double now)
    {
        if (start_ < 0) start_ = now;
        if (last_ >= 0) {
            slowest_ = std::max(slowest_, now - last_);
            count_++;
        }
        last_ = now;
        if (now - start_ < 1.0) return;
        rate = (int)std::lround(count_ / (now - start_));
        slowest_ms = (int)std::lround(slowest_ * 1000.0);
        start_ = now;
        count_ = 0;
        slowest_ = 0;
    }
    // Before the numbers are drawn: a game that shows nothing new for more than a second has the rate 0.
    void idle(double now)
    {
        if (last_ < 0 || now - last_ <= 1.0) return;
        rate = 0;
        slowest_ms = (int)std::lround((now - last_) * 1000.0);
    }
    int rate = 0, slowest_ms = 0;       // the last whole second

private:
    double start_ = -1, last_ = -1, slowest_ = 0;
    int count_ = 0;
};

struct FpsBox { int x, y, w, h; };
enum FpsColour { FPS_EDGE, FPS_RATE, FPS_TIME, FPS_COLOURS };
struct FpsLayout {
    std::vector<FpsBox> edge, rate, time;       // the dark outline first, the digits over it
    int cell = 0;
};

// green from 29 (the console's 30 in a race), yellow from 24, red below: 0xAARRGGBB
inline uint32_t fps_rate_colour(int rate) { return rate >= 29 ? 0xFF33FF4Du : rate >= 24 ? 0xFFFFCC33u : 0xFFFF4033u; }

// corner: 0 top left, 1 top right, 2 bottom left, 3 bottom right; size: 0 small, 1 medium, 2 large. For the picture's box in the window.
inline FpsLayout fps_layout(int rate, int slowest_ms, int corner, int size, const FpsBox &pic)
{
    static const uint8_t digit[10][5] = {{7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7}, {5, 5, 7, 1, 1},
                                         {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 1, 1}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7}};
    static const int divisor[3] = {240, 160, 120};
    FpsLayout out;
    const int cell = out.cell = std::max(2, pic.h / divisor[std::clamp(size, 0, 2)]), grow = std::max(1, cell * 2 / 5), margin = pic.h * 3 / 100;
    auto number = [&](int value, int y, std::vector<FpsBox> &to) {
        const std::string text = std::to_string(std::clamp(value, 0, 999));
        const int wide = ((int)text.size() * 4 - 1) * cell;
        const int x = corner & 1 ? pic.x + pic.w - margin - wide : pic.x + margin;
        for (size_t i = 0; i < text.size(); i++)
            for (int row = 0; row < 5; row++)
                for (int col = 0; col < 3; col++)
                    if (digit[text[i] - '0'][row] & 4 >> col) {
                        const FpsBox b = {x + ((int)i * 4 + col) * cell, y + row * cell, cell, cell};
                        to.push_back(b);
                        out.edge.push_back({b.x - grow, b.y - grow, cell + 2 * grow, cell + 2 * grow});
                    }
    };
    const int top = corner & 2 ? pic.y + pic.h - margin - 12 * cell : pic.y + margin;
    number(rate, top, out.rate);
    number(slowest_ms, top + 7 * cell, out.time);
    return out;
}
