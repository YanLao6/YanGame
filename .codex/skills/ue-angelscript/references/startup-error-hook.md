# Editor startup diagnostics hook

## Capability and dependencies

The project `.codex/hooks.json` registers `PreToolUse` and synchronous
`PostToolUse` handlers for `mcp__rider__xdebug_start_debugger_session`, restricted
to the `YanGame` run configuration and this project root. Python 3.10+ must be
available as `python`. The Windows editor process query uses PowerShell and
Win32 process APIs. No Python package installation is needed.

The handler is `.codex/hooks/ue-startup-check.py`. It runs outside Unreal's game
thread, so an AngelScript startup error dialog cannot block log detection.
It reads `Saved/Logs/YanGame.log`, not Rider's MSBuild logs or old diagnostics
from the AngelScript language server.

## Responsibilities and lifecycle

- `PreToolUse` captures the log identity, first line and byte offset before
  Rider builds or launches. State is keyed by session and tool invocation under
  `Saved/Automation/StartupDiagnostics/`.
- `PostToolUse` verifies that Rider created a debug session, consumes only new
  log lines, and returns when startup succeeds, AS compilation fails, a blocking
  modal appears, the editor exits, or the 90 second wait expires.
- `LogCursor` handles file rotation, truncation and incomplete UTF-8 lines.
- `StartupReport` associates AS file headings with diagnostic positions,
  deduplicates messages and limits output to eight diagnostics.
- Readiness requires `Total Editor Startup Time` and a responsive Monolith
  `/health` endpoint belonging to the same editor PID. Errors do not require
  Monolith, RiderLink, or the AS language server to connect.

The response uses `hookSpecificOutput.additionalContext`. It reports
`script_errors`, `ready`, `launch_failed`, `launch_unconfirmed`, `modal_blocked`,
`process_exited`, `startup_failed`, `timeout`, `monitor_unarmed`, or
`monitor_expired`. These are monitor outcomes, not gameplay verification.
The matching `.result.json` is the callback receipt. Repeated delivery of the
same tool invocation does not notify twice. An unarmed post-hook never reads
old errors as a new startup failure. Builds exceeding 15 minutes expire the
monitor boundary instead of reusing stale state.

## Activation and boundaries

Local hooks require a host that supports command hooks and trust of this exact
definition. Review project hooks using the client's hook settings or `/hooks`
where available, then start a session that loads the configuration. Do not edit
trust hashes or bypass trust checks. Code-mode nested MCP calls are supported
by the documented hook contract, but the active client's callback delivery must
be verified separately. Some orchestration modes do not support local hooks.

This hook waits synchronously after launch; it does not run an always-on daemon,
start turns while idle, suppress dialogs, retry compilation, close editors,
save assets, or modify scripts. Do not launch a second editor to test it while
another editor instance is already running. Fixing a script in a blocked editor
is outside the startup-only monitoring window.

The hook command currently uses the absolute workspace path, so moving the
workspace requires updating `.codex/hooks.json`. The conventional project file,
log filename, executable name and Monolith port are explicit project boundaries.
The monitor is intended for local Windows runs and the default editor log.

## Verification and fallback

Run the regression checks:

```powershell
python -B -m unittest discover -s .codex/hooks/tests -p 'test_*.py' -v
```

Read an existing log without treating it as a fresh launch:

```powershell
python -B .codex/hooks/ue-startup-check.py --inspect-log Saved/Logs/YanGame.log
```

For a host without active hooks, the same script can receive explicit pre/post
event JSON through stdin around a real Rider launch. Both events must carry the
same nonempty `session_id` and `tool_use_id`, `tool_name`, `tool_input`, and
`hook_event_name`; the post event also carries the actual MCP `tool_response`.
This verifies live detection and hook output independently of automatic callback
delivery. Report it as manual orchestration, not automatic hook activation.

Authoritative host behavior: https://learn.chatgpt.com/docs/hooks
