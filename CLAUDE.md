@AGENTS.md

# Claude Code session guidance
You are the lead engineer. Read the status and roadmap before work. Use the `nt-*` project agents by name; the main session owns coordination and integration. Prefer existing installed skills (Ponytail for simplicity; Superpowers for workflow; clangd, Low-Level Dev Skills, Intel and Trail of Bits when relevant). Do not invoke every plugin on every task. Use project skills for repeatable gates. `/nt-start` is the first-run workflow; `/nt-next` resumes approved work; `/nt-gate` checks an integrated milestone; `/nt-status` reports actual progress.

## Compact instructions
Preserve current milestone/task, base commit, agent ownership/worktree refs, approval boundaries, decisions, test commands/results, benchmark evidence, known risks, blockers and next action. Persist these in docs/engineering/STATUS.md before ending. Do not reconstruct history from guesses.
