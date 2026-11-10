#!/usr/bin/env python3
"""
AngelScript API MCP Server

Connects to the AngelScript LSP server (which talks to Unreal Engine) and
exposes the API browser as MCP tools for Claude Code.

Usage:
  python angelscript_api_mcp.py [--port 27099] [--wait 2]

Requires:
  pip install mcp
  node.exe on PATH
  Unreal Engine running with AngelScript plugin (port 27099)
"""

import asyncio
import json
import os
import sys
import argparse
from typing import Any, Optional

import mcp.types as types
from mcp.server import Server
from mcp.server.stdio import stdio_server

# Resolve path to the bundled AngelScript LSP server JS bundle
_SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
LSP_SERVER_PATH = os.path.normpath(os.path.join(
    _SCRIPT_DIR, '..', 'src', 'rider', 'main', 'resources', 'js',
    'angelscript-language-server.js'
))

server = Server("angelscript-api")


class LspClient:
    """Async JSON-RPC client that wraps the AngelScript LSP subprocess."""

    def __init__(self, unreal_port: int = 27099, ue_wait: float = 2.0):
        self._process: Optional[asyncio.subprocess.Process] = None
        self._request_id = 0
        self._pending: dict[int, asyncio.Future] = {}
        self._unreal_port = unreal_port
        self._ue_wait = ue_wait
        self._initialized = False
        self._init_lock = asyncio.Lock()

    async def ensure_started(self) -> None:
        async with self._init_lock:
            if not self._initialized:
                await self._start()

    async def _start(self) -> None:
        node_exe = "node.exe" if sys.platform == "win32" else "node"

        self._process = await asyncio.create_subprocess_exec(
            node_exe,
            LSP_SERVER_PATH,
            "--stdio",
            stdin=asyncio.subprocess.PIPE,
            stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.DEVNULL,
        )

        asyncio.create_task(self._read_loop())
        await self._lsp_initialize()
        self._initialized = True

    async def _read_loop(self) -> None:
        """Read JSON-RPC messages from the LSP server stdout and dispatch responses."""
        reader = self._process.stdout
        while True:
            try:
                # Read header lines until blank line
                headers: dict[str, str] = {}
                while True:
                    raw = await reader.readline()
                    if not raw:
                        return
                    line = raw.decode("utf-8").strip()
                    if not line:
                        break
                    if ":" in line:
                        k, _, v = line.partition(":")
                        headers[k.strip()] = v.strip()

                length = int(headers.get("Content-Length", 0))
                if length == 0:
                    continue

                body = await reader.readexactly(length)
                msg = json.loads(body.decode("utf-8"))

                msg_id = msg.get("id")
                if msg_id is not None:
                    future = self._pending.pop(msg_id, None)
                    if future and not future.done():
                        if "error" in msg:
                            future.set_exception(
                                RuntimeError(msg["error"].get("message", "LSP error"))
                            )
                        else:
                            future.set_result(msg.get("result"))
            except asyncio.IncompleteReadError:
                break
            except Exception:
                break

    async def _send(self, msg: dict) -> None:
        body = json.dumps(msg, ensure_ascii=False).encode("utf-8")
        header = f"Content-Length: {len(body)}\r\n\r\n".encode("utf-8")
        self._process.stdin.write(header + body)
        await self._process.stdin.drain()

    async def _request(self, method: str, params: Any = None, timeout: float = 30.0) -> Any:
        self._request_id += 1
        msg_id = self._request_id
        loop = asyncio.get_running_loop()
        future: asyncio.Future = loop.create_future()
        self._pending[msg_id] = future

        msg: dict = {"jsonrpc": "2.0", "id": msg_id, "method": method}
        if params is not None:
            msg["params"] = params

        await self._send(msg)
        return await asyncio.wait_for(future, timeout=timeout)

    async def _notify(self, method: str, params: Any = None) -> None:
        msg: dict = {"jsonrpc": "2.0", "method": method}
        if params is not None:
            msg["params"] = params
        await self._send(msg)

    async def _lsp_initialize(self) -> None:
        """LSP handshake: initialize → initialized → didChangeConfiguration."""
        await self._request("initialize", {
            "processId": os.getpid(),
            "capabilities": {},
            "rootUri": None,
            "workspaceFolders": None,
        })
        await self._notify("initialized", {})

        # Mirror settings from AngelScriptLspSettingsSync.kt
        await self._notify("workspace/didChangeConfiguration", {
            "settings": {
                "UnrealAngelscript": {
                    "unrealConnectionPort": self._unreal_port,
                    "scriptIgnorePatterns": ["**/Saved/**", "**/.plastic/**"],
                    "insertParenthesisOnFunctionCompletion": False,
                    "mathCompletionShortcuts": True,
                    "completion": {"dependencyRestrictions": []},
                    "diagnosticsForUnrealNamingConvention": True,
                    "markUnreadVariablesAsUnused": False,
                    "correctFloatLiteralsWhenExpectingDoublePrecision": False,
                    "inlayHints": {
                        "inlayHintsEnabled": True,
                        "parameterHintsForConstants": True,
                        "parameterHintsForComplexExpressions": True,
                        "parameterReferenceHints": True,
                        "parameterHintsForSingleParameterFunctions": False,
                        "typeHintsForAutos": True,
                        "typeHintsForAutoIgnoredTypes": [],
                        "parameterHintsIgnoredParameterNames": [
                            "Object", "Actor", "FunctionName", "Value", "InValue",
                            "NewValue", "Condition", "Parameters", "Params",
                        ],
                        "parameterHintsIgnoredFunctionNames": [],
                    },
                    "inlineValues": {
                        "showInlineValueForFunctionThisObject": True,
                        "showInlineValueForLocalVariables": True,
                        "showInlineValueForParameters": True,
                        "showInlineValueForMemberAssignment": True,
                    },
                    "codeLenses": {"showCreateBlueprintClasses": ["AActor", "UUserWidget"]},
                    "projectCodeGeneration": {"enable": False, "generators": []},
                }
            }
        })

        # Allow the LSP server to establish its TCP connection to Unreal Engine
        if self._ue_wait > 0:
            await asyncio.sleep(self._ue_wait)

    # --- Public API methods ---

    async def get_api(self, root: str = "") -> list:
        result = await self._request("angelscript/getAPI", root)
        return result if isinstance(result, list) else []

    async def get_api_details(self, item_id: Any) -> str:
        result = await self._request("angelscript/getAPIDetails", item_id)
        return result if isinstance(result, str) else ""

    async def search_api(self, query: str) -> list:
        result = await self._request("angelscript/getAPISearch", query)
        return result if isinstance(result, list) else []


