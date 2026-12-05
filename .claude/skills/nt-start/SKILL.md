---
name: nt-start
description: Initialize M0 and prepare an architecture approval gate.
disable-model-invocation: true
---
Read AGENTS.md, PRODUCT.md and ROADMAP. Inspect git status, installed Claude plugins, C toolchain, kernel, CPU, GPU and display server. Do not install dependencies or read secrets. Delegate focused architecture research to nt-architect and competitor/benchmark design to nt-performance if a safe committed worktree exists; otherwise work serially. Draft ADRs for terminal parser, grid, renderer, PTY/session model and dependencies. Establish reproducible baseline where possible; mark missing measurements honestly. Present architecture, risks and smallest M1 vertical slice for owner approval before production work. Update STATUS.
