// Copyright 2026 Grancypher. All rights reserved.
#ifndef GRANCYPHER_CORE_FLOATING_BOOKMARK_POLICY_H_
#define GRANCYPHER_CORE_FLOATING_BOOKMARK_POLICY_H_
#include <algorithm>
namespace grancypher {
struct FloatingBookmarkPlacement {
  int x, y, width;
  bool left;
};
// Coordinates share one unit (the host converts persisted physical offsets).
inline FloatingBookmarkPlacement PlaceFloatingBookmarks(
    int owner_left, int owner_top, int owner_width, int owner_height,
    int work_left, int work_top, int work_width, int work_height,
    int desired_width, int height, int icon_width, int expanded_width,
    int offset_x, int offset_y, bool compact, bool docked, bool auto_flip,
    bool preferred_left, bool lock_side = false, int overlap = 0) {
  const int owner_right = owner_left + owner_width;
  const int work_right = work_left + work_width;
  bool left = preferred_left;
  if (docked && auto_flip && !lock_side) {
    const bool left_fits = owner_left - expanded_width + overlap >= work_left;
    const bool right_fits = owner_right - overlap + expanded_width <= work_right;
    if (!(left ? left_fits : right_fits)) {
      left = left_fits || (!right_fits && owner_left - work_left >= work_right - owner_right);
    }
  }
  int width = desired_width;
  if (docked && auto_flip) {
    const int available = left ? owner_left - work_left + overlap : work_right - owner_right + overlap;
    width = std::max(icon_width, std::min(width, available));
  } else if (!docked) {
    // The collapsed left strip lives at the right edge of the window mask.
    width = std::min(width, work_width);
  }
  int x = docked ? (left ? owner_left - width + overlap
                         : owner_right - overlap) : owner_left + offset_x;
  // Free compact panels persist the collapsed strip's position as their anchor.
  if (!docked && compact && left) x -= std::max(0, width - icon_width);
  int y = owner_top + offset_y;
  if (docked) y = std::clamp(y, owner_top, std::max(owner_top, owner_top + owner_height - height));
  // A docked panel must stay outside its owner even if neither side fits.
  // Clamping it onto the monitor would push it across the game viewport.
  if (!docked) x = std::clamp(x, work_left, std::max(work_left, work_right - width));
  y = std::clamp(y, work_top, std::max(work_top, work_top + work_height - height));
  return {x, y, width, left};
}
}  // namespace grancypher
#endif
