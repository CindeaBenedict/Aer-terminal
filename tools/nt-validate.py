#!/usr/bin/env python3
"""Structural smoke test; requires only the Python standard library."""
from pathlib import Path
import json, re
root = Path(__file__).resolve().parents[1]
for f in ('AGENTS.md','CLAUDE.md','ROADMAP.md','docs/engineering/STATUS.md'):
    assert (root/f).is_file(), f
json.loads((root/'.claude/settings.json').read_text())
for folder, pattern in [('agents','*.md'),('skills','*/SKILL.md')]:
    seen=set()
    for path in (root/'.claude'/folder).glob(pattern):
        content=path.read_text()
        assert content.startswith('---\n'), path
        fm=content.split('---\n',2)[1]
        name=re.search(r'^name: ([a-z0-9-]+)$',fm,re.M)
        assert name and name.group(1) not in seen, path
        expected=path.stem if folder=='agents' else path.parent.name
        assert name.group(1)==expected, path
        assert re.search(r'^description: .+$',fm,re.M),path
        seen.add(name.group(1))
    print(f'{folder}: {len(seen)} definitions checked')
print('Configuration structure OK. This is not a Claude Code runtime test.')
