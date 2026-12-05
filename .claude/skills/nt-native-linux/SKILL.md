---
name: nt-native-linux
description: Guide framework-free Wayland/X11 integration and renderer lifecycle.
---
Use installed protocol definitions and focused native libs; verify compositor features before use. Start with Wayland shared-memory CPU buffers, damage tracking and correct release/lifetime. Handle xkbcommon input, clipboard, scaling and shutdown; XCB later. Headless checks do not prove compositor behavior. Avoid mandatory GPU initialization or timer-driven redraws while idle. Document optional protocol fallbacks.
