# Popup lifecycle and sidebar overflow regressions (2026-11-07)

## Extension side panel to window crash

The process-wide PopupWindowHost callbacks captured the ShellWindow that most
recently registered them. Closing that window left the callbacks pointing at a
destroyed shell. Opening Tarou's WindowPanel after closing a second shell then
closed the embedded panel and crashed before creating the new popup host.

The isolated `probe_side_panel_window.py --closed-owner` reproduces this path on
the previous alignment build: connection reset, with the final log at the same
"close embedded panel before window" operation as the reported session.
The equivalent single-shell control case succeeds.

Popup creation now resolves a live shell by request window ID or active shell.
Restore/save geometry callbacks also resolve a live shell instead of retaining
a raw pointer. Auxiliary browser closure takes a local CEF reference and erases
the registry entry before CloseBrowser, so a synchronous OnBeforeClose cannot
invalidate an iterator that the caller will subsequently use.

## Divider stops at content height

UpdateDrag used current ContentHeight as the minimum for the tools section.
That prevents shrinking past currently visible buttons, so the overflow menu
cannot acquire those buttons. Depending on the initial layout and overflow
state, users could drag away blank space but could not trigger more overflow.

Tools now use one button plus section margins as their drag minimum; Relayout
still selects visible buttons from the requested weight and moves the remainder
to More. Other sections retain their own content minima. The layout-lock guard
is unchanged.

Validation:

- Closed-shell-owner + embedded panel + windows.create succeeds and exits cleanly.
- `probe_sidebar_overflow_drag.py`: tools above/below other sections both pass
  two repeated shrink/overflow and expand/restore cycles via the actual drag
  implementation, checking rendered section heights and overflow list changes.
- Extension side-panel tab switching, geometry and close pass.
- Ordinary window.open popup: opener preserved, requested dimensions forwarded,
  title updates, close and clean host shutdown pass.

The ordinary popup regression also exposed an existing initialization race:
a queued minimum-size recovery captured 320x300 before construction assigned
the requested size, then overwrote that valid size later. Recovery now skips
already-valid or closing windows and otherwise uses the latest valid size.
The probe's historical title-bar expectation was updated from 26 to the current
30 DIP title bar. The corrected test passes on the final build.

Build: `harness/out/grancypher_regression_fix.exe`.
