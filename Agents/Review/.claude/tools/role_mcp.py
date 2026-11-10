"""角色专属本地 MCP：只读 P4 查询及显式文件范围的格式化，不接受任意命令。"""
from __future__ import annotations
import argparse
import difflib
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys

sys.stdout.reconfigure(encoding="utf-8")
MAX_BYTES = 2_000_000
CPP_SUFFIXES = {".h", ".hpp", ".cpp", ".cxx", ".cc", ".inl"}
PREVIEWS: dict[str, tuple[str, bytes]] = {}


def digest(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def checked_path(raw: str, root: Path) -> Path:
    candidate = Path(raw)
    if not candidate.is_absolute():
        candidate = root / candidate
    lexical = Path(os.path.abspath(candidate))
    for part in (lexical, *lexical.parents):
        if part.is_symlink() or (part.exists() and getattr(part.stat(follow_symlinks=False), "st_file_attributes", 0) & getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 1024)):
            raise ValueError("不接受符号链接或 junction 路径")
    resolved = lexical.resolve(strict=True)
    resolved.relative_to(root.resolve(strict=True))
    if not resolved.is_file() or resolved.stat().st_size > MAX_BYTES:
        raise ValueError("只能处理大小受限的普通文件")
    return resolved


def read_scope(scope_file: Path, root: Path) -> set[Path]:
    values = json.loads(scope_file.read_text(encoding="utf-8-sig"))
    if not isinstance(values, list) or not all(isinstance(v, str) for v in values):
        raise ValueError("文件授权范围必须是字符串数组")
    return {checked_path(value, root) for value in values}


def validate_format_path(raw: str, root: Path, scope: set[Path] | None) -> Path:
    path = checked_path(raw, root)
    relative = path.relative_to(root).parts
    lower_parts = [p.lower() for p in relative]
    if scope is not None and path not in scope:
        raise ValueError("该文件不在显式授权范围内")
    if path.suffix.lower() not in CPP_SUFFIXES or path.name.lower().endswith((".generated.h", ".gen.cpp")):
        raise ValueError("仅支持非生成的 C++ 文件；AngelScript 不套用 C++ 格式器")
    if any(p in {"thirdparty", "intermediate", "binaries", "saved", "vendor", "downloads"} for p in lower_parts):
        raise ValueError("第三方或生成目录不允许格式化")
    if not (lower_parts[0] == "source" or (lower_parts[0] == "plugins" and "source" in lower_parts)):
        raise ValueError("仅允许项目 Source 或插件 Source 下的文件")
    return path


def run_read(argv: list[str], root: Path) -> str:
    result = subprocess.run(argv, cwd=root, capture_output=True, timeout=30, shell=False)
    output = result.stdout.decode("utf-8", errors="replace") + result.stderr.decode("utf-8", errors="replace")
    if result.returncode:
        raise RuntimeError(f"查询失败（退出码 {result.returncode}）：{output[:12000]}")
    return output[:100000] + ("\n[输出已截断，请缩小查询范围]" if len(output) > 100000 else "")


def p4_query(arguments: dict, root: Path) -> str:
    p4 = shutil.which("p4")
    if not p4:
        raise RuntimeError("未找到 p4 CLI")
    mode = arguments["query"]
    prefix = [p4, "-d", str(root)]
    if mode == "opened":
        return run_read(prefix + ["opened", str(root / "...")], root)
    if mode == "changes":
        return run_read(prefix + ["changes", "-m", "10", str(root / "...")], root)
    change = arguments.get("change")
    if not isinstance(change, int) or isinstance(change, bool) or change <= 0:
        raise ValueError("describe 查询必须提供正整数 change")
    if mode == "describe":
        return run_read(prefix + ["describe", "-du", str(change)], root)
    if mode == "shelved":
        return run_read(prefix + ["describe", "-S", "-du", str(change)], root)
    raise ValueError("不支持的只读查询")


def formatted_bytes(path: Path, args: argparse.Namespace) -> bytes:
    formatter = Path(args.formatter)
    if not formatter.is_file() or digest(formatter.read_bytes()) != args.formatter_sha256:
        raise RuntimeError("格式器不存在或哈希变化，须重新核实工具版本")
    style = Path(args.style)
    if digest(style.read_bytes()) != args.style_sha256:
        raise RuntimeError("格式配置哈希变化，须重新核实格式规则")
    data = path.read_bytes()
    result = subprocess.run([str(formatter), f"--style=file:{style}", f"--assume-filename={path}"],
                            input=data, capture_output=True, timeout=30, cwd=Path(__file__).parent, shell=False)
    if result.returncode:
        raise RuntimeError(result.stderr.decode("utf-8", errors="replace"))
    return result.stdout


def format_preview(arguments: dict, args: argparse.Namespace) -> dict:
    root = Path(args.project).resolve()
    path = validate_format_path(arguments["path"], root, read_scope(Path(args.scope), root) if args.scope else None)
    original = path.read_bytes()
    output = formatted_bytes(path, args)
    original_hash = digest(original)
    PREVIEWS[str(path)] = (original_hash, output)
    diff = "".join(difflib.unified_diff(original.decode("utf-8-sig").splitlines(True), output.decode("utf-8-sig").splitlines(True),
                                         fromfile=str(path), tofile=str(path) + " (格式化预览)"))
    return {"path": str(path), "original_sha256": original_hash, "formatted_sha256": digest(output), "changed": original != output, "diff": diff[:100000]}


