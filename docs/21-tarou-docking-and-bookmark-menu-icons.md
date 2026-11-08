# Tarou opening and docking (2026-11-08)

Settings → Game has a dedicated Tarou section. The default opening mode is the
embedded sidebar for compatibility. Users can choose a standalone popup, and
disable docking or choose the left/right side of the main window. Opening mode
changes apply on the next open; docking changes apply to an existing Tarou popup
without raising it above settings or other dialogs.

When floating bookmarks are docked on the same side, the order is main window,
bookmarks, Tarou. On opposite sides, both panels dock directly to the main window.
The docking calculation uses the bookmarks' visible rectangle, not the larger
native canvas reserved for expansion. Native owner moves and bookmark animation
updates reposition Tarou without changing activation or stacking order. Other
extension pages and ordinary web popups never participate in this arrangement.

Tarou identity requires both a loaded extension named Tarou and its known panel
path. Its sidebar page and WindowPanel bootstrap share a geometry key, preserving
the existing WindowPanel records. Geometry reads/writes use the originating shell,
and store actual normal window bounds. Tarou's host rectangle takes precedence
over Chrome's shared window placement, including late browser initialization.
Interactive move/resize operations, docking and system DPI transitions update it.
Switching from sidebar to popup waits for the embedded document to finish closing
before creating another panel; switching back closes the popup first.

Bookmark folder menus, nested menus and overflow menus now use the same icon
cache as the bookmark bars. Icons refresh after asynchronous image downloads and
theme/accent changes. Menu actions retain bookmark copies rather than pointers
into a mutable bookmark store.

Validation tools:

- `harness/build_and_test.sh`: settings persistence and docking policy, including
  same/opposite sides, expansion widths, insufficient space and negative origins.
- `harness/tools/probe_tarou_docking.py`: isolated extension and profiles; default
  opening mode, both docking sides, same/opposite bookmark sides, owner following,
  unrelated popup isolation, and size/position restoration after close/reopen.
- `harness/tools/probe_floating_bookmarks_parity.py`: actual menu icons, nested
  folders and immediate theme refresh, alongside existing bookmark regressions.
- `harness/tools/probe_popup_window.py`: ordinary popup lifecycle, local pinning,
  resizing and minimize/restore behavior.
