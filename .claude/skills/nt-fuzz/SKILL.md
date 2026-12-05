---
name: nt-fuzz
description: Test untrusted parsers and protocols with sanitizers and bounded fuzzing.
---
Identify pure parser entry points, build with ASan/UBSan and a supported fuzzer. Seed valid and malformed cases, split input and length limits. Run within explicit time/resource budget; keep corpus and crash artifacts local. Minimize reproductions, add regression tests, verify fix under sanitizer. Do not fuzz external production hosts. Report duration, corpus, failures and untested surfaces.
