# ADR-0002: VT/ANSI parser
Status: Proposed (M0) — awaiting owner approval

## Decision
- **Clean-room, table-driven state machine** following the published DEC ANSI parser model (Paul Williams, vt100.net) and the xterm control-sequence documentation (ctlseqs). No code copied from any terminal; specs only.
- **Byte-stream, resumable**: all state lives in the parser struct; any sequence may be split across reads. UTF-8 is decoded inside the ground state by our own bounded decoder; invalid input yields U+FFFD per Unicode "maximal subpart" practice.
- **Fast path**: in ground state scan runs of printable ASCII and hand them to the grid in one call; the state machine handles only control bytes and non-ASCII.
- **Hard bounds**: max 32 parameters incl. colon sub-parameters (SGR `38:2::r:g:b`), each clamped to 65535; intermediates max 2; OSC payload max 4 KiB in M1 (overflow → sequence ignored, parser resyncs); DCS/APC/PM/SOS consumed and ignored in M1.
- **Interface**: the parser emits actions into `nt_term`, which applies them to the grid. Parser has no I/O and no allocation after init → directly fuzzable.
- **Responses are a permission surface**: M1 answers only DA1/DA2, DSR 5/6 (CPR), DECRQM for supported modes. No title/icon reporting, no OSC 52 clipboard read, no font/colour query echo until reviewed (these are known echo-back injection classes).
- **TERM**: `xterm-256color` for M1 (pragmatic; matches what shells expect). Ship our own terminfo entry in M2 and record deviations from xterm in `docs/engineering/CONFORMANCE.md`.

## M1 sequence scope
C0 (BEL, BS, HT, LF/VT/FF, CR), ESC 7/8/D/E/M/c, CSI CUU/CUD/CUF/CUB/CNL/CPL/CHA/CUP/HVP/VPA, ED/EL/ECH, ICH/DCH/IL/DL, SU/SD, DECSTBM, SGR (16/256/truecolor, bold/dim/italic/underline/inverse/strikethrough), DECSET/DECRST 1 (DECCKM), 7 (autowrap), 25 (cursor), 1049/47/1047 (alt screen), 2004 (bracketed paste); OSC 0/2 (title, set only). Mouse reporting and synchronized output (2026) in M2.

## Verification
Unit tests per sequence, split-at-every-byte tests, malformed UTF-8 corpus, libFuzzer+ASan/UBSan target (verified working with clang 21 here), vttest when available (not installed).
