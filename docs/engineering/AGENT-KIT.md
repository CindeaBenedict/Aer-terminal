# Claude Code kit — native Linux terminal (C17)

## Install in the existing project root
Inspect files first. Extract the archive into a temporary directory, then run `python3 /path/to/extracted/install.py .` from the target repository. The installer copies only missing files, skips identical files and reports conflicts; it never replaces existing configuration. Merge conflicts manually, particularly `.claude/settings.json`, `CLAUDE.md` and `AGENTS.md`. Do not copy the existing project source out or overwrite it. Add `build/`, `.claude/settings.local.json` and local benchmark artifacts to your existing .gitignore as appropriate. Review the hook before enabling trust. No plugin or tool installation is performed by this kit.

Run `python3 tools/nt-validate.py`, then restart Claude Code from the project root and run `/doctor`, `/agents`, `/context`. Run `/nt-start` for M0 and approval. After approval, `/nt-next` resumes real development. `/nt-gate` checks an integrated milestone; `/nt-status` reports current state.

## Orchestration strategy
Main session is lead; Opus for architect/security, Sonnet for implementation/test/benchmark agents. Worktree-isolated workers have file ownership rules; max two writers in parallel is a lead instruction, not a runtime quota. Reviewers with no Bash/Write/Edit tools inspect files; test workers can execute commands within existing permission rules. A worktree is not an OS security boundary. The deny rules are a small additional guard, not a complete sandbox. Enable Claude Code's native sandbox when available, use normal permissions, and inspect inherited user plugins/hooks. Never use bypass permissions.

Default: subagents, no experimental teams. Optional independent team session (more tokens, shared checkout hazards): `CLAUDE_CODE_EXPERIMENTAL_AGENT_TEAMS=1 claude`. Ask lead to assign disjoint files explicitly and use explicit worktree isolation when applicable; team members may share the checkout, so prefer subagents for code changes. Use teams for parallel research/review, not automatically. No custom agent framework or MCP service required to use this kit.

If the repo has no initial commit, review the setup first and authorize a local setup commit before using worktree agents. If the installed Claude version does not support a field, update or use serial development. Do not remove protections just to make parallelism work. Keep existing skills (Ponytail, Superpowers, clangd, Intel/low-level/Trail of Bits) if already installed and audited; project skills use the nt- prefix to avoid collisions. No external plugins are bundled or auto-enabled. The package does not install a terminal, editor, mobile app or inference server.

## References
- https://code.claude.com/docs/en/sub-agents
- https://code.claude.com/docs/en/skills
- https://code.claude.com/docs/en/settings
- https://code.claude.com/docs/en/hooks
- https://code.claude.com/docs/en/agent-teams
