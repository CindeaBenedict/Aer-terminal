# Interface screenshots (2026-12-06, B1–B4)

Exact frames dumped by the renderer (`AER_SCREENSHOT`), Wayland/Mutter, display scale 1.25, default
font, scratch config (`shell = /bin/sh`), driven by `AER_DEBUG_KEYS`.

| File | Shows |
|---|---|
| dark-settings.png / light-settings.png | Settings tab, Appearance page, keyboard focus on a row |
| dark-workspace.png / light-workspace.png | Menu sidebar, three auto-tiled panes, focused-pane accent rule |
| light-focus.png | Focus mode: title bar and sidebar hidden |

Reproduce: `build/scratch/shot.sh NAME "KEYS"` (see STATUS, Phase B).
