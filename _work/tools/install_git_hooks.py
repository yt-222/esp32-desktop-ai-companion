"""Install the repo-local git hooks (not tracked by git).

    python _work/tools/install_git_hooks.py

Currently installs a pre-commit hook that runs `_work/tools/check_secrets.py`
against the staged files, so a Wi-Fi password or API key cannot be committed by
accident. Remove with `git config --unset core.hooksPath` or by deleting
`.git/hooks/pre-commit`.
"""

import io
import pathlib
import stat
import subprocess

ROOT = pathlib.Path(__file__).resolve().parents[2]
HOOK = ROOT / ".git" / "hooks" / "pre-commit"

BODY = """#!/bin/sh
# Installed by _work/tools/install_git_hooks.py
python "$(git rev-parse --show-toplevel)/_work/tools/check_secrets.py" || {
    echo "pre-commit: secret scan failed; use 'git commit --no-verify' only if you are sure" >&2
    exit 1
}
"""


def main():
    if not (ROOT / ".git").exists():
        raise SystemExit("not a git repository")
    HOOK.parent.mkdir(parents=True, exist_ok=True)
    io.open(HOOK, "w", encoding="utf-8", newline="\n").write(BODY)
    HOOK.chmod(HOOK.stat().st_mode | stat.S_IEXEC | stat.S_IXGRP | stat.S_IXOTH)
    print(f"installed {HOOK}")
    subprocess.run(["git", "config", "core.hooksPath", ".git/hooks"], cwd=ROOT, check=False)


if __name__ == "__main__":
    main()
