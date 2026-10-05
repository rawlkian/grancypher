# Login resize/navigation probe

Run `dotnet run --project tests/LoginNavigationProbe -c Release` on Windows.
The probe uses a new temporary WebView2 profile and local virtual-host pages.
It links the production page customization service and checks that native window
expansion and restoration do not invoke page resize handlers while a login dialog
is active. Ordinary resize events resume after the restoration grace period.
A scripted same-address reload immediately after resizing and a login completion
navigation must both succeed.

A local game layout also checks all Size transitions, including the middle
preset represented by removing inline zoom, and verifies measured crop widths.
It covers game widths below the old 300/320px thresholds and nested content zoom
changes that leave the outer container's computed zoom unchanged.
It also covers asynchronous container removal/recreation across multiple polling
intervals and explicit footer Size button clicks, including selecting the active
preset again. Explicit clicks and their delayed layout changes must emit forced
fitting requests independently of the page-load auto-crop setting. Passive layout
changes remain subject to that setting. Restoring any of the three saved presets
after full-page or hash navigation must never emit forced fitting requests;
navigation immediately after a Size click also cancels its forced-fit intent.

Mobile UA fixtures cover Mobage, GREE and a direct `#wrapper` page without a
platform container. Initial width reports and explicit remeasurement must work
at current nested zoom, including the 50% preset. Repeated remeasurement must not
emit a forced Size request. The production split sizing calculation is checked
at 100%, 150% and 200% DPI, with a CSS viewport different from the host pane,
the existing maximum width, and invalid/missing measurements.

This probe does not click the actual WinUI split button or load UA Switcher Pro.
No live provider or account credentials are used. This validates resize protection
and navigation behavior, not the user's real Mobage authentication service.
