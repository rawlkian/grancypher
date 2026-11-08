// Copyright 2026 Grancypher. All rights reserved.
#ifndef GRANCYPHER_CORE_TAROU_PANEL_POLICY_H_
#define GRANCYPHER_CORE_TAROU_PANEL_POLICY_H_
#include <algorithm>
#include <cstdlib>
namespace grancypher {
struct TarouDockRect { int x = 0, y = 0, width = 0, height = 0; };
struct TarouDockPlacement { int x, y; bool left; };
// All coordinates use one unit. Only an attached bookmark strip on the chosen
// side participates; unrelated popups and bookmarks on the other side do not.
inline TarouDockPlacement PlaceTarouPanel(
    TarouDockRect owner, TarouDockRect work, TarouDockRect bookmarks,
    int width, int height, int offset_y, bool preferred_left, bool auto_flip) {
  const bool book_left = bookmarks.width > 0 && std::abs(bookmarks.x + bookmarks.width - owner.x) <= 2;
  const bool book_right = bookmarks.width > 0 && std::abs(bookmarks.x - owner.x - owner.width) <= 2;
  const int left_edge = book_left ? bookmarks.x : owner.x;
  const int right_edge = book_right ? bookmarks.x + bookmarks.width : owner.x + owner.width;
  const int left_x = left_edge - width, right_x = right_edge;
  const bool left_fits = left_x >= work.x;
  const bool right_fits = right_x + width <= work.x + work.width;
  bool left = preferred_left;
  if (auto_flip && !(left ? left_fits : right_fits))
    left = left_fits || (!right_fits && left_edge - work.x >= work.x + work.width - right_edge);
  int y = std::clamp(owner.y + offset_y, owner.y, std::max(owner.y, owner.y + owner.height - height));
  y = std::clamp(y, work.y, std::max(work.y, work.y + work.height - height));
  // Never push a docked panel over the game when neither side has enough room.
  return {left ? left_x : right_x, y, left};
}
}  // namespace grancypher
#endif
