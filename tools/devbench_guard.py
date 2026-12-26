"""Opt-in local guard for agent processes in a renderer source checkout."""
import os
from pathlib import Path
import sys


def require_devbench():
    policy = Path.home() / ".local/state/nier-devbench/agent-policy"
    if sys.platform != "linux" or not policy.is_file():
        return
    approved = policy.read_text().strip()
    agent = any(name in os.environ for name in (
        "CODEX_THREAD_ID", "CODEX_SESSION_ID", "CLAUDECODE", "CLAUDE_CODE_ENTRYPOINT",
        "OPENCODE", "PI_CODING_AGENT_DIR", "GEMINI_CLI", "COPILOT_AGENT_MODE",
    ))
    pid = os.getppid()
    while pid > 1:
        proc = Path("/proc") / str(pid)
        try:
            if (proc / "exe").samefile(approved):
                return
        except OSError:
            pass
        try:
            if (proc / "comm").read_text().strip() in {"codex", "claude", "opencode", "pi", "copilot", "gemini", "agy"}:
                agent = True
            pid = int((proc / "stat").read_text().rsplit(")", 1)[1].split()[1])
        except (OSError, ValueError, IndexError):
            break
    if agent:
        root = Path(__file__).resolve().parents[1]
        sys.exit(f"NieR agents must use {approved} with --src {root} for builds and tests. "
                 "Use DevBench sessions, benchmarks and analysis commands for measurements.")


if __name__ == "__main__":
    require_devbench()
