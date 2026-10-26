"""在 Rider 启动前记录日志边界，启动后从进程外检测 AS 错误和编辑器就绪。"""

from __future__ import annotations

import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time
import urllib.request


PROJECT = Path(__file__).resolve().parents[2]
TOOL = "mcp__rider__xdebug_start_debugger_session"
MAX_DIAGNOSTICS = 8


class LogCursor:
    """读取新增的完整行；文件轮转或截断后从新文件开始。"""

    def __init__(self, path: Path, snapshot: dict | None = None):
        self.path = path
        self.identity = snapshot.get("identity") if snapshot else None
        self.header = snapshot.get("header") if snapshot else None
        self.offset = snapshot.get("offset", 0) if snapshot else 0
        self.pending = b""

    @staticmethod
    def snapshot(path: Path) -> dict:
        try:
            with path.open("rb") as stream:
                stat = os.fstat(stream.fileno())
                return {"identity": stat.st_ino, "header": stream.readline(256).hex(), "offset": stat.st_size}
        except FileNotFoundError:
            return {"identity": None, "header": None, "offset": 0}

    def read_lines(self) -> list[str]:
        try:
            with self.path.open("rb") as stream:
                stat = os.fstat(stream.fileno())
                header = stream.readline(256).hex()
                if stat.st_ino != self.identity or header != self.header or stat.st_size < self.offset:
                    self.offset = 0
                    self.pending = b""
                self.identity, self.header = stat.st_ino, header
                stream.seek(self.offset)
                data = stream.read(1024 * 1024)
                self.offset = stream.tell()
        except FileNotFoundError:
            return []
        parts = (self.pending + data).split(b"\n")
        self.pending = parts.pop()
        return [line.decode("utf-8", errors="replace").rstrip("\r") for line in parts]


class StartupReport:
    """关联 AS 的文件行和位置行，保留少量唯一诊断及启动标志。"""

    def __init__(self, project: Path):
        self.project = project
        self.current_file = None
        self.diagnostics = []
        self.seen = set()
        self.modal_open = False
        self.editor_initialized = False
        self.script_compile_failed = False
        self.fatal = None

    def feed(self, lines: list[str]) -> None:
        for line in lines:
            if "MODAL_OPEN" in line:
                self.modal_open = True
            if "Total Editor Startup Time" in line:
                self.editor_initialized = True
            if "Fatal error:" in line or "RequestExitWithStatus" in line:
                self.fatal = line[-400:]
            if "Angelscript:" not in line:
                continue
            message = line.split("Angelscript:", 1)[1].strip()
            path_match = re.fullmatch(r"(?:Error:\s*)?(.+\.as):", message)
            if path_match:
                path = Path(path_match[1].replace("\\", "/"))
                try:
                    self.current_file = path.relative_to(self.project).as_posix()
                except ValueError:
                    self.current_file = str(path)
            error_match = re.match(r"Error:\s*\((\d+):(\d+)\):\s*(.+)", message)
            if error_match and self.current_file:
                row, column, text = error_match.groups()
                key = (self.current_file, int(row), int(column), text)
                if key not in self.seen:
                    self.seen.add(key)
                    if len(self.diagnostics) < MAX_DIAGNOSTICS:
                        self.diagnostics.append(dict(zip(("file", "line", "column", "message"), key)))
            if "script compile errors" in message.lower() or "failed to compile" in message.lower():
                self.script_compile_failed = True

    def result(self, status: str, **extra) -> dict:
        return {
            "status": status,
            "diagnostics": self.diagnostics,
            "diagnostics_omitted": max(0, len(self.seen) - MAX_DIAGNOSTICS),
            "modal_open": self.modal_open,
            "editor_initialized": self.editor_initialized,
            **extra,
        }


def editor_pid(project: Path) -> int | None:
    if os.name != "nt":
        return None
    # 项目路径作为 PowerShell 单引号字符串传入，不执行其中的字符。
    project_literal = str(project / "YanGame.uproject").replace("'", "''")
    command = (
        "Get-CimInstance Win32_Process -Filter \"Name='UnrealEditor.exe'\" | "
        f"Where-Object {{ $_.CommandLine -and $_.CommandLine.IndexOf('{project_literal}', "
        "[StringComparison]::OrdinalIgnoreCase) -ge 0 } | "
        "Select-Object -First 1 -ExpandProperty ProcessId"
    )
    result = subprocess.run(
        ["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", command],
        capture_output=True, text=True, timeout=8, creationflags=subprocess.CREATE_NO_WINDOW,
    )
    value = result.stdout.strip()
    return int(value) if value.isdecimal() else None


def process_alive(pid: int | None) -> bool | None:
    if pid is None or os.name != "nt":
        return None
    from ctypes import wintypes
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.GetExitCodeProcess.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    handle = kernel.OpenProcess(0x1000, False, pid)
    if not handle:
        return False if ctypes.get_last_error() == 87 else None
    try:
        code = wintypes.DWORD()
        if kernel.GetExitCodeProcess(handle, ctypes.byref(code)):
            return code.value == 259
        return None
    finally:
        kernel.CloseHandle(handle)


def mcp_ready(pid: int | None) -> bool:
    try:
        with urllib.request.urlopen("http://127.0.0.1:9316/health", timeout=1) as response:
            health = json.load(response)
        return health.get("status") == "ok" and pid is not None and health.get("pid") == pid
    except (OSError, ValueError):
        return False


