# Shell performance changes (2026-11-07)

The native CEF embedding and 4 ms message pump are retained. These changes remove
unnecessary shell work without changing game animation timing or GPU selection.

- Extension configuration: replace the UI-thread 1.5 s parse loop with filesystem
  notifications, 100 ms coalescing and background reads/JSON parsing/manifest
  checks. Re-arm watches after atomic replacement; retain a 30 s fallback.
  Unchanged file contents reuse parsed snapshots and unchanged snapshots do not
  update the UI. Invalid/incomplete JSON preserves the prior valid state.
  Missing installation files receive bounded retries. Each registry root tracks
  ownership separately so one root cannot remove another root's extensions.
- Extension badges: filter unchanged visual results on the worker thread before
  posting to Qt. Clearing badges and icon/color changes remain updates; side-panel
  requests are never dropped, even when identical URLs are opened repeatedly.
  Cache icon data URLs on each button to avoid decoding the same image when only
  badge text changes. Existing state-query polling remains for compatibility.
- Painting: bookmark hover changes invalidate only the old/new cells or rows;
  paint loops skip rows outside the dirty region. Action buttons skip redundant
  icon/fallback assignments. Existing navigation buttons already repaint their
  individual widgets, so no larger container invalidation was introduced.
- Geometry: avoid native CEF primary/secondary moves when the actual child bounds
  already match; avoid repeated floating-bookmark setGeometry calls. Startup
  surfaces still receive their required stacking updates.
- Materials: avoid reapplying an unchanged mode/theme pair and avoid walking all
  descendants when global surface settings are unchanged. Visible descendants
  still repaint when material strength changes. Native style/theme/composition
  notifications retain their recovery path.
- Instance activation: replace 300 ms polling with QWinEventNotifier for native
  auto-reset events. Registration occurs in Start, after request handles have
  been assigned. Notifications forward to the active shell. Release disables
  notifiers and cancels preference callbacks before destroying managers.

New targeted probes:

- `extension_preferences_watch_probe.cc`: file creation, atomic replacement,
  invalid JSON preservation, unchanged-result suppression and UI heartbeat.
- `extension_badge_dedup_probe.cc`: duplicate suppression, clearing, icon changes,
  unavailable workers and repeated side-panel commands.
- `probe_activation_events.py`: two consecutive new-window requests, activation
  of the existing instance and clean multi-window shutdown.

No matched real-battle FPS comparison has been performed; reduced redundant work
is verified independently of any claim about a specific FPS improvement.

Validation completed on the compiled `harness/out/grancypher_optimized.exe`:

- Both targeted C++ probes pass.
- Event activation and repeated new-window requests pass.
- Floating bookmarks: 18 interaction checks, zero failures.
- Native resize/refit, reload, rounded corners and maximize/restore pass.
- Battle layout fixture: zero idle/effect-churn geometry reads; resizing,
  zoom, replacement and explicit refit pass; hardware GPU rendering active.
- Native extension management: pin synchronization, grants, live enable/disable
  and embedded store navigation pass.
- Light/dark Mica, Acrylic and MicaAlt: active/inactive captions, CEF content
  and browser margins pass in all six combinations.

Visual follow-up: the split handle now has a native surface, covers fractional
background edges, and centers its grip using the actual physical client width
and rounded backing-store copy origin. This avoids a dark trailing pixel and
half-pixel drift between native panes. The open-in-new-window vector receives
an optical scale of 0.92 without changing the button's hit area.

`probe_split_grip_center.py` measures matching background/grip pixel centers at
scale factors 1, 1.25, 1.5, 1.75 and 2 (on the host's 150% display), and verifies
dragging the native handle. `probe_sidebar_center.py` verifies all 15 painted
icon rows on both sidebar sides remain centered within half a physical pixel.
Build: `harness/out/grancypher_alignment.exe`.