def format_apply(arguments: dict, args: argparse.Namespace) -> dict:
    root = Path(args.project).resolve()
    path = validate_format_path(arguments["path"], root, read_scope(Path(args.scope), root) if args.scope else None)
    previous = PREVIEWS.get(str(path))
    if previous is None:
        raise ValueError("必须先在当前 MCP 进程中预览同一文件")
    old_hash, output = previous
    if arguments["expected_sha256"] != old_hash or digest(path.read_bytes()) != old_hash:
        raise ValueError("文件已被修改或原始哈希不匹配，请重新预览")
    if arguments["formatted_sha256"] != digest(output):
        raise ValueError("输出哈希与预览不一致")
    if formatted_bytes(path, args) != output:
        raise ValueError("格式结果已变化，请重新预览")
    if digest(output) == old_hash:
        return {"changed": False, "path": str(path)}
    p4 = shutil.which("p4")
    if not p4:
        raise RuntimeError("缺少 p4，拒绝绕过版本管理写入")
    checkout = subprocess.run([p4, "-d", str(root), "-ztag", "edit", str(path)], cwd=root, capture_output=True, timeout=30, shell=False)
    text = (checkout.stdout + checkout.stderr).decode("utf-8", errors="replace")
    if checkout.returncode or "... code error" in text or not os.access(path, os.W_OK):
        raise RuntimeError(f"p4 edit 失败，未写入：{text[:4000]}")
    if digest(path.read_bytes()) != old_hash:
        raise ValueError("签出期间文件被修改，未写入")
    # 已完成预览、版本管理签出与并发校验；保留格式器输出的换行符。
    path.write_bytes(output)
    PREVIEWS.pop(str(path), None)
    return {"changed": True, "path": str(path), "sha256": digest(path.read_bytes())}


def definitions(role: str) -> list[dict]:
    tools = [{"name": "p4_read", "description": "只读查询 P4 opened、最近十次 changes、指定 CL 的 describe 或 shelved diff。不能执行任意命令，不保证未 shelve 的工作区构成冻结快照。",
              "inputSchema": {"type": "object", "properties": {"query": {"type": "string", "enum": ["opened", "changes", "describe", "shelved"]}, "change": {"type": "integer", "minimum": 1}}, "required": ["query"], "additionalProperties": False},
              "annotations": {"readOnlyHint": True, "destructiveHint": False, "openWorldHint": False}}]
    if role == "codeformat":
        tools += [
            {"name": "format_preview", "description": "对指定的单个项目 C++ 文件生成格式 diff，不写文件；应用需要单独确认。",
             "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"], "additionalProperties": False},
             "annotations": {"readOnlyHint": True, "destructiveHint": False}},
            {"name": "format_apply", "description": "请求用户确认后，应用当前进程已预览且哈希未变化的指定文件；先 p4 edit。",
             "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}, "expected_sha256": {"type": "string"}, "formatted_sha256": {"type": "string"}}, "required": ["path", "expected_sha256", "formatted_sha256"], "additionalProperties": False},
             "annotations": {"readOnlyHint": False, "destructiveHint": True}},
        ]
    return tools


def call_tool(name: str, arguments: dict, args: argparse.Namespace):
    specs = {tool["name"]: tool for tool in definitions(args.role)}
    if name not in specs:
        raise ValueError("工具不在当前角色白名单")
    schema = specs[name]["inputSchema"]
    if not isinstance(arguments, dict) or set(arguments) - set(schema["properties"]) or set(schema["required"]) - set(arguments):
        raise ValueError("参数不符合工具白名单")
    if any(not isinstance(arguments[key], str) for key in arguments if key != "change"):
        raise ValueError("字符串参数类型错误")
    if name == "p4_read":
        return p4_query(arguments, Path(args.project).resolve())
    if name == "format_preview":
        return format_preview(arguments, args)
    if name == "format_apply":
        return format_apply(arguments, args)
    raise ValueError("未知工具")


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--role", choices=["gameplay", "review", "codeformat"], required=True)
    parser.add_argument("--project", required=True)
    parser.add_argument("--scope", default="")
    parser.add_argument("--formatter", default="")
    parser.add_argument("--formatter-sha256", default="")
    parser.add_argument("--style", default="")
    parser.add_argument("--style-sha256", default="")
    args = parser.parse_args()
    for raw in sys.stdin.buffer:
        if len(raw) > MAX_BYTES:
            continue
        request = None
        try:
            request = json.loads(raw)
            if "id" not in request:
                continue
            method = request.get("method")
            if method == "initialize":
                requested = request.get("params", {}).get("protocolVersion", "2024-11-05")
                protocol = requested if requested in {"2024-11-05", "2025-03-26", "2025-06-18", "2025-11-25"} else "2024-11-05"
                result = {"protocolVersion": protocol, "capabilities": {"tools": {}}, "serverInfo": {"name": f"yan-{args.role}-tools", "version": "1.0.0"}}
            elif method == "ping":
                result = {}
            elif method == "tools/list":
                result = {"tools": definitions(args.role)}
            elif method == "tools/call":
                try:
                    params = request["params"]
                    value = call_tool(params["name"], params.get("arguments", {}), args)
                    result = {"content": [{"type": "text", "text": value if isinstance(value, str) else json.dumps(value, ensure_ascii=False)}], "isError": False}
                except Exception as error:
                    result = {"content": [{"type": "text", "text": str(error)}], "isError": True}
            else:
                response = {"jsonrpc": "2.0", "id": request["id"], "error": {"code": -32601, "message": "Method not found"}}
                print(json.dumps(response), flush=True)
                continue
            print(json.dumps({"jsonrpc": "2.0", "id": request["id"], "result": result}, ensure_ascii=False), flush=True)
        except Exception as error:
            print(json.dumps({"jsonrpc": "2.0", "id": request.get("id") if isinstance(request, dict) else None, "error": {"code": -32600, "message": str(error)}}, ensure_ascii=False), flush=True)


if __name__ == "__main__":
    main()
