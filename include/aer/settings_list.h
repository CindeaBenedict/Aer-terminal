/* The single list of settings. X(id, section, key, type, min, max, choices, default, apply,
 * label, help). Add an entry only together with the code that applies it. */
#ifndef AER_SETTINGS_LIST_H
#define AER_SETTINGS_LIST_H
#define AER_SETTINGS(X) \
    X(SHELL, "general", "shell", AER_CFG_STR, 0, 1024, NULL, "", AER_APPLY_NEW_SESSION, \
      "Default shell", "Command for new sessions; empty uses your login shell.") \
    X(TERM, "terminal", "term", AER_CFG_STR, 0, 64, NULL, "xterm-256color", AER_APPLY_NEW_SESSION, \
      "TERM value", "Terminal type advertised to programs.") \
    X(SCROLLBACK_MIB, "terminal", "scrollback-mib", AER_CFG_INT, 0, 1024, NULL, "8", AER_APPLY_NEW_SESSION, \
      "Scrollback budget (MiB)", "Memory budget for history per session; 0 disables scrollback.") \
    X(CLIPBOARD_WRITE, "terminal", "clipboard-write", AER_CFG_ENUM, 0, 0, aer_choice_allow, "allow", AER_APPLY_LIVE, \
      "Programs may set the clipboard", "OSC 52 copy requests (e.g. from tmux or vim over SSH). Reading the clipboard is never allowed.") \
    X(CURSOR_STYLE, "terminal", "cursor-style", AER_CFG_ENUM, 0, 0, aer_choice_cursor, "block", AER_APPLY_RENDER, \
      "Cursor style", "Default cursor shape; programs may change it.") \
    X(CURSOR_BLINK, "terminal", "cursor-blink", AER_CFG_BOOL, 0, 0, NULL, "false", AER_APPLY_RENDER, \
      "Blinking cursor", "Blinking costs a wakeup every 500 ms while focused.") \
    X(THEME, "appearance", "theme", AER_CFG_ENUM, 0, 0, aer_choice_theme, "dark", AER_APPLY_RENDER, \
      "Theme", "Colour theme for terminal and interface.") \
    X(OPACITY, "appearance", "background-opacity", AER_CFG_NUM, 0.1, 1.0, NULL, "1.0", AER_APPLY_RENDER, \
      "Background opacity", "1.0 is opaque. Below 1.0 the compositor blends the background.") \
    X(PADDING, "appearance", "padding", AER_CFG_INT, 0, 64, NULL, "8", AER_APPLY_LAYOUT, \
      "Padding", "Space around the terminal grid in logical pixels.") \
    X(FONT_FAMILY, "font", "family", AER_CFG_STR, 0, 256, NULL, "monospace", AER_APPLY_FONT, \
      "Font family", "Fontconfig family name or pattern.") \
    X(FONT_SIZE, "font", "size", AER_CFG_NUM, 5, 96, NULL, "11", AER_APPLY_FONT, \
      "Font size (pt)", "Point size at scale 1.")
#endif
