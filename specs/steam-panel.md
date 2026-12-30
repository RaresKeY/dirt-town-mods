# Steam Installation panel

The [Tk](../loader/ui_tk.py) desktop loader gives Steam Installation
about 46% of the right pane. [Qt](../loader/ui.py) uses the same split
on short displays and leaves extra room for the inspector on taller
screens. Drag the divider to adjust it. The inspector and installation form scroll
independently. Keep the platform font scale and the player's UI scale
when space is tight.

The lower viewport includes the health banner, provider fields, Advanced
controls and Deployment Log. Use its vertical scrollbar to reach overflow
and its horizontal scrollbar when a row is wider than the pane. Tab
navigation should reveal the focused control. The log retains its own
scrolling for long output. Apply, Uninstall and diagnostics stay in the
footer outside this viewport.

[Panel tests](../tests/test_steam_panel.py) exercise a short Qt window
and a Tk form at 192 DPI with resize, expansion, extra fields and
collapse. Also check mixed-DPI monitor transitions on native Windows
with warnings, Advanced and provider fields visible together.
