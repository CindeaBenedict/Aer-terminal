/* The single list of settings. X(id, section, key, type, min, max, choices, default, apply,
 * label, help). Add an entry only together with the code that applies it. */
#ifndef AIR_SETTINGS_LIST_H
#define AIR_SETTINGS_LIST_H
#define AIR_SETTINGS(X) \
    X(SHELL, "general", "shell", AIR_CFG_STR, 0, 1024, NULL, "", AIR_APPLY_NEW_SESSION, \
      "Default shell", "Command for new sessions; empty uses your login shell.") \
    X(TERM, "terminal", "term", AIR_CFG_STR, 0, 64, NULL, "xterm-256color", AIR_APPLY_NEW_SESSION, \
      "TERM value", "Terminal type advertised to programs.") \
    X(SCROLLBACK_MIB, "terminal", "scrollback-mib", AIR_CFG_INT, 0, 1024, NULL, "8", AIR_APPLY_NEW_SESSION, \
      "Scrollback budget (MiB)", "Memory budget for history per session; 0 disables scrollback.") \
    X(CLIPBOARD_WRITE, "terminal", "clipboard-write", AIR_CFG_ENUM, 0, 0, air_choice_allow, "allow", AIR_APPLY_LIVE, \
      "Programs may set the clipboard", "OSC 52 copy requests (e.g. from tmux or vim over SSH). Reading the clipboard is never allowed.") \
    X(CURSOR_STYLE, "terminal", "cursor-style", AIR_CFG_ENUM, 0, 0, air_choice_cursor, "block", AIR_APPLY_RENDER, \
      "Cursor style", "Default cursor shape; programs may change it.") \
    X(CURSOR_BLINK, "terminal", "cursor-blink", AIR_CFG_BOOL, 0, 0, NULL, "false", AIR_APPLY_RENDER, \
      "Blinking cursor", "Blinking costs a wakeup every 500 ms while focused.") \
    X(THEME, "appearance", "theme", AIR_CFG_ENUM, 0, 0, air_choice_theme, "dark", AIR_APPLY_RENDER, \
      "Theme", "Colour theme for terminal and interface.") \
    X(OPACITY, "appearance", "background-opacity", AIR_CFG_NUM, 0.1, 1.0, NULL, "1.0", AIR_APPLY_RENDER, \
      "Background opacity", "1.0 is opaque. Below 1.0 the compositor blends the background.") \
    X(PADDING, "appearance", "padding", AIR_CFG_INT, 0, 64, NULL, "8", AIR_APPLY_LAYOUT, \
      "Padding", "Space around the terminal grid in logical pixels.") \
    X(FONT_FAMILY, "font", "family", AIR_CFG_STR, 0, 256, NULL, "monospace", AIR_APPLY_FONT, \
      "Font family", "Fontconfig family name or pattern.") \
    X(FONT_SIZE, "font", "size", AIR_CFG_NUM, 5, 96, NULL, "11", AIR_APPLY_FONT, \
      "Font size (pt)", "Point size at scale 1.") \
    X(KEY_COPY, "keybindings", "copy", AIR_CFG_KEYS, 0, 256, NULL, "ctrl+shift+c", AIR_APPLY_LIVE, \
      "Copy", "Copy the selection to the clipboard.") \
    X(KEY_PASTE, "keybindings", "paste", AIR_CFG_KEYS, 0, 256, NULL, "ctrl+shift+v", AIR_APPLY_LIVE, \
      "Paste", "Paste from the clipboard.") \
    X(KEY_SEARCH, "keybindings", "search", AIR_CFG_KEYS, 0, 256, NULL, "ctrl+shift+f", AIR_APPLY_LIVE, \
      "Find", "Search the scrollback; Enter: older match, Shift+Enter: newer, Escape: close.") \
    X(KEY_FONT_BIGGER, "keybindings", "font-bigger", AIR_CFG_KEYS, 0, 256, NULL, "ctrl+shift+plus ctrl+shift+equal", \
      AIR_APPLY_LIVE, "Larger text", "Increase the font size.") \
    X(KEY_FONT_SMALLER, "keybindings", "font-smaller", AIR_CFG_KEYS, 0, 256, NULL, "ctrl+shift+minus ctrl+shift+underscore", \
      AIR_APPLY_LIVE, "Smaller text", "Decrease the font size.") \
    X(KEY_FONT_RESET, "keybindings", "font-reset", AIR_CFG_KEYS, 0, 256, NULL, "ctrl+shift+0 ctrl+shift+parenright", \
      AIR_APPLY_LIVE, "Default text size", "Reset the font size.") \
    X(KEY_PAGE_UP, "keybindings", "scroll-page-up", AIR_CFG_KEYS, 0, 256, NULL, "shift+Page_Up", AIR_APPLY_LIVE, \
      "Scroll up a page", "Scroll the history up by one screen.") \
    X(KEY_PAGE_DOWN, "keybindings", "scroll-page-down", AIR_CFG_KEYS, 0, 256, NULL, "shift+Page_Down", AIR_APPLY_LIVE, \
      "Scroll down a page", "Scroll the history down by one screen.") \
    X(KEY_SCROLL_TOP, "keybindings", "scroll-top", AIR_CFG_KEYS, 0, 256, NULL, "shift+Home", AIR_APPLY_LIVE, \
      "Scroll to top", "Show the oldest history.") \
    X(KEY_SCROLL_BOTTOM, "keybindings", "scroll-bottom", AIR_CFG_KEYS, 0, 256, NULL, "shift+End", AIR_APPLY_LIVE, \
      "Scroll to bottom", "Return to the live screen.") \
    X(KEY_NEW_TAB, "keybindings", "new-tab", AIR_CFG_KEYS, 0, 256, NULL, "ctrl+shift+t", AIR_APPLY_LIVE, \
      "New tab", "Open a tab with the default shell in the current directory.") \
    X(KEY_CLOSE, "keybindings", "close", AIR_CFG_KEYS, 0, 256, NULL, "ctrl+shift+w", AIR_APPLY_LIVE, \
      "Close pane", "Close the focused pane; the tab closes with its last pane.") \
    X(KEY_NEXT_TAB, "keybindings", "next-tab", AIR_CFG_KEYS, 0, 256, NULL, "ctrl+Tab ctrl+Page_Down", AIR_APPLY_LIVE, \
      "Next tab", "Switch to the tab on the right.") \
    X(KEY_PREV_TAB, "keybindings", "previous-tab", AIR_CFG_KEYS, 0, 256, NULL, \
      "ctrl+shift+Tab ctrl+shift+ISO_Left_Tab ctrl+Page_Up", AIR_APPLY_LIVE, "Previous tab", "Switch to the tab on the left.") \
    X(KEY_SPLIT_RIGHT, "keybindings", "split-right", AIR_CFG_KEYS, 0, 256, NULL, "alt+shift+plus alt+shift+equal", \
      AIR_APPLY_LIVE, "Split right", "Split the focused pane side by side.") \
    X(KEY_SPLIT_DOWN, "keybindings", "split-down", AIR_CFG_KEYS, 0, 256, NULL, "alt+shift+minus alt+shift+underscore", \
      AIR_APPLY_LIVE, "Split down", "Split the focused pane top and bottom.") \
    X(KEY_FOCUS_LEFT, "keybindings", "focus-left", AIR_CFG_KEYS, 0, 256, NULL, "alt+Left", AIR_APPLY_LIVE, \
      "Focus left", "Move focus to the pane on the left.") \
    X(KEY_FOCUS_RIGHT, "keybindings", "focus-right", AIR_CFG_KEYS, 0, 256, NULL, "alt+Right", AIR_APPLY_LIVE, \
      "Focus right", "Move focus to the pane on the right.") \
    X(KEY_FOCUS_UP, "keybindings", "focus-up", AIR_CFG_KEYS, 0, 256, NULL, "alt+Up", AIR_APPLY_LIVE, \
      "Focus up", "Move focus to the pane above.") \
    X(KEY_FOCUS_DOWN, "keybindings", "focus-down", AIR_CFG_KEYS, 0, 256, NULL, "alt+Down", AIR_APPLY_LIVE, \
      "Focus down", "Move focus to the pane below.") \
    X(KEY_ZOOM, "keybindings", "zoom-pane", AIR_CFG_KEYS, 0, 256, NULL, "ctrl+shift+z", AIR_APPLY_LIVE, \
      "Zoom pane", "Show the focused pane alone, or restore the split.") \
    X(KEY_RESIZE_LEFT, "keybindings", "resize-left", AIR_CFG_KEYS, 0, 256, NULL, "alt+shift+Left", AIR_APPLY_LIVE, \
      "Move divider left", "Move the nearest vertical divider of the focused pane to the left.") \
    X(KEY_RESIZE_RIGHT, "keybindings", "resize-right", AIR_CFG_KEYS, 0, 256, NULL, "alt+shift+Right", AIR_APPLY_LIVE, \
      "Move divider right", "Move the nearest vertical divider of the focused pane to the right.") \
    X(KEY_RESIZE_UP, "keybindings", "resize-up", AIR_CFG_KEYS, 0, 256, NULL, "alt+shift+Up", AIR_APPLY_LIVE, \
      "Move divider up", "Move the nearest horizontal divider of the focused pane up.") \
    X(KEY_RESIZE_DOWN, "keybindings", "resize-down", AIR_CFG_KEYS, 0, 256, NULL, "alt+shift+Down", AIR_APPLY_LIVE, \
      "Move divider down", "Move the nearest horizontal divider of the focused pane down.") \
    X(KEY_BALANCE, "keybindings", "balance-panes", AIR_CFG_KEYS, 0, 256, NULL, "ctrl+shift+b", AIR_APPLY_LIVE, \
      "Balance panes", "Give every pane of the tab an equal share.")
#endif