def wait_for_startup(project: Path, snapshot: dict, timeout: float, pid: int | None) -> dict:
    cursor = LogCursor(project / "Saved/Logs/YanGame.log", snapshot)
    report = StartupReport(project)
    started = time.monotonic()
    error_detected = None
    while True:
        report.feed(cursor.read_lines())
        elapsed = time.monotonic() - started
        if report.diagnostics or report.script_compile_failed:
            # 收集同批次的多条诊断和随后的弹窗标志，不等编辑器恢复响应。
            if error_detected is None:
                error_detected = time.monotonic()
            if report.modal_open or time.monotonic() - error_detected >= 0.5 or elapsed >= timeout:
                return report.result("script_errors", process_id=pid)
        elif report.fatal:
            return report.result("startup_failed", message=report.fatal, process_id=pid)
        elif report.modal_open:
            return report.result("modal_blocked", process_id=pid)
        elif report.editor_initialized and mcp_ready(pid):
            return report.result("ready", mcp_ready=True, process_id=pid)
        if process_alive(pid) is False:
            return report.result("process_exited", process_id=pid)
        if elapsed >= timeout:
            return report.result("timeout", timeout_seconds=timeout, process_id=pid)
        time.sleep(0.2)


def unwrap_response(value):
    if not isinstance(value, dict):
        return {}
    if isinstance(value.get("structuredContent"), dict):
        return value["structuredContent"]
    for block in value.get("content", []):
        if block.get("type") == "text":
            try:
                decoded = json.loads(block.get("text", ""))
                if isinstance(decoded, dict):
                    return decoded
            except ValueError:
                pass
    return value


def write_json(path: Path, value: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_suffix(".tmp")
    temporary.write_text(json.dumps(value, ensure_ascii=False), encoding="utf-8")
    temporary.replace(path)


def handle_hook(event: dict, project: Path, timeout: float) -> dict:
    arguments = event.get("tool_input", {})
    if event.get("tool_name") != TOOL or arguments.get("configurationName") != "YanGame":
        return {}
    root_folder = arguments.get("rootFolder")
    if root_folder and Path(root_folder).resolve() != project.resolve():
        return {}
    if not event.get("session_id") or not event.get("tool_use_id"):
        return {"systemMessage": "UE startup monitor: missing session_id/tool_use_id; no log was inspected."}
    key = hashlib.sha256(f"{event['session_id']}:{event['tool_use_id']}".encode()).hexdigest()[:24]
    state_dir = project / "Saved/Automation/StartupDiagnostics"
    state_file = state_dir / f"{key}.armed.json"
    result_file = state_dir / f"{key}.result.json"
    if event.get("hook_event_name") == "PreToolUse":
        write_json(state_file, {"armed_at": time.time(), "snapshot": LogCursor.snapshot(project / "Saved/Logs/YanGame.log")})
        return {}
    if event.get("hook_event_name") != "PostToolUse" or result_file.exists():
        return {}
    if not state_file.exists():
        result = {"status": "monitor_unarmed", "message": "PreToolUse did not capture a boundary; stale logs were not inspected."}
    else:
        state = json.loads(state_file.read_text(encoding="utf-8"))
        response = unwrap_response(event.get("tool_response", {}))
        original = event.get("tool_response", {})
        if (isinstance(original, dict) and original.get("isError")) or response.get("state") == "stopped":
            result = {"status": "launch_failed", "message": "Rider did not start the editor; inspect the current UBT build diagnostics."}
        elif not response.get("sessionId"):
            result = {"status": "launch_unconfirmed", "message": "Rider returned no debug session; startup was not assumed successful."}
        elif time.time() - state["armed_at"] > 900:
            result = {"status": "monitor_expired", "message": "Build exceeded the 15 minute monitoring boundary; no stale diagnostics were returned."}
        else:
            result = wait_for_startup(project, state["snapshot"], timeout, editor_pid(project))
    write_json(result_file, result)
    state_file.unlink(missing_ok=True)
    context = "UE startup check: " + json.dumps(result, ensure_ascii=False, separators=(",", ":"))
    return {"hookSpecificOutput": {"hookEventName": "PostToolUse", "additionalContext": context}}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--project", type=Path, default=PROJECT)
    parser.add_argument("--timeout", type=float, default=90)
    parser.add_argument("--inspect-log", type=Path, help="只读解析已有日志；不代表发生了新的启动。")
    options = parser.parse_args()
    sys.stdout.reconfigure(encoding="utf-8")
    try:
        if options.inspect_log:
            report = StartupReport(options.project)
            report.feed(options.inspect_log.read_text(encoding="utf-8", errors="replace").splitlines())
            status = "script_errors" if report.diagnostics or report.script_compile_failed else "inspected"
            output = report.result(status, historical_log=True)
        else:
            event = json.load(sys.stdin)
            output = handle_hook(event, options.project, max(0, min(options.timeout, 120)))
    except Exception as error:
        output = {"systemMessage": f"UE startup monitor failed: {type(error).__name__}: {error}"}
    print(json.dumps(output, ensure_ascii=False, separators=(",", ":")))


if __name__ == "__main__":
    main()
