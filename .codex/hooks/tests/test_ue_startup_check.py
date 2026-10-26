"""验证启动日志边界、错误提取和 hook 回传，避免复用旧启动的诊断。"""

import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch


SPEC = importlib.util.spec_from_file_location("startup_check", Path(__file__).resolve().parents[1] / "ue-startup-check.py")
monitor = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(monitor)


def error_log(project, line=16):
    return (
        f"Angelscript: Error: {(project / 'Script/Test.as').as_posix()}:\n"
        f"Angelscript: Error:  ({line}:34): Expected ')'\n"
        f"Angelscript: Error:  ({line}:34): Instead found reserved keyword '!'\n"
        "Angelscript: Error: Hot reload failed due to script compile errors. Keeping all old script code.\n"
        "LogMonolith: Warning: MODAL_OPEN game thread blocking\n"
    )


class StartupCheckTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.project = Path(self.directory.name)
        self.log = self.project / "Saved/Logs/YanGame.log"
        self.log.parent.mkdir(parents=True)
        self.log.write_text("Log file open, old startup\n" + error_log(self.project), encoding="utf-8")

    def event(self, name, **extra):
        return {
            "session_id": "test-session",
            "tool_use_id": "test-call",
            "hook_event_name": name,
            "tool_name": monitor.TOOL,
            "tool_input": {"configurationName": "YanGame", "rootFolder": str(self.project)},
            **extra,
        }

    def test_no_old_errors_after_arm(self):
        result = monitor.wait_for_startup(self.project, monitor.LogCursor.snapshot(self.log), 0, None)
        self.assertEqual(result["status"], "timeout")
        self.assertEqual(result["diagnostics"], [])

    def test_append_errors_and_modal(self):
        snapshot = monitor.LogCursor.snapshot(self.log)
        with self.log.open("a", encoding="utf-8") as stream:
            stream.write(error_log(self.project, 23))
        result = monitor.wait_for_startup(self.project, snapshot, 0, None)
        self.assertEqual(result["status"], "script_errors")
        self.assertEqual(len(result["diagnostics"]), 2)
        self.assertEqual(result["diagnostics"][0]["file"], "Script/Test.as")
        self.assertEqual(result["diagnostics"][0]["line"], 23)
        self.assertEqual(result["diagnostics"][0]["column"], 34)
        self.assertTrue(result["modal_open"])

    def test_rotation_to_larger_log(self):
        snapshot = monitor.LogCursor.snapshot(self.log)
        self.log.rename(self.log.with_suffix(".old"))
        self.log.write_text("Log file open, new startup\n" + "extra\n" * 100 + error_log(self.project, 44), encoding="utf-8")
        result = monitor.wait_for_startup(self.project, snapshot, 0, None)
        self.assertEqual(result["diagnostics"][0]["line"], 44)

    def test_error_at_deadline_is_not_reported_as_timeout(self):
        snapshot = monitor.LogCursor.snapshot(self.log)
        with self.log.open("a", encoding="utf-8") as stream:
            stream.write(error_log(self.project).split("LogMonolith:")[0])
        result = monitor.wait_for_startup(self.project, snapshot, 0, None)
        self.assertEqual(result["status"], "script_errors")
        self.assertFalse(result["modal_open"])

    def test_truncate_and_reuse_same_file(self):
        snapshot = monitor.LogCursor.snapshot(self.log)
        self.log.write_text("Log file open, new startup\n" + error_log(self.project, 55), encoding="utf-8")
        result = monitor.wait_for_startup(self.project, snapshot, 0, None)
        self.assertEqual(result["diagnostics"][0]["line"], 55)

    def test_partial_utf8_line_is_not_lost(self):
        cursor = monitor.LogCursor(self.log, monitor.LogCursor.snapshot(self.log))
        data = "Angelscript: Error: 中文诊断\n".encode("utf-8")
        with self.log.open("ab") as stream:
            stream.write(data[:-3])
        self.assertEqual(cursor.read_lines(), [])
        with self.log.open("ab") as stream:
            stream.write(data[-3:])
        self.assertEqual(cursor.read_lines(), ["Angelscript: Error: 中文诊断"])

    def test_ready_requires_mcp_and_startup_marker(self):
        snapshot = monitor.LogCursor.snapshot(self.log)
        with self.log.open("a", encoding="utf-8") as stream:
            stream.write("LogUnrealEdMisc: Total Editor Startup Time, took 12.0\n")
        with patch.object(monitor, "mcp_ready", return_value=False):
            self.assertEqual(monitor.wait_for_startup(self.project, snapshot, 0, None)["status"], "timeout")
        with patch.object(monitor, "mcp_ready", return_value=True):
            self.assertEqual(monitor.wait_for_startup(self.project, snapshot, 0, None)["status"], "ready")

    def test_process_exit_and_unknown_modal(self):
        snapshot = monitor.LogCursor.snapshot(self.log)
        with patch.object(monitor, "process_alive", return_value=False):
            self.assertEqual(monitor.wait_for_startup(self.project, snapshot, 0, 123)["status"], "process_exited")
        with self.log.open("a", encoding="utf-8") as stream:
            stream.write("LogMonolith: MODAL_OPEN\n")
        self.assertEqual(monitor.wait_for_startup(self.project, snapshot, 0, None)["status"], "modal_blocked")

    def test_hook_round_trip_and_duplicate_delivery(self):
        self.assertEqual(monitor.handle_hook(self.event("PreToolUse"), self.project, 0), {})
        with self.log.open("a", encoding="utf-8") as stream:
            stream.write(error_log(self.project, 27))
        post = self.event("PostToolUse", tool_response={"content": [{"type": "text", "text": json.dumps({"sessionId": "YanGame", "state": "running"})}]})
        with patch.object(monitor, "editor_pid", return_value=None):
            result = monitor.handle_hook(post, self.project, 0)
        context = result["hookSpecificOutput"]["additionalContext"]
        self.assertIn('"status":"script_errors"', context)
        self.assertIn('"line":27', context)
        self.assertLess(len(context), 1500)
        self.assertEqual(monitor.handle_hook(post, self.project, 0), {})

    def test_launch_failure_never_waits(self):
        monitor.handle_hook(self.event("PreToolUse"), self.project, 0)
        post = self.event("PostToolUse", tool_response={"isError": True, "content": []})
        with patch.object(monitor, "wait_for_startup", side_effect=AssertionError("must not wait")):
            context = monitor.handle_hook(post, self.project, 0)["hookSpecificOutput"]["additionalContext"]
        self.assertIn('"status":"launch_failed"', context)

    def test_unarmed_hook_and_other_project(self):
        context = monitor.handle_hook(self.event("PostToolUse"), self.project, 0)["hookSpecificOutput"]["additionalContext"]
        self.assertIn('"status":"monitor_unarmed"', context)
        event = self.event("PreToolUse")
        event["tool_input"]["rootFolder"] = str(self.project / "other")
        self.assertEqual(monitor.handle_hook(event, self.project, 0), {})

    def test_duplicates_are_capped(self):
        report = monitor.StartupReport(self.project)
        for index in range(12):
            report.feed(error_log(self.project, index).splitlines())
            report.feed(error_log(self.project, index).splitlines())
        result = report.result("script_errors")
        self.assertEqual(len(result["diagnostics"]), 8)
        self.assertEqual(result["diagnostics_omitted"], 16)


if __name__ == "__main__":
    unittest.main()
