// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// The FPS meter: what it measures, and that its boxes stay in the chosen corner of the picture and grow with the size.
#include "../core/fps_meter.h"
#include "test.h"

int main() {
  FpsMeter even, late;
  for (int i = 0; i <= 61; i++) even.shown(5 + i / 60.0);          // a second at 60
  CHECK(even.rate == 60 && even.slowest_ms == 17);
  for (int i = 0; i <= 29; i++) late.shown(5 + i / 30.0);          // at 30, then one picture 100 ms late
  CHECK(late.rate == 0);                                           // not a whole second yet
  late.shown(5 + 29 / 30.0 + 0.1);
  CHECK(late.rate == 28 && late.slowest_ms == 100);

  even.idle(6.5);                                                  // shown last at 6.02: still that second's numbers
  CHECK(even.rate == 60);
  even.idle(8.0);
  CHECK(even.rate == 0 && even.slowest_ms == 1983);

  const FpsBox pic = {240, 100, 1440, 1080};
  int cell[3];
  for (int size = 0; size < 3; size++)
    for (int corner = 0; corner < 4; corner++) {
      const FpsLayout l = fps_layout(60, 17, corner, size, pic);
      cell[size] = l.cell;
      CHECK(!l.rate.empty() && !l.time.empty() && l.edge.size() == l.rate.size() + l.time.size() && l.edge.size() < 256);
      for (const FpsBox &b : l.edge) {
        CHECK(b.x >= pic.x && b.y >= pic.y && b.x + b.w <= pic.x + pic.w && b.y + b.h <= pic.y + pic.h);
        CHECK((corner & 1) == (b.x > pic.x + pic.w / 2) && !(corner & 2) == (b.y < pic.y + pic.h / 2));
      }
      CHECK(l.rate.back().y < l.time.front().y);                   // the rate above the time
    }
  CHECK(cell[0] < cell[1] && cell[1] < cell[2]);
  CHECK(fps_layout(5000, -3, 0, 1, pic).edge.size() < 256);        // numbers of at most three digits
  CHECK(fps_rate_colour(60) != fps_rate_colour(25) && fps_rate_colour(25) != fps_rate_colour(10));
  return TEST_RESULT();
}
