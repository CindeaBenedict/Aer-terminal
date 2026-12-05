---
name: nt-terminal-engine
description: Guide VT parser, PTY, terminal grid, Unicode and incremental renderer work.
---
Use byte-stream state machine with bounded parameter/string handling. Keep incomplete input across reads; test split sequences, malformed UTF-8, graphemes, wide cells, alternate screens, resize and scroll regions. Preserve semantics independent of renderer. Avoid unbounded scrollback and unnecessary cell allocations. Test PTY child lifecycle, signals, partial I/O and terminal response permissions. Use authoritative terminal specs and record deviations.
