# aer 1.0.0 — release notes

The first public release of aer: a fast, small, native Wayland terminal for Linux.

## Highlights
- **Native and small:** C17, no toolkit. One binary of about 300 KB that needs five shared
  libraries.
- **Tabs, splits and four tiling layouts,** with keyboard shortcuts for everything.
- **Settings tab:** searchable, works from the keyboard, edits apply live and keep your
  config-file comments.
- **Interface:** dark and light themes, a sidebar, focus mode and a rounded tab bar.

<!-- BENCH-SUMMARY -->

## Install
See `README.md`. Install with the portable tarball (`install.sh`, per user or system-wide) or the
`.deb`. Checksums are in `SHA256SUMS`.

## Known limitations
- **Wayland only.** There is no X11 backend yet (planned).
- **Text shaping:** no shaping engine. Ligatures are not drawn, and combining marks and ZWJ emoji
  sequences are drawn cell by cell, so complex scripts can look wrong.
- **Input methods:** no IME support (text-input-v3), so CJK input methods do not work in aer yet.
- **Accessibility:** no screen-reader support yet.
- **Terminal protocols:** no OSC 8 hyperlinks, OSC 133 prompt marks, Sixel/Kitty graphics or Kitty
  keyboard protocol.
- **Theme:** the system dark/light preference is not followed automatically; choose the theme in
  Settings.
- **Sidebar:** works by pointer and by its shortcuts; it has no arrow-key navigation of its own.
- **Platform:** x86-64 only; needs glibc 2.38 or newer.
