# macOS port: Linux-side evidence

## gcache refactor (glyph cache shared by FreeType and Core Text backends)
- Base 14e4d94, candidate = base + `src/font/gcache.h`; gcc Release; `taskset -c 2`; interleaved, 8 runs each.
- `gcache-render-ab.txt` (raw, `bench_render build/scratch/suite/{mixed,unicode} 400 1.25`):
  mixed warm 0.3331 ± 0.0098 vs 0.3431 ± 0.0075 ms/frame (ratio 1.030, ~1 sd); unicode 0.3069 vs 0.3061
  (0.997); cold equal; pixel checksums identical.
- Deterministic check (callgrind, mixed, 40 frames): base 316,784,548 Ir, candidate 316,770,865 Ir
  (−0.004 %); `aer_font_glyph` 2,631,444 vs 2,630,911 Ir. Verdict: neutral; the wall-time delta is noise.
