/* The single list of settings. X(id, section, key, type, min, max, choices, default, apply,
 * label, help). Add an entry only together with the code that applies it. */
#ifndef AER_SETTINGS_LIST_H
#define AER_SETTINGS_LIST_H
/* Key binding defaults per platform: AER_KD(linux, macos). macOS follows its conventions:
 * Command (super) where Linux uses Ctrl+Shift. */
#ifndef AER_KD
#ifdef __APPLE__
#define AER_KD(l, m) m
#else
#define AER_KD(l, m) l
#endif
#endif
#define AER_SETTINGS(X) \
    X(SHELL, "general", "shell", AER_CFG_STR, 0, 1024, NULL, "", AER_APPLY_NEW_SESSION, \
      "Default shell", "Command for new sessions; empty uses your login shell.") \
    X(TERM, "terminal", "term", AER_CFG_STR, 0, 64, NULL, "xterm-256color", AER_APPLY_NEW_SESSION, \
      "TERM value", "Terminal type advertised to programs.") \
    X(SCROLLBACK_MIB, "terminal", "scrollback-mib", AER_CFG_INT, 0, 1024, NULL, "8", AER_APPLY_NEW_SESSION, \
      "Scrollback budget (MiB)", "Memory budget for history per session; 0 disables scrollback.") \
    X(CLIPBOARD_WRITE, "terminal", "clipboard-write", AER_CFG_ENUM, 0, 0, aer_choice_allow, "allow", AER_APPLY_LIVE, \
      "Programs may set the clipboard", "OSC 52 copy requests (e.g. from tmux or vim over SSH). Reading the clipboard is never allowed.") \
    X(NOTIFICATIONS, "terminal", "notifications", AER_CFG_ENUM, 0, 0, aer_choice_notify, "unfocused", AER_APPLY_LIVE, \
      "Desktop notifications", "Programs may post notifications (OSC 9, 99, 777): when aer is not focused, always, or never.") \
    X(CURSOR_STYLE, "terminal", "cursor-style", AER_CFG_ENUM, 0, 0, aer_choice_cursor, "block", AER_APPLY_RENDER, \
      "Cursor style", "Default cursor shape; programs may change it.") \
    X(CURSOR_BLINK, "terminal", "cursor-blink", AER_CFG_BOOL, 0, 0, NULL, "false", AER_APPLY_RENDER, \
      "Blinking cursor", "Blinking costs a wakeup every 500 ms while focused.") \
    X(THEME, "appearance", "theme", AER_CFG_ENUM, 0, 0, aer_choice_theme, "dark", AER_APPLY_RENDER, \
      "Theme", "Colour theme for terminal and interface; system follows the desktop's dark/light setting.") \
    X(OPACITY, "appearance", "background-opacity", AER_CFG_NUM, 0.1, 1.0, NULL, "1.0", AER_APPLY_RENDER, \
      "Background opacity", "1.0 is opaque. Below 1.0 the compositor blends the background.") \
    X(PADDING, "appearance", "padding", AER_CFG_INT, 0, 64, NULL, "8", AER_APPLY_LAYOUT, \
      "Padding", "Space around the terminal grid in logical pixels.") \
    X(FONT_FAMILY, "font", "family", AER_CFG_STR, 0, 256, NULL, "monospace", AER_APPLY_FONT, \
      "Font family", "Font family name (Linux: a fontconfig pattern; macOS: a Core Text name). monospace is the system default.") \
    X(FONT_SIZE, "font", "size", AER_CFG_NUM, 5, 96, NULL, "11", AER_APPLY_FONT, \
      "Font size (pt)", "Point size at scale 1.") \
    X(KEY_COPY, "keybindings", "copy", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+c", "super+c"), AER_APPLY_LIVE, \
      "Copy", "Copy the selection to the clipboard.") \
    X(KEY_PASTE, "keybindings", "paste", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+v", "super+v"), AER_APPLY_LIVE, \
      "Paste", "Paste from the clipboard.") \
    X(KEY_SEARCH, "keybindings", "search", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+f", "super+f"), AER_APPLY_LIVE, \
      "Find", "Search the scrollback; Enter: older match, Shift+Enter: newer, Escape: close.") \
    X(KEY_PALETTE, "keybindings", "command-palette", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+p", "super+shift+p"), AER_APPLY_LIVE, \
      "Command palette", "Run any action by name: type to filter, Up/Down to choose, Enter to run.") \
    X(KEY_QUICK_SELECT, "keybindings", "quick-select", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+e", "super+shift+e"), AER_APPLY_LIVE, \
      "Quick select", "Label the URLs, paths, hashes and IP addresses on screen; type a label to copy it.") \
    X(KEY_PROMPT_PREV, "keybindings", "previous-prompt", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+Up", "super+Up"), AER_APPLY_LIVE, \
      "Previous prompt", "Scroll to the previous shell prompt (needs shell integration).") \
    X(KEY_PROMPT_NEXT, "keybindings", "next-prompt", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+Down", "super+Down"), AER_APPLY_LIVE, \
      "Next prompt", "Scroll to the next shell prompt (needs shell integration).") \
    X(KEY_COPY_OUTPUT, "keybindings", "copy-last-output", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+g", "super+shift+g"), AER_APPLY_LIVE, \
      "Copy last output", "Select and copy the output of the last finished command (needs shell integration).") \
    X(KEY_COPY_MODE, "keybindings", "copy-mode", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+space", "super+shift+c"), AER_APPLY_LIVE, \
      "Copy mode", "Select with the keyboard: hjkl w b e 0 ^ $ g G H M L move, v/V select, y or Enter copies, Escape or q leaves.") \
    X(KEY_FONT_BIGGER, "keybindings", "font-bigger", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+plus ctrl+shift+equal", "super+plus super+equal"), \
      AER_APPLY_LIVE, "Larger text", "Increase the font size.") \
    X(KEY_FONT_SMALLER, "keybindings", "font-smaller", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+minus ctrl+shift+underscore", "super+minus super+underscore"), \
      AER_APPLY_LIVE, "Smaller text", "Decrease the font size.") \
    X(KEY_FONT_RESET, "keybindings", "font-reset", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+0 ctrl+shift+parenright", "super+0"), \
      AER_APPLY_LIVE, "Default text size", "Reset the font size.") \
    X(KEY_PAGE_UP, "keybindings", "scroll-page-up", AER_CFG_KEYS, 0, 256, NULL, AER_KD("shift+Page_Up", "shift+Page_Up super+Page_Up"), AER_APPLY_LIVE, \
      "Scroll up a page", "Scroll the history up by one screen.") \
    X(KEY_PAGE_DOWN, "keybindings", "scroll-page-down", AER_CFG_KEYS, 0, 256, NULL, AER_KD("shift+Page_Down", "shift+Page_Down super+Page_Down"), AER_APPLY_LIVE, \
      "Scroll down a page", "Scroll the history down by one screen.") \
    X(KEY_SCROLL_TOP, "keybindings", "scroll-top", AER_CFG_KEYS, 0, 256, NULL, AER_KD("shift+Home", "super+Home"), AER_APPLY_LIVE, \
      "Scroll to top", "Show the oldest history.") \
    X(KEY_SCROLL_BOTTOM, "keybindings", "scroll-bottom", AER_CFG_KEYS, 0, 256, NULL, AER_KD("shift+End", "super+End"), AER_APPLY_LIVE, \
      "Scroll to bottom", "Return to the live screen.") \
    X(KEY_NEW_TAB, "keybindings", "new-tab", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+t", "super+t"), AER_APPLY_LIVE, \
      "New tab", "Open a tab with the default shell in the current directory.") \
    X(KEY_CLOSE, "keybindings", "close", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+w", "super+w"), AER_APPLY_LIVE, \
      "Close pane", "Close the focused pane; the tab closes with its last pane.") \
    X(KEY_NEXT_TAB, "keybindings", "next-tab", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+Tab ctrl+Page_Down", "ctrl+Tab super+shift+braceright super+shift+bracketright"), AER_APPLY_LIVE, \
      "Next tab", "Switch to the tab on the right.") \
    X(KEY_PREV_TAB, "keybindings", "previous-tab", AER_CFG_KEYS, 0, 256, NULL, \
      AER_KD("ctrl+shift+Tab ctrl+shift+ISO_Left_Tab ctrl+Page_Up", "ctrl+shift+Tab super+shift+braceleft super+shift+bracketleft"), AER_APPLY_LIVE, "Previous tab", "Switch to the tab on the left.") \
    X(KEY_SPLIT_RIGHT, "keybindings", "split-right", AER_CFG_KEYS, 0, 256, NULL, AER_KD("alt+shift+plus alt+shift+equal", "super+d"), \
      AER_APPLY_LIVE, "Split right", "Split the focused pane side by side.") \
    X(KEY_SPLIT_DOWN, "keybindings", "split-down", AER_CFG_KEYS, 0, 256, NULL, AER_KD("alt+shift+minus alt+shift+underscore", "super+shift+d"), \
      AER_APPLY_LIVE, "Split down", "Split the focused pane top and bottom.") \
    X(KEY_FOCUS_LEFT, "keybindings", "focus-left", AER_CFG_KEYS, 0, 256, NULL, AER_KD("alt+Left", "super+alt+Left"), AER_APPLY_LIVE, \
      "Focus left", "Move focus to the pane on the left.") \
    X(KEY_FOCUS_RIGHT, "keybindings", "focus-right", AER_CFG_KEYS, 0, 256, NULL, AER_KD("alt+Right", "super+alt+Right"), AER_APPLY_LIVE, \
      "Focus right", "Move focus to the pane on the right.") \
    X(KEY_FOCUS_UP, "keybindings", "focus-up", AER_CFG_KEYS, 0, 256, NULL, AER_KD("alt+Up", "super+alt+Up"), AER_APPLY_LIVE, \
      "Focus up", "Move focus to the pane above.") \
    X(KEY_FOCUS_DOWN, "keybindings", "focus-down", AER_CFG_KEYS, 0, 256, NULL, AER_KD("alt+Down", "super+alt+Down"), AER_APPLY_LIVE, \
      "Focus down", "Move focus to the pane below.") \
    X(KEY_ZOOM, "keybindings", "zoom-pane", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+z", "super+shift+Return"), AER_APPLY_LIVE, \
      "Zoom pane", "Show the focused pane alone, or restore the split.") \
    X(KEY_RESIZE_LEFT, "keybindings", "resize-left", AER_CFG_KEYS, 0, 256, NULL, AER_KD("alt+shift+Left", "super+ctrl+Left"), AER_APPLY_LIVE, \
      "Move divider left", "Move the nearest vertical divider of the focused pane to the left.") \
    X(KEY_RESIZE_RIGHT, "keybindings", "resize-right", AER_CFG_KEYS, 0, 256, NULL, AER_KD("alt+shift+Right", "super+ctrl+Right"), AER_APPLY_LIVE, \
      "Move divider right", "Move the nearest vertical divider of the focused pane to the right.") \
    X(KEY_RESIZE_UP, "keybindings", "resize-up", AER_CFG_KEYS, 0, 256, NULL, AER_KD("alt+shift+Up", "super+ctrl+Up"), AER_APPLY_LIVE, \
      "Move divider up", "Move the nearest horizontal divider of the focused pane up.") \
    X(KEY_RESIZE_DOWN, "keybindings", "resize-down", AER_CFG_KEYS, 0, 256, NULL, AER_KD("alt+shift+Down", "super+ctrl+Down"), AER_APPLY_LIVE, \
      "Move divider down", "Move the nearest horizontal divider of the focused pane down.") \
    X(KEY_BALANCE, "keybindings", "balance-panes", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+b", "super+shift+b"), AER_APPLY_LIVE, \
      "Balance panes", "Give every pane of the tab an equal share.") \
    X(KEY_SPLIT_AUTO, "keybindings", "split-auto", AER_CFG_KEYS, 0, 256, NULL, AER_KD("alt+shift+Return", "super+alt+Return"), AER_APPLY_LIVE, \
      "Split (auto-tile)", "Split the focused pane along its longer side.") \
    X(KEY_NEXT_LAYOUT, "keybindings", "next-layout", AER_CFG_KEYS, 0, 256, NULL, AER_KD("alt+shift+space", "super+alt+space"), AER_APPLY_LIVE, \
      "Next tiling layout", "Arrange the tab's panes: columns, rows, grid, main and stack.") \
    X(KEY_SIDEBAR, "keybindings", "toggle-sidebar", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+m", "super+shift+m"), AER_APPLY_LIVE, \
      "Toggle sidebar", "Open or close the menu sidebar.") \
    X(KEY_MOVE_TAB_LEFT, "keybindings", "move-tab-left", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+Page_Up", "super+shift+Left"), AER_APPLY_LIVE, \
      "Move tab left", "Move the current tab one place to the left.") \
    X(KEY_MOVE_TAB_RIGHT, "keybindings", "move-tab-right", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+Page_Down", "super+shift+Right"), \
      AER_APPLY_LIVE, "Move tab right", "Move the current tab one place to the right.") \
    X(KEY_MENU, "keybindings", "context-menu", AER_CFG_KEYS, 0, 256, NULL, AER_KD("Menu shift+F10", "Menu shift+F10"), AER_APPLY_LIVE, \
      "Context menu", "Open the focused pane's menu at the cursor (arrows, Return and Escape operate it).") \
    X(KEY_SETTINGS, "keybindings", "settings", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+comma", "super+comma"), AER_APPLY_LIVE, \
      "Settings", "Open the Settings tab, or leave it.") \
    X(KEY_FOCUS_MODE, "keybindings", "focus-mode", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+shift+Return", "super+ctrl+Return"), AER_APPLY_LIVE, \
      "Focus mode", "Hide the title bar and sidebar so only the terminal remains; again to restore.") \
    X(KEY_LAYOUT_COLUMNS, "keybindings", "layout-columns", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+alt+1", "super+alt+1"), AER_APPLY_LIVE, \
      "Layout: Columns", "Arrange the tab's panes as columns.") \
    X(KEY_LAYOUT_ROWS, "keybindings", "layout-rows", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+alt+2", "super+alt+2"), AER_APPLY_LIVE, \
      "Layout: Rows", "Arrange the tab's panes as rows.") \
    X(KEY_LAYOUT_GRID, "keybindings", "layout-grid", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+alt+3", "super+alt+3"), AER_APPLY_LIVE, \
      "Layout: Grid", "Arrange the tab's panes as grid.") \
    X(KEY_LAYOUT_MAIN, "keybindings", "layout-main", AER_CFG_KEYS, 0, 256, NULL, AER_KD("ctrl+alt+4", "super+alt+4"), AER_APPLY_LIVE, \
      "Layout: Main and stack", "Arrange the tab's panes as main and stack.")
#endif
