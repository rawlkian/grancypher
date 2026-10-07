# Mobage payment gateway navigation probe

Run `dotnet run --project tests/MobageNavigationProbe` on Windows with .NET 10 and WebView2.

Uses a new temporary browser profile and locally supplied responses for all traffic. No real Mobage requests, credentials, game account or payment are used.

Checks the linked production navigation policy with a real `window.open` handoff: legacy HTTP pages on the exact official `www.mbga.jp` origin redirect to HTTPS before any network traffic, signed query encoding is preserved, cookies and selected UA survive, and the popup retains `window.opener`. Includes a gateway response that redirects back to HTTP `/_coin_buy`, a scripted HTTP login navigation, preservation of coin purchase POST method/body, the same policy in the main pane, and exclusion of unrelated hosts, credentials, ports and already secure URLs. This covers the follow-up failure where upgrading only `/_connect_session_gateway` left `/_coin_buy` loading over HTTP.

This does not verify live Mobage token acceptance or the final payment flow. Retest by closing the failed popup and opening the recharge page again in the built application.
