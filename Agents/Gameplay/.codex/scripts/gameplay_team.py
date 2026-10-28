"""Gameplay development entry point for the shared agent team transport."""

from __future__ import annotations

import hashlib
import importlib.util
from pathlib import Path
import sys


LOCAL_SCRIPT = Path(__file__).resolve()
PROJECT = LOCAL_SCRIPT.parents[4]
SHARED_SCRIPT = PROJECT / ".codex" / "scripts" / "agent_team.py"
spec = importlib.util.spec_from_file_location("shared_agent_team", SHARED_SCRIPT)
if spec is None or spec.loader is None:
    raise RuntimeError(f"Cannot load team transport: {SHARED_SCRIPT}")
team = importlib.util.module_from_spec(spec)
spec.loader.exec_module(team)


original_snapshot = team.source_snapshot


def source_snapshot(project, name):
    snapshot = original_snapshot(project, name)
    snapshot["files"][str(LOCAL_SCRIPT)] = hashlib.sha256(LOCAL_SCRIPT.read_bytes()).hexdigest()
    return snapshot


team.source_snapshot = source_snapshot
original_agent_init = team.Agent.__init__


def agent_init(self, name, mailbox, run, run_dir, timeout=180):
    original_agent_init(self, name, mailbox, run, run_dir, timeout)
    if not run.startswith("run-"):
        return
    self.instructions = self.instructions.replace(
        "当前会话仅用于只读任务，不修改工程、不启动 UE、不构建、不提交。", ""
    )
    if name == "Gameplay":
        self.instructions += (
            "开发完成后必须向 Review 发送只读审查请求。"
            "收到 REVIEW_RESULT: FINDINGS 后最多修订两轮，每轮修订后请求复审。"
            "收到 REVIEW_RESULT: PASS 或第二轮复审结束后停止修订并报告，不再发 Review 请求。"
            "不得自行扩大用户授权的编辑器、资产、提交或运行验证范围。"
        )
    elif name == "Review":
        self.instructions += (
            "收到 Gameplay 请求后独立审查，并向 Gameplay 回复明确的结论和证据。"
            "回复首行必须是 REVIEW_RESULT: PASS 或 REVIEW_RESULT: FINDINGS；后者列出问题、文件或符号、证据和影响。"
            "只按 Review AGENTS.md 允许的范围操作 Perforce，不修改玩法实现。"
        )


team.Agent.__init__ = agent_init
original_request = team.AppServer.request


def request(self, method, params, timeout=60):
    if method in ("thread/start", "thread/resume") and params.get("cwd"):
        role = Path(params["cwd"])
        if role.parent == PROJECT / "Agents" and role.name in ("Gameplay", "Review"):
            params = dict(params, sandbox="danger-full-access")
    return original_request(self, method, params, timeout)


team.AppServer.request = request

original_drain = team.drain


def validate_review_cycle(messages):
    if not messages or messages[0]["sender"] != "Coordinator" or messages[0]["recipient"] != "Gameplay":
        raise RuntimeError("Gameplay workflow must start with a Coordinator task")
    requests = [item for item in messages if item["sender"] == "Gameplay" and item["recipient"] == "Review"]
    reviews = [item for item in messages if item["sender"] == "Review" and item["recipient"] == "Gameplay"]
    if not 1 <= len(requests) <= 3 or len(requests) != len(reviews):
        raise RuntimeError("Gameplay review cycle is incomplete or exceeded two revisions")
    for index, item in enumerate(messages[1:]):
        sender, recipient = (("Gameplay", "Review") if index % 2 == 0 else ("Review", "Gameplay"))
        if (item["sender"], item["recipient"]) != (sender, recipient):
            raise RuntimeError("Gameplay review messages are out of order")
    if any(item["status"] != "delivered" for item in messages):
        raise RuntimeError("Gameplay review cycle contains undelivered messages")
    for index, review in enumerate(reviews):
        result = review["body"].splitlines()[0].strip()
        if result not in ("REVIEW_RESULT: PASS", "REVIEW_RESULT: FINDINGS"):
            raise RuntimeError("Review reply lacks a structured result")
        if result == "REVIEW_RESULT: PASS" and index != len(reviews) - 1:
            raise RuntimeError("Gameplay continued after Review passed")
        if result == "REVIEW_RESULT: FINDINGS" and index < 2 and index == len(reviews) - 1:
            raise RuntimeError("Gameplay did not revise after Review findings")


def drain(mailbox, run, run_dir, max_turns, timeout, inspect_only=False):
    original_drain(mailbox, run, run_dir, max_turns, timeout, inspect_only)
    if run.startswith("run-") and not inspect_only:
        validate_review_cycle(mailbox.messages(run))


team.drain = drain


def main(argv=None):
    arguments = list(sys.argv[1:] if argv is None else argv)
    if arguments and arguments[0] in ("run", "drain") and "--max-turns" not in arguments:
        arguments += ["--max-turns", "8"]
    return team.main(arguments)


if __name__ == "__main__":
    raise SystemExit(main())
