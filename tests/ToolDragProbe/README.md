# Native tool button drag probe

```powershell
dotnet run --project tests/ToolDragProbe -r win-x64
```

Uses the production drag starter and compact button templates, a ScrollViewer, a regular button and a toggle button. Checks native drag start/drop, visual order, no accidental clicks/toggles, and the fixed More position.

This probe sends mouse input to its own window and restores the cursor afterward. Run while no full-screen app covers the test window. It checks the window under the starting point before sending mouse input and aborts if another window covers it.