# Singleton LSP client (created during server startup)
_lsp_client: Optional[LspClient] = None


def _format_items(items: list) -> str:
    """Return a JSON array string of API items, ready for follow-up detail lookups."""
    if not items:
        return "[]"
    out = []
    for item in items:
        label = item.get("label", "")
        item_type = item.get("type", "unknown")
        item_id = item.get("id", label)
        data = item.get("data")
        expandable = item_type in ("namespace", "class", "struct", "enum")
        entry: dict = {
            "label": label,
            "type": item_type,
            "id": item_id,
            "expandable": expandable,
        }
        # 'data' is what getAPIDetails actually expects; fall back to id
        if data is not None:
            entry["details_param"] = data
        else:
            entry["details_param"] = item_id
        out.append(entry)
    return json.dumps(out, ensure_ascii=False, indent=2)


@server.list_tools()
async def list_tools() -> list[types.Tool]:
    return [
        types.Tool(
            name="angelscript_search",
            description=(
                "Search the Unreal Engine AngelScript API for classes, functions, variables, "
                "and other symbols by name. Returns a JSON array of matching items. "
                "Each item has: label, type, id, expandable, and details_param. "
                "Pass details_param to angelscript_get_details for full documentation. "
                "Requires Unreal Engine to be running with the AngelScript plugin."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "query": {
                        "type": "string",
                        "description": "Name or partial name to search (minimum 2 characters).",
                    }
                },
                "required": ["query"],
            },
        ),
        types.Tool(
            name="angelscript_get_api",
            description=(
                "Browse the AngelScript API tree. "
                "Call with empty root to get top-level namespaces and classes. "
                "Call with an 'id' from a previous result to expand a namespace/class and see its members. "
                "Returns a JSON array of items with label, type, id, expandable, and details_param fields."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "root": {
                        "type": "string",
                        "description": (
                            "ID of the namespace or class to expand. "
                            "Use empty string '' for the top-level API tree."
                        ),
                    }
                },
                "required": [],
            },
        ),
        types.Tool(
            name="angelscript_get_details",
            description=(
                "Get full documentation for a specific AngelScript API item: "
                "function signatures, parameters, return types, and usage notes. "
                "Pass the details_param value from angelscript_search or angelscript_get_api."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "details_param": {
                        "description": (
                            "The details_param value from a previous angelscript_search or "
                            "angelscript_get_api call. Can be a string ID or a data object."
                        ),
                    }
                },
                "required": ["details_param"],
            },
        ),
    ]


