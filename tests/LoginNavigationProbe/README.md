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

No live provider or account credentials are used. This validates resize protection
and navigation behavior, not the user's real Mobage authentication service.
