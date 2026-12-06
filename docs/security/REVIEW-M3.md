# Security review — M3 changes (scrollback arena, combining marks, font cache, startup overlap)

Reviewer: nt-security agent (read-only, code reading only, no tools run), base 6edfcca.
Lead verification: fixes below built with gcc/clang debug + ASan/UBSan (all tests pass), 60 s
fuzz_term clean, font-cache tamper test run by hand.

| ID | Sev | Finding | Status |
|---|---|---|---|
| H1 | High | `copy_selection` (gui.c) wrote up to 16 B per cell for history rows wider than the window (no reflow); capacity was sized for `g->cols`. Word selection could also exceed `g->cols`. | Fixed: copy range and `select_word` clamped to `g->cols`. No automated GUI test (selection is GUI-only); covered by reasoning plus the clamp. |
| M1 | Medium | Unkeyed FNV + unbounded linear probing in `mark_intern`: crafted output can build a 4095-long collision run, so every later mark walks it (CPU DoS). | Fixed: probe cap `NT_MARK_PROBES` = 32 for lookup and insert; beyond it the mark is dropped. The cost per mark is now O(32). |
| L1 | Low | Negative face index from a tampered cache passed the signature (index not hashed), so `FT_New_Face(-1)` gave a NULL `size`, which crashed later. | Fixed: index/synth flags hashed into the signature; `idx < 0` rejected; `open_face` rejects a NULL `ft->size`. Tamper test: falls back to fontconfig. |
| L2 | Low | `sscanf %d` without widths (UB on overflow). | Fixed: `%1d`/`%9d` widths. |
| L3 | Low | Temp file `path.<pid>` opened without O_EXCL; the cache directory's ownership was not checked. | Fixed: `mkostemp` (O_EXCL, 0600); the directory must be owned by euid and not group- or world-writable; the cache is read with O_NOFOLLOW. |
| L4 | Low | A stale cache that cannot be rewritten caused an endless re-open loop. | Fixed: if the rewrite fails, the stale cache is unlinked. |
| L5 | Info | `open_font` opens the new font before closing the old one, so fontconfig could run on two threads. fontconfig is thread-safe, but this breaks the stated ownership rule. | Fixed: `nt_font_quiesce` joins the old font's validator before a re-open (gui `open_font`). |
| I1 | Info | ED3 freed and re-allocated the arena (mmap churn). | Fixed: `nt_sb_reset` keeps the storage. |
| I2 | Info | A trimmed history row can end in a wide lead without its spacer. | Accepted (cosmetic, bounds-safe). |
| I3 | Info | `attach_mark` lacked an id range guard. | Fixed (defensive). |
| I4 | Info | If the validation thread cannot be created, fallback fonts are disabled. | Fixed: validation runs inline instead (stale-cache detection is skipped on that path). Not unit-tested: failure of `pthread_create` is not injectable without a seam. |
