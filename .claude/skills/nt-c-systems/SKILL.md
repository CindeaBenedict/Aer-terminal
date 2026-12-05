---
name: nt-c-systems
description: Apply C17 ownership, error handling and Linux native coding conventions.
---
Use explicit owned/borrowed lifetimes, checked size arithmetic, bounded buffers and cleanup on failure. Prefer clear structs and functions; no unnecessary allocators or generic object layers. GCC/Clang warnings, compile_commands.json, debug and sanitizer builds. Separate platform interfaces and testable pure code. Check syscall return values and partial I/O, EINTR/EAGAIN; never assume NUL termination for byte streams. Document invariants at API boundaries.