@server.call_tool()
async def call_tool(name: str, arguments: dict) -> list[types.TextContent]:
    if _lsp_client is None:
        return [types.TextContent(type="text", text="Error: MCP server not initialized.")]

    try:
        await _lsp_client.ensure_started()

        if name == "angelscript_search":
            query = str(arguments.get("query", ""))
            if len(query) < 2:
                return [types.TextContent(type="text", text="Error: query must be at least 2 characters.")]
            items = await _lsp_client.search_api(query)
            return [types.TextContent(type="text", text=_format_items(items))]

        elif name == "angelscript_get_api":
            root = str(arguments.get("root", ""))
            items = await _lsp_client.get_api(root)
            return [types.TextContent(type="text", text=_format_items(items))]

        elif name == "angelscript_get_details":
            param = arguments.get("details_param")
            if param is None:
                return [types.TextContent(type="text", text="Error: details_param is required.")]
            docs = await _lsp_client.get_api_details(param)
            if not docs or not docs.strip():
                return [types.TextContent(type="text", text="No documentation available for this item.")]
            return [types.TextContent(type="text", text=docs)]

        else:
            return [types.TextContent(type="text", text=f"Unknown tool: {name}")]

    except asyncio.TimeoutError:
        return [types.TextContent(
            type="text",
            text=(
                "Timeout: no response from AngelScript LSP server. "
                "Make sure Unreal Engine is running with the AngelScript plugin on port "
                f"{_lsp_client._unreal_port}."
            ),
        )]
    except Exception as exc:
        return [types.TextContent(type="text", text=f"Error: {exc}")]


async def _run(unreal_port: int, ue_wait: float) -> None:
    global _lsp_client
    _lsp_client = LspClient(unreal_port=unreal_port, ue_wait=ue_wait)

    async with stdio_server() as (read_stream, write_stream):
        await server.run(
            read_stream,
            write_stream,
            server.create_initialization_options(),
        )


def main() -> None:
    parser = argparse.ArgumentParser(description="AngelScript API MCP Server for Claude Code")
    parser.add_argument("--port", type=int, default=27099,
                        help="Unreal Engine AngelScript connection port (default: 27099)")
    parser.add_argument("--wait", type=float, default=2.0,
                        help="Seconds to wait for LSP→UE connection after init (default: 2)")
    args = parser.parse_args()

    if not os.path.isfile(LSP_SERVER_PATH):
        print(
            f"Error: AngelScript LSP bundle not found at:\n  {LSP_SERVER_PATH}\n"
            "Build the plugin first (gradle build) to generate the JS bundle.",
            file=sys.stderr,
        )
        sys.exit(1)

    asyncio.run(_run(unreal_port=args.port, ue_wait=args.wait))


if __name__ == "__main__":
    main()
