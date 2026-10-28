"""Opt-in local protocol integration checks; these do not start model turns."""

import json
import os
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import tempfile
import threading
import unittest

from test_agent_team import TEAM


@unittest.skipUnless(os.environ.get("AGENT_TEAM_LIVE_TESTS") == "1", "set AGENT_TEAM_LIVE_TESTS=1 to exercise the installed local runtime")
class LiveIsolationTests(unittest.TestCase):
    def setUp(self):
        state = TEAM.PROJECT / "Saved" / "AgentTeam"
        state.mkdir(parents=True, exist_ok=True)
        self.directory = tempfile.TemporaryDirectory(dir=state, prefix="integration-")
        self.addCleanup(self.directory.cleanup)
        self.project = Path(self.directory.name)
        for name in ("Builder", "Auditor"):
            role = self.project / "Agents" / name / ".codex"
            role.mkdir(parents=True)
            (role / "agent.toml").write_text('model="gpt-6.1-sol"\nmodel_reasoning_effort="medium"\n', encoding="utf-8")
            skill = role / "skills" / "nested" / "shared" / "SKILL.md"
            skill.parent.mkdir(parents=True)
            skill.write_text('---\nname: shared\ndescription: Role local shared name\n---\nLocal rules', encoding="utf-8")
        self.mailbox = TEAM.Mailbox(self.project / "mailbox.sqlite3", self.project)
        self.mailbox.create_run("integration")
        self.logs = self.project / "logs"
        self.logs.mkdir()

    def start(self, name):
        agent = TEAM.Agent(name, self.mailbox, "integration", self.logs)
        try:
            result = agent.start()
            agent.server.request("thread/inject_items", {"threadId": result["thread"], "items": [
                {"type": "message", "role": "user", "content": [{"type": "input_text", "text": "Local protocol integration history; do not perform work."}]}]})
            return result
        finally:
            agent.close()

    def test_dynamic_roles_nested_same_name_skills_and_unchanged_resume(self):
        first = self.start("Builder")
        other = self.start("Auditor")
        resumed = self.start("Builder")
        self.assertEqual(first["skills"], ["shared"])
        self.assertEqual(other["skills"], ["shared"])
        self.assertNotEqual(first["mcp_servers"]["team"], other["mcp_servers"]["team"])
        self.assertEqual(resumed["thread"], first["thread"])
        self.assertEqual(resumed["session"], "resumed")
        self.assertEqual(resumed["fingerprint"], first["fingerprint"])

    def test_skill_edit_delete_role_rename_rotate_and_do_not_reuse_history(self):
        first = self.start("Builder")
        skill = TEAM.skill_files(self.project / "Agents" / "Builder")[0]
        skill.write_text(skill.read_text(encoding="utf-8") + "\nDifferent rules", encoding="utf-8")
        edited = self.start("Builder")
        self.assertEqual(edited["session"], "rotated")
        self.assertNotEqual(first["thread"], edited["thread"])
        skill.unlink()
        removed = self.start("Builder")
        self.assertEqual(removed["skills"], [])
        self.assertEqual(removed["session"], "rotated")
        (self.project / "Agents" / "Builder").rename(self.project / "Agents" / "Maker")
        renamed = self.start("Maker")
        self.assertEqual(renamed["session"], "created")
        self.assertNotEqual(removed["thread"], renamed["thread"])

    def test_same_name_mcp_uses_declared_transport_only_and_tool_drift_is_blocked(self):
        role = self.project / "Agents" / "Builder" / ".codex"
        config = role / "agent.toml"
        base = config.read_text(encoding="utf-8")
        def external(extra):
            return base + '\n[mcp_servers.rider]\ncommand=' + json.dumps(TEAM.sys.executable) + '\nargs=' + TEAM.toml_value([
                str(TEAM.Path(TEAM.__file__).resolve()), "mcp", "--database", str(self.mailbox.path),
                "--run", "integration", "--agent", "Builder", "--project", str(self.project)]) + extra + '\n'
        config.write_text(external(''), encoding="utf-8")
        agent = TEAM.Agent("Builder", self.mailbox, "integration", self.logs)
        try:
            with self.assertRaisesRegex(RuntimeError, "Missing tool contract"):
                agent.start()
            effective, tools = agent.inventory(capture=True)
            actual = effective["mcp_servers"][agent.aliases["rider"]]
            self.assertNotIn("url", actual)
            self.assertEqual(actual["command"], TEAM.sys.executable)
            (role / "mcp-tools.json").write_text(json.dumps({"version": 1, "servers": {"rider": tools["rider"]}}), encoding="utf-8")
        finally:
            agent.close()
        first = self.start("Builder")
        config.write_text(external('\n[mcp_servers.rider.env]\nAGENT_TEAM_CONNECTION_TEST="changed"'), encoding="utf-8")
        changed = self.start("Builder")
        self.assertEqual(changed["session"], "rotated")
        self.assertNotEqual(first["thread"], changed["thread"])
        locked = json.loads((role / "mcp-tools.json").read_text(encoding="utf-8"))
        locked["servers"]["rider"]["send_message"]["inputSchema"]["properties"]["message"]["maxLength"] = 10
        (role / "mcp-tools.json").write_text(json.dumps(locked), encoding="utf-8")
        with self.assertRaisesRegex(RuntimeError, "tool contract mismatch"):
            self.start("Builder")

    def test_same_name_http_endpoint_change_rotates_with_verified_configuration(self):
        tools = [{"name": "lookup", "description": "Read local fixture", "inputSchema": {"type": "object", "properties": {}}}]

        class Handler(BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, *_):
                pass

            def do_GET(self):
                self.send_response(405)
                self.send_header("Content-Length", "0")
                self.end_headers()

            def do_POST(self):
                request = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
                if "id" not in request:
                    self.send_response(202)
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return
                if request["method"] == "initialize":
                    result = {"protocolVersion": request["params"]["protocolVersion"], "capabilities": {"tools": {}},
                              "serverInfo": {"name": "local-http-fixture", "version": "1"}}
                elif request["method"] == "tools/list":
                    result = {"tools": tools}
                else:
                    result = {}
                body = json.dumps({"jsonrpc": "2.0", "id": request["id"], "result": result}).encode()
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

        endpoints = []
        for _ in range(2):
            server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
            server.daemon_threads = True
            threading.Thread(target=server.serve_forever, daemon=True).start()
            self.addCleanup(server.server_close)
            self.addCleanup(server.shutdown)
            endpoints.append(f"http://127.0.0.1:{server.server_port}/mcp")
        role = self.project / "Agents" / "Builder" / ".codex"
        config = role / "agent.toml"
        base = config.read_text(encoding="utf-8")
        (role / "mcp-tools.json").write_text(json.dumps({"version": 1, "servers": {"rider": TEAM.tool_map(tools)}}), encoding="utf-8")
        results = []
        for endpoint in endpoints:
            config.write_text(base + '\n[mcp_servers.rider]\nurl=' + json.dumps(endpoint) + '\n', encoding="utf-8")
            agent = TEAM.Agent("Builder", self.mailbox, "integration", self.logs)
            try:
                result = agent.start()
                effective, _ = agent.inventory(agent.thread_id)
                self.assertEqual(effective["mcp_servers"][agent.aliases["rider"]]["url"], endpoint)
                self.assertNotIn("command", effective["mcp_servers"][agent.aliases["rider"]])
                results.append(result)
            finally:
                agent.close()
        self.assertEqual(results[1]["session"], "rotated")
        self.assertNotEqual(results[0]["thread"], results[1]["thread"])
