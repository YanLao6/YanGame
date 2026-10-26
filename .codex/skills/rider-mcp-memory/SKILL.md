---
name: rider-mcp-memory
description: "Use when querying AngelScript APIs or saved UE asset properties through Rider MCP, or editing assets with ue_execute_python. Explains result limits, ref lookup failures and partial execution. Does not replace live tool schemas or provide gameplay implementation rules."
type: reference
tags: [rider, mcp, unreal, angelscript, editor]
requires: []
---

# Rider MCP Usage Contracts

Workspace guidance for the Rider tools observed on 2026-10-26/27. This skill supplements tool descriptions; it does not override server descriptions, patch plugin binaries, or implement new response fields. Discover the currently available tools and use their current schemas. Recheck observations after plugin upgrades.

## AngelScript API search and details

`angelscript_search_api` searches the editor-exported script API, which can differ from C++ names. Pass the returned `ref` unchanged to `angelscript_get_api_details`. An indexed symbol does not guarantee access from every caller; verify namespace, parameter directions and access at the actual call site.

Observed failure: a freshly returned ref for `UAbilitySystemComponent.SendGameplayEvent` could not be resolved by the details tool. The cause was not established; do not label it a confirmed stale-cache or ref-format bug. If needed, query once against the current database and retry with that result. If the mismatch persists, retain the query/ref and inspect the local binding implementation for the specific operation. Do not conclude the API is absent or invent a signature from the failed details result.

Use `angelscript_status` / `angelscript_get_problems` to distinguish a live editor database from cached analysis. Check `analysis.available`, state and diagnostic timestamps: an empty problem list while disconnected does not prove current Unreal script compilation succeeded. A documented/indexed signature and an actual compile result are separate evidence.

## Saved asset property inspection

`get_asset_properties` is an offline reader of saved `.uasset` data. Its declared behavior selects Blueprint CDO exports or the primary instance export. Do not assume it reconstructs all inherited defaults or unsaved editor state; completeness of those views has not been verified here.

The current description says primitive/enum values are strings and complex properties may have empty values. Empty values do not prove an empty array or null reference. An observed GE query returned only `properties: []`, without a reason. Treat that response as inconclusive, not proof that the GE has no modifiers. The current result does not distinguish a genuinely empty object from an unsupported or incomplete parse.

For nested values, inherited defaults or an inconclusive offline read, use the authorized connected editor inspection path. Confirm `ue_health` before Rider `ue_*` calls. An offline-reader limitation does not authorize starting the editor. Follow the project's single-tool-chain rule for edits to the same asset.

## Editor Python execution

`ue_execute_python` returns a batch-shaped result even for one script. Inspect each `results[].success`, `error` and `output`, and the batch's `lastSuccessfulIndex`; an outer MCP success alone does not mean the script succeeded. Output is capped by the tool, so missing output is not proof an operation did not run.

Execution success is not asset-save success or persistence verification. Earlier mutations can survive an exception, including within the failed script. `startFrom` resumes a batch index, not a transaction or a statement within that script. Inspect partial state before resuming writes.

For property names, struct editing and scoped save/reload verification, use [Python asset editing](../ue-editor-tools/references/python-asset-editing.md). That reference owns the UE-specific persistence guidance.

## Maintenance boundary

The inspected installation stores implementations/descriptions in plugin JARs:

| Tool family | Owning plugin / Toolset |
|---|---|
| AngelScript API queries | Scriptacus.RiderUnrealAngelscript / `AngelScriptMcpToolset` |
| Saved asset properties | rider-plugins-appender / `GameEngineMcpToolset` |
| Editor Python | UnrealLink / `UnrealMcpToolset` |

Connection settings such as `config.toml` and `mcpServer.xml` do not define these descriptions. This skill records the current limits; it cannot repair ref resolution or add asset-parser status fields. Such changes require locating the owning plugin source and reproducing the failure there. No server-side fix is claimed by this skill.
