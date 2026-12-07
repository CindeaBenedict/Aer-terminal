# aer

**Nothing unnecessary.** A native terminal for Linux, written in C17. It is small, starts in a few
milliseconds and has a quiet Swiss-style interface.

<!-- BENCH-SUMMARY -->

## What it is
- **Native Wayland.** It talks to the compositor directly, with no GTK, Qt, Electron or web view.
  The CPU renderer draws into shared memory with damage tracking.
- **Small.** The single binary is about 300 KB. At run time it needs only glibc, fontconfig,
  FreeType, libwayland-client and libxkbcommon.
- **Fast to start.** The shell starts before the window appears. A persistent font-match cache
  keeps fontconfig off the startup path.
- **No background services.** It runs no daemon, makes no network requests and loads no plugins.

## Features
- **Tabs:** rounded tab bar; drag to reorder; tab and pane context menus.
- **Splits and tiling:** split right, down or auto; focus, resize, zoom and balance panes; four
  layouts (columns, rows, grid, main and stack) with thumbnails and `ctrl+alt+1…4`.
- **Interface:** a sidebar with tabs, panes and layouts; focus mode hides everything except the
  terminal.
- **Settings tab** (`ctrl+comma`):
  - searchable and usable from the keyboard;
  - edits are validated and saved to `~/.config/aer/aer.conf`, with your comments preserved, and
    applied immediately.
- **Themes:** dark and light, with the exact aer palettes.
- **Fonts:** any fontconfig family; bold and italic; colour emoji; CJK fallback.
- **Terminal:**
  - xterm-compatible; truecolor; synchronized output (mode 2026); bracketed paste; focus events;
  - mouse reporting (X10, 1000/1002/1003, SGR 1006 and SGR-pixels 1016);
  - OSC 52 clipboard write, which you can turn off; reads are never answered;
  - OSC 7 working directory; reflow on resize; scrollback search;
  - its own `aer` terminfo entry.
- **Shell integration** (Bash, Zsh, Fish): jump between prompts and copy the last command's
  output; see below.
- **Quick select** (`ctrl+shift+e`): labels the URLs, paths, hashes and IP addresses on screen;
  type a label to copy one. **Copy mode** (`ctrl+shift+space`): select with vim keys.
  **Command palette** (`ctrl+shift+p`): run any action by name.
- **Keybindings:** every one can be rebound, in Settings or in the config file.

## Install
Requires an x86-64 Linux system with a Wayland compositor and glibc 2.38 or newer: Ubuntu 24.04+,
Debian 13+, Fedora 39+, Arch and others.

```sh
tar xf aer-1.0.0-x86_64-linux.tar.gz
cd aer-1.0.0-x86_64-linux
./install.sh             # per user, into ~/.local (no root)
# sudo ./install.sh /usr/local   # system-wide
```

On Debian or Ubuntu you can use the package instead: `sudo apt install ./aer_1.0.0_amd64.deb`.

Check the download first: `sha256sum -c SHA256SUMS`.

**Uninstall:** run `./uninstall.sh` (or `./uninstall.sh /usr/local`). It removes exactly the files
`install.sh` installed and keeps your configuration.

## Configure
Open Settings with `ctrl+comma`, or edit `~/.config/aer/aer.conf`. An existing configuration from
earlier builds (`~/.config/air/air.conf` or `~/.config/nt/nt.conf`) is read automatically.

| Action | Keys |
|---|---|
| New tab / close | `ctrl+shift+t` / `ctrl+shift+w` |
| Split right / down / auto | `alt+shift+plus` / `alt+shift+minus` / `alt+shift+Return` |
| Move focus / resize | `alt+arrows` / `alt+shift+arrows` |
| Layouts | `ctrl+alt+1…4`, next: `alt+shift+space` |
| Zoom pane / focus mode | `ctrl+shift+z` / `ctrl+shift+Return` |
| Sidebar / Settings | `ctrl+shift+m` / `ctrl+comma` |
| Copy / paste / search | `ctrl+shift+c` / `ctrl+shift+v` / `ctrl+shift+f` |

| Previous / next prompt | `ctrl+shift+Up` / `ctrl+shift+Down` |
| Copy last command output | `ctrl+shift+g` |
| Quick select / copy mode / palette | `ctrl+shift+e` / `ctrl+shift+space` / `ctrl+shift+p` |

### Shell integration
Prompt jumps and copy-last-output need your shell to mark its prompts. aer sets
`TERM_PROGRAM=aer`; add one line to your shell's startup file (use `/usr/share/aer` instead of
`~/.local/share/aer` for a system-wide or `.deb` install):

```sh
# ~/.bashrc (bash 4.4 or newer)
[ "$TERM_PROGRAM" = aer ] && . ~/.local/share/aer/shell-integration/aer.bash
# ~/.zshrc
[[ $TERM_PROGRAM == aer ]] && . ~/.local/share/aer/shell-integration/aer.zsh
# ~/.config/fish/config.fish
test "$TERM_PROGRAM" = aer; and source ~/.local/share/aer/shell-integration/aer.fish
```

The scripts only print terminal marks (OSC 133) and the working directory (OSC 7). Fish 4 marks
prompts by itself; its script then only reports the directory.

<!-- BENCH-DETAIL -->

## Licence
aer is proprietary software; see `LICENSE`. Third-party notices are in `THIRD_PARTY_NOTICES.md`.
