import concurrent.futures
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock


SCRIPT = Path(__file__).resolve().parents[1] / "agent_team.py"
SPEC = importlib.util.spec_from_file_location("agent_team", SCRIPT)
TEAM = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(TEAM)


class MailboxTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.path = Path(self.directory.name) / "mailbox.sqlite3"
        self.mailbox = TEAM.Mailbox(self.path)
        self.mailbox.create_run("run-a")
        self.mailbox.create_run("run-b")

    def test_restart_and_runs_preserve_independent_inboxes(self):
        message_id = self.mailbox.send("run-a", "Gameplay", "Review", "审查接口")
        reopened = TEAM.Mailbox(self.path)
        self.assertEqual(reopened.messages("run-b"), [])
        self.assertEqual(reopened.messages("run-a", "Gameplay"), [])
        claimed = reopened.claim("run-a")
        self.assertEqual(claimed["id"], message_id)
        self.assertEqual(reopened.messages("run-a")[0]["status"], "processing")
        self.assertIsNone(reopened.claim("run-a"))
        reopened.finish(message_id, "delivered")
        self.assertEqual(reopened.messages("run-a")[0]["status"], "delivered")

    def test_failed_delivery_is_not_automatically_replayed(self):
        message_id = self.mailbox.send("run-a", "Coordinator", "Gameplay", "检查")
        self.mailbox.claim("run-a")
        self.mailbox.finish(message_id, "failed")
        self.assertIsNone(self.mailbox.claim("run-a"))
        self.assertEqual(self.mailbox.messages("run-a")[0]["status"], "failed")

    def test_parallel_claims_deliver_each_message_once(self):
        expected = {self.mailbox.send("run-a", "Gameplay", "Review", str(index)) for index in range(16)}
        with concurrent.futures.ThreadPoolExecutor(max_workers=4) as executor:
            claimed = list(executor.map(lambda _: self.mailbox.claim("run-a"), range(20)))
        actual = [item["id"] for item in claimed if item]
        self.assertEqual(len(actual), len(expected))
        self.assertEqual(set(actual), expected)

    def test_rejects_invalid_addresses_payloads_and_missing_run(self):
        for sender, recipient, body in [("unknown", "Review", "x"), ("Gameplay", "unknown", "x"),
                                        ("Gameplay", "Gameplay", "x"), ("Gameplay", "Review", " "),
                                        ("Gameplay", "Review", "x" * 16001)]:
            with self.subTest(sender=sender, recipient=recipient, length=len(body)):
                with self.assertRaises(ValueError):
                    self.mailbox.send("run-a", sender, recipient, body)
        with self.assertRaises(TEAM.sqlite3.IntegrityError):
            self.mailbox.send("missing", "Gameplay", "Review", "x")

    def test_turn_limit_preserves_pending_messages(self):
        self.mailbox.send("run-a", "Gameplay", "Review", "x")
        with self.assertRaisesRegex(RuntimeError, "pending messages are preserved"):
            TEAM.drain(self.mailbox, "run-a", Path(self.directory.name), 0, 1)
        self.assertEqual(self.mailbox.messages("run-a")[0]["status"], "pending")

    def mcp(self, agent, requests):
        completed = subprocess.run(
            [sys.executable, str(SCRIPT), "mcp", "--database", str(self.path), "--run", "run-a", "--agent", agent],
            input="\n".join(json.dumps(item, ensure_ascii=False) for item in requests) + "\n",
            text=True, encoding="utf-8", capture_output=True, timeout=10, check=True)
        self.assertEqual(completed.stderr, "")
        return [json.loads(line) for line in completed.stdout.splitlines()]

    def test_real_mcp_process_round_trip_and_bound_identity(self):
        sent = self.mcp("Gameplay", [
            {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-03-26"}},
            {"jsonrpc": "2.0", "method": "notifications/initialized"},
            {"jsonrpc": "2.0", "id": 2, "method": "tools/call", "params": {"name": "send_message", "arguments": {"to": "Review", "message": "你好 \"世界\"\n接口检查"}}},
        ])
        self.assertEqual(len(sent), 2)
        self.assertEqual(sent[0]["result"]["protocolVersion"], "2025-03-26")
        self.assertFalse(sent[1]["result"]["isError"])
        received = self.mcp("Review", [
            {"jsonrpc": "2.0", "id": 3, "method": "tools/call", "params": {"name": "read_messages", "arguments": {}}},
            {"jsonrpc": "2.0", "id": 4, "method": "tools/call", "params": {"name": "send_message", "arguments": {"to": "Gameplay", "message": "已核对"}}},
            {"jsonrpc": "2.0", "id": 5, "method": "tools/call", "params": {"name": "team_identity", "arguments": {}}},
        ])
        inbox = json.loads(received[0]["result"]["content"][0]["text"])["messages"]
        self.assertEqual(inbox[0]["sender"], "Gameplay")
        self.assertEqual(inbox[0]["body"], '你好 "世界"\n接口检查')
        self.assertEqual(self.mailbox.messages("run-a", "Gameplay")[0]["sender"], "Review")
        who = json.loads(received[2]["result"]["content"][0]["text"])
        self.assertEqual(who["agent"], "Review")
        self.assertEqual(len(who["skill_files"]), 1)

    def test_mcp_rejects_sender_spoofing_and_continues_after_bad_request(self):
        replies = self.mcp("Review", [
            {"id": 1, "method": "tools/call", "params": {"name": "send_message", "arguments": {"to": "Gameplay", "message": "x", "sender": "Gameplay"}}},
            {"id": 2, "method": "tools/call", "params": {"name": "unknown", "arguments": {}}},
            {"id": 3, "method": "ping"},
        ])
        self.assertIn("error", replies[0])
        self.assertIn("error", replies[1])
        self.assertEqual(replies[2]["result"], {})
        self.assertEqual(self.mailbox.messages("run-a"), [])


class ConfigTests(unittest.TestCase):
    def test_configuration_round_trip_preserves_windows_paths_and_quotes(self):
        config = {"args": [r"E:\A folder\x.py", '引号"与换行\n'], "enabled": False,
                  "skills": [{"path": "E:/skills/a/SKILL.md", "enabled": True}]}
        self.assertEqual(TEAM.tomllib.loads("value=" + TEAM.toml_value(config))["value"], config)

    def test_role_configs_are_independent_and_keep_mailbox_required(self):
        roles = {}
        for name in TEAM.discover_roles():
            config = TEAM.tomllib.loads((TEAM.PROJECT / "Agents" / name / ".codex" / "agent.toml").read_text(encoding="utf-8"))
            roles[name] = config
            self.assertTrue(config["mcp_servers"]["team"]["required"])
            self.assertEqual(config["model_reasoning_effort"], "medium")
        self.assertIn("rider", roles["Gameplay"]["mcp_servers"])
        self.assertNotIn("rider", roles["Review"]["mcp_servers"])


class ConfigurationChangeTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.project = Path(self.directory.name)
        self.add_role("Builder")
        self.add_role("Auditor")
        self.mailbox = TEAM.Mailbox(self.project / "mailbox.sqlite3", self.project)
        self.mailbox.create_run("changes")

    def add_role(self, name):
        directory = self.project / "Agents" / name / ".codex"
        directory.mkdir(parents=True)
        (directory / "agent.toml").write_text('model = "gpt-6.1-sol"\n', encoding="utf-8")
        skill = directory / "skills" / "nested" / "example" / "SKILL.md"
        skill.parent.mkdir(parents=True)
        skill.write_text('---\nname: example\ndescription: An example\n---\nBody', encoding="utf-8")
        return directory

    def test_role_add_remove_rename_and_dynamic_mailbox(self):
        self.assertEqual(TEAM.discover_roles(self.project), ("Auditor", "Builder"))
        directory = self.add_role("Researcher")
        self.mailbox.send("changes", "Builder", "Researcher", "hello")
        directory.parent.rename(directory.parent.with_name("Scholar"))
        self.assertIn("Scholar", TEAM.discover_roles(self.project))
        with self.assertRaises(ValueError):
            self.mailbox.send("changes", "Builder", "Researcher", "old address")
        (directory.parent.with_name("Scholar") / ".codex" / "agent.toml").unlink()
        self.assertNotIn("Scholar", TEAM.discover_roles(self.project))

    def test_reserved_role_rejected(self):
        self.add_role("Coordinator")
        with self.assertRaises(ValueError):
            TEAM.discover_roles(self.project)

    def test_recursive_skills_and_content_add_remove_changes_snapshot(self):
        role = self.project / "Agents" / "Builder"
        skill = TEAM.skill_files(role)[0]
        original = TEAM.digest(TEAM.source_snapshot(self.project, "Builder"))
        skill.write_text(skill.read_text(encoding="utf-8") + " changed", encoding="utf-8")
        changed = TEAM.digest(TEAM.source_snapshot(self.project, "Builder"))
        self.assertNotEqual(original, changed)
        reference = skill.parent / "references" / "rules.md"
        reference.parent.mkdir()
        reference.write_text("Constraint", encoding="utf-8")
        added = TEAM.digest(TEAM.source_snapshot(self.project, "Builder"))
        self.assertNotEqual(changed, added)
        reference.unlink()
        self.assertEqual(changed, TEAM.digest(TEAM.source_snapshot(self.project, "Builder")))
        skill.unlink()
        self.assertEqual(TEAM.skill_files(role), [])
        self.assertNotEqual(changed, TEAM.digest(TEAM.source_snapshot(self.project, "Builder")))

    def test_mcp_instructions_roster_and_environment_change_snapshot(self):
        def snapshot():
            return TEAM.digest(TEAM.source_snapshot(self.project, "Builder"))
        before = snapshot()
        config = self.project / "Agents" / "Builder" / ".codex" / "agent.toml"
        config.write_text(config.read_text(encoding="utf-8") + '\n[mcp_servers.docs]\nurl="http://localhost:123/mcp"\n', encoding="utf-8")
        self.assertNotEqual(before, snapshot())
        before = snapshot()
        (self.project / "AGENTS.md").write_text("Shared instructions", encoding="utf-8")
        self.assertNotEqual(before, snapshot())
        before = snapshot()
        self.add_role("Third")
        self.assertNotEqual(before, snapshot())
        before = snapshot()
        with mock.patch.dict(TEAM.os.environ, {"AGENT_TEAM_TEST_TOKEN": "changed"}):
            self.assertNotEqual(before, snapshot())

    def test_connection_validation_rejects_stale_fields_without_exposing_values(self):
        expected = {"docs_unique": {"url": "http://localhost:123/mcp", "env_http_headers": {"Authorization": "TOKEN"}}}
        actual = {name: TEAM.normalize_server(config) for name, config in expected.items()}
        TEAM.validate_connections(actual, expected)
        for field, value in (("url", "http://localhost:456/mcp"), ("env", {"OLD_SECRET": "do-not-print"}),
                             ("args", ["stale"]), ("http_headers", {"Authorization": "do-not-print"})):
            with self.subTest(field=field):
                bad = TEAM.copy.deepcopy(actual)
                bad["docs_unique"][field] = value
                with self.assertRaises(RuntimeError) as caught:
                    TEAM.validate_connections(bad, expected)
                self.assertNotIn("do-not-print", str(caught.exception))
        actual["inherited"] = TEAM.normalize_server({"url": "http://localhost:789/mcp"})
        with self.assertRaises(RuntimeError):
            TEAM.validate_connections(actual, expected)

    def test_tools_missing_extra_schema_description_and_status_fail_closed(self):
        contract = {"lookup": {"name": "lookup", "description": "Read docs", "inputSchema": {"type": "object"}}}
        aliases = {"docs": "docs_unique"}
        def inventory(tools, status="connected"):
            return [{"name": "docs_unique", "runtimeStatus": status, "tools": tools}]
        TEAM.validate_inventory(inventory(contract), aliases, {"docs": contract})
        variants = [{}, dict(contract, extra={"name": "extra", "inputSchema": {}}),
                    {"lookup": dict(contract["lookup"], inputSchema={"type": "string"})},
                    {"lookup": dict(contract["lookup"], description="Changed")},
                    {"lookup": dict(contract["lookup"], annotations={"readOnlyHint": False})}]
        for tools in variants:
            with self.subTest(tools=tools):
                with self.assertRaisesRegex(RuntimeError, "tool contract mismatch"):
                    TEAM.validate_inventory(inventory(tools), aliases, {"docs": contract})
        with self.assertRaisesRegex(RuntimeError, "not healthy"):
            TEAM.validate_inventory(inventory(contract, "failed"), aliases, {"docs": contract})
        with self.assertRaisesRegex(RuntimeError, "Missing tool contract"):
            TEAM.validate_inventory(inventory(contract), aliases, {})

    def test_matching_fingerprint_resumes_changed_and_legacy_start_clean(self):
        server = mock.Mock()
        server.request.return_value = {"thread": {"id": "new"}}
        params = {"cwd": str(self.project), "developerInstructions": "current only"}
        self.mailbox.thread("changes", "Builder", "old", "fingerprint-a")
        _, decision = TEAM.open_session(server, self.mailbox, "changes", "Builder", "fingerprint-a", params)
        self.assertEqual(decision, "resumed")
        self.assertEqual(server.request.call_args.args[0], "thread/resume")
        self.assertEqual(server.request.call_args.args[1]["threadId"], "old")
        _, decision = TEAM.open_session(server, self.mailbox, "changes", "Builder", "fingerprint-b", params)
        self.assertEqual(decision, "rotated")
        self.assertEqual(server.request.call_args.args, ("thread/start", params))
        self.assertNotIn("threadId", params)
        self.mailbox.thread("changes", "Builder", "legacy")
        _, decision = TEAM.open_session(server, self.mailbox, "changes", "Builder", "fingerprint-b", params)
        self.assertEqual(decision, "rotated")
        self.assertEqual(server.request.call_args.args[0], "thread/start")

    def test_migrates_legacy_database_without_resuming_unfingerprinted_history(self):
        path = self.project / "legacy.sqlite3"
        with TEAM.contextlib.closing(TEAM.sqlite3.connect(path)) as connection, connection:
            connection.execute("CREATE TABLE sessions(run TEXT,agent TEXT,thread TEXT,PRIMARY KEY(run,agent))")
            connection.execute("INSERT INTO sessions VALUES ('legacy','Builder','old-context')")
        mailbox = TEAM.Mailbox(path, self.project)
        self.assertEqual(mailbox.session("legacy", "Builder"), {"thread": "old-context", "fingerprint": ""})
        mailbox.thread("legacy", "Builder", "fresh-context", "new-config")
        self.assertEqual(mailbox.session("legacy", "Builder")["fingerprint"], "new-config")


if __name__ == "__main__":
    unittest.main()
