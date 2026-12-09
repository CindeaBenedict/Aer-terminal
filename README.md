# aer

A small, fast native terminal written in C17, for macOS (Apple Silicon) and Linux (Wayland).
No GUI toolkit, no web view, no background services.

## Repository layout
```
src/
  core/        terminal engine: parser, grid, Unicode width (shared)
  app/         application: event loop, panes, input, settings UI, win.h window interface (shared)
  render/      CPU renderer and themes (shared)
  font/        font.c (FreeType/fontconfig, Linux) and font_ct.c (Core Text, macOS)
  config/ layout/ pty/   settings file, tiling layouts, pseudo-terminal (shared)
  platform/
    linux/     wayland/ (window, input), dbus/ (notifications, appearance)
    macos/     AppKit window, keyboard tables, notifications
include/aer/   public headers of the engine
tests/         unit tests; tests/platform/{linux,macos} for platform-only tests
packaging/
  linux/       package.sh → .tar.gz + .deb; install.sh / uninstall.sh
  macos/       package.sh → .dmg + .zip; Info.plist.in; README for the download
  common/      third-party notices generator
site/          download page (GitHub Pages)
data/          terminfo, icons, logos, shell integration, desktop entry
docs/          engineering status, macOS port notes and proofs, experiments, benchmarks
fuzz/ proofs/  fuzz targets and CBMC proof harnesses
tools/         checks, benchmarks and helper scripts
```

## Build and test
```sh
CC=clang tools/aer-check.sh release   # or debug / sanitize; builds into build/ and runs ctest
```
Linux needs gcc or clang, cmake, ninja, pkg-config, FreeType, fontconfig, wayland, wayland-protocols
and xkbcommon headers. macOS needs the Xcode command line tools and ninja.

## Releases
- **Local:** `packaging/macos/package.sh` (on a Mac) or `packaging/linux/package.sh` (on Linux);
  output goes to `build/dist/<platform>/`.
- **GitHub:** bump `project(aer VERSION …)` in `CMakeLists.txt`, commit, then
  `git tag v0.1.0 && git push origin v0.1.0`. The `release` workflow builds both platforms and
  publishes a pre-release with the downloads and `SHA256SUMS`.
- **Download page:** `site/` is published by the `pages` workflow (Settings → Pages → Source:
  GitHub Actions). It links to the newest release automatically.

macOS builds are signed ad hoc unless `AER_SIGN_ID` (and optionally `AER_NOTARY_PROFILE`) are set;
see `packaging/macos/package.sh`.

## License
Proprietary; see `LICENSE` and `THIRD_PARTY_NOTICES.md`.
