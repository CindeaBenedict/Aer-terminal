# Design system

Goal: a calm, precise, modern interface that disappears behind the terminal. All chrome is drawn
by our own CPU primitives (`include/nt/render.h`); no GUI toolkit. Tokens live in
`src/render/theme.c` and are the only source of colour.

## Principles
- Content first: by default no tab bar (shown only with ≥2 tabs), no status bar, no AI controls.
- One accent colour, used for focus, the active tab and primary actions only.
- Hairline borders (1 logical px), no gradients, no drop shadows except one soft shadow under
  floating surfaces (palette, menus).
- Motion is optional and off when `animations = false`; never animate the terminal grid.

## Colour tokens (dark / light)
| Token | Dark | Light | Use |
|---|---|---|---|
| bg | #121418 | #fafafb | terminal background |
| fg | #d7dae0 | #23262d | terminal text |
| surface | #181b20 | #f0f1f3 | title bar, tabs, sidebars |
| surface_raised | #1f232a | #ffffff | palette, menus, settings cards |
| border | #2a2e36 | #dcdee3 | hairlines |
| text / text_muted | #e3e5ea / #8b919c | #23262d / #666b75 | UI text |
| accent / accent_text | #7aa5f5 / #0f1218 | #2c5fd0 / #ffffff | focus, active, primary |
| selection | #2a3445 | #d3def5 | text selection |
| danger | #ec7a83 | #b5303c | destructive actions |

Contrast is enforced by `tests/render/test_render.c`: fg/bg ≥ 7:1, UI text ≥ 7:1, muted ≥ 4.5:1,
accent text ≥ 4.5:1, ANSI 1–7 and 9–15 ≥ 4.5:1 on bg (bright-black excepted).

## Typography
Terminal: configured monospace font. Interface: same family at 0.92× terminal size by default
(keeps one font loaded → lower memory and startup). Weights: regular for body, bold for titles.

## Spacing and shape (logical px, scaled by output scale)
Grid of 4: 4, 8, 12, 16, 24. Corner radius 8 for popovers, 6 for controls, 0 for panes.
Title bar 36, tab height 30, control height 28, palette width min(640, 70% window).

## Glyphs and icons
Box drawing and block elements are drawn procedurally (pixel-exact joins at any scale).
Interface icons are small vector paths drawn with the same primitives (close, split, plus,
search, gear) — no icon font or image assets.

## States
Hover: surface lightened 4% (dark) / darkened 4% (light). Pressed: 8%. Focus: 2px focus_ring.
Disabled: text_muted at 60% opacity. Error: danger text + 1px danger border.
