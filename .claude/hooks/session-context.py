#!/usr/bin/env python3
"""Read-only session reminder. Never executes project code or logs credentials."""
import json
from pathlib import Path
import sys
try:
    data = json.load(sys.stdin)
    cwd = Path(data.get("cwd") or ".")
    status = cwd / "docs/engineering/STATUS.md"
    if status.is_file():
        print("Native terminal: read docs/engineering/STATUS.md and ROADMAP.md. Use /nt-start for M0, /nt-next for approved work. Respect assigned file ownership and approval boundaries.")
except (OSError, ValueError, TypeError):
    pass
