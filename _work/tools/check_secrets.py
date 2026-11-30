"""Fail a commit when credentials or private LAN details would be published.

    python _work/tools/check_secrets.py            # staged changes (pre-commit)
    python _work/tools/check_secrets.py --all      # every tracked file
    python _work/tools/check_secrets.py FILE ...   # explicit files

The local `sdkconfig` keeps the real Wi-Fi password and cloud keys and is
git-ignored on purpose; only `sdkconfig.defaults`, `Kconfig.projbuild` and the
markdown docs are expected in the repository, and all three must stay clean.

Exit code 0 means clean, 1 means at least one finding.
"""

import re
import subprocess
import sys

# (name, pattern) — matched per line, so the report can point at file:line.
RULES = [
    ("wifi password", re.compile(r'CONFIG_COMPANION_WIFI_PASSWORD\s*=\s*"([^"]+)"')),
    ("wifi ssid", re.compile(r'CONFIG_COMPANION_WIFI_SSID\s*=\s*"([^"]+)"')),
    ("cloud api key", re.compile(r'CONFIG_COMPANION_CLOUD_API_KEY\s*=\s*"([^"]+)"')),
    ("llm api key", re.compile(r'CONFIG_COMPANION_LLM_API_KEY\s*=\s*"([^"]+)"')),
    ("kconfig password default", re.compile(r'default\s+"([^"]{4,})"\s*(?:#.*)?$')),
    ("api key literal", re.compile(r"\b(sk-[A-Za-z0-9_-]{16,})")),
    ("bearer token", re.compile(r"Bearer\s+([A-Za-z0-9._-]{20,})")),
]

# Lines that are allowed to look like a credential because they are examples.
ALLOW = (
    '""',
    "<password>",
    "<ssid>",
    "<api-key>",
    "your-ssid",
    "your-password",
    "YOUR_API_KEY",
    "${",
)


def git(*args):
    return subprocess.run(
        ["git", *args], capture_output=True, text=True, check=False
    ).stdout


def targets(argv):
    if "--all" in argv:
        return [p for p in git("ls-files").splitlines() if p]
    if len(argv):
        return [a for a in argv if not a.startswith("--")]
    staged = git("diff", "--cached", "--name-only", "--diff-filter=ACMR")
    return [p for p in staged.splitlines() if p]


def scan(path):
    findings = []
    try:
        with open(path, "r", encoding="utf-8", errors="ignore") as fh:
            for number, line in enumerate(fh, 1):
                for name, pattern in RULES:
                    for match in pattern.finditer(line):
                        value = match.group(1) if match.groups() else match.group(0)
                        if any(token in value for token in ALLOW):
                            continue
                        if name == "kconfig password default" and not re.search(
                            r"password|secret|key|ssid", line, re.I
                        ):
                            continue
                        findings.append((path, number, name, value))
    except OSError:
        pass
    return findings


def main():
    files = targets(sys.argv[1:])
    if not files:
        print("check_secrets: nothing to scan")
        return 0

    findings = []
    for path in files:
        findings.extend(scan(path))

    for path, number, name, value in findings:
        shown = value if len(value) <= 6 else value[:3] + "***" + value[-2:]
        print(f"{path}:{number}: {name} -> {shown}")
    if findings:
        print(f"check_secrets: {len(findings)} finding(s); commit refused")
        return 1
    print(f"check_secrets: {len(files)} file(s) clean")
    return 0


if __name__ == "__main__":
    sys.exit(main())
