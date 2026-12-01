---
name: ue-gameplaydev-rule
description: Read when coding and performing gameplay development
---

# Gameplay Development Rules & Constraints

## Coding Constraints

* consult relevant UE classes to ensure loose coupling.
* Build abstractions before writing code; clearly explain the responsibilities of each relevant class and struct, and only write code after obtaining user approval.
* Do not write logic using Blueprint nodes. However, use Blueprints whenever configuring assets or referencing assets (e.g., `InputAction`, `GameplayEffect`).
* Prioritize using concepts, modules, responsibilities, and symbol names to locate code rather than relying entirely on line numbers that easily shift.
* Runs all the tests.
* Contains no duplication.
* Expresses all the design ideas that are in the system.
* Minimizes the number of entities such as classes, methods, functions, and the like.
* Meaningful names, no extra project prefix or suffix such as "Yan", "Lyra". But need "Server" "Client".
* Early building of simple abstractions.

## Prohibited Items

* Hardcoding `ObjectPath` in C++ and AngelScript (AS) scripts is strictly prohibited.

## C++ Module Export Constraints

* In header files, uniformly define an export alias after `*.generated.h` using `#define UE_API <CURRENT_MODULE>_API`, use `UE_API` in declarations, and `#undef UE_API` at the end of the file; for example, `#define UE_API Yan_API`. Do not repeat module export macros directly across individual declarations.
* In `MinimalAPI` classes, methods requiring cross-module linkage must be explicitly exported. Also check the generated `_Implementation` virtual functions for Server/Client/NetMulticast RPCs; do not omit exports simply because the RPC declaration is private.

## GameplayTag Constraints

* If a tag name is highly specific to a GameFeature gameplay system, prepend the GameFeature plugin/gameplay name under the top-level category. Example: `Ability.GameFeaturePluginName.Shoot`.

## Gameplay Workflow

1. Understand the requirements.
2. Determine which logic can be written in scripts (AngelScript), which in C++, and which should be configured as Blueprint assets.
3. Write C++ code and AngelScript (AS) scripts.
4. Check whether the Unreal Editor is closed; if not, request the user to close it.
5. Use Rider MCP: call `rider.xdebug_start_debugger_session` with `configurationName="ProjectName"` to start debugging, building and running the Unreal Editor in debug mode. If the build fails, inspect and filter errors in `Engine/Programs/UnrealBuildTool/Log.txt`, fix them, terminate the UE process, and restart debugging. If AngelScript errors are returned, modify the AS scripts and save them for hot reloading; the editor will return to normal. If an AngelScript error requires C++ modifications to resolve, terminate the UE process and restart debugging (AngelScript errors are reported by two hooks: `PreToolUse`: `Record UE startup log boundary` and `PostToolUse`: `Wait for UE startup or AngelScript errors`).
6. Use MCP to edit Blueprint assets; for complex gameplay mechanics, configure them into an isolated ExperienceDefinition (`Experiences/ExperienceDefinitions/NewExperienceName/`) for testing convenience.

## UE Compilation and Verification Scope

* For pure AngelScript modifications, prioritize script reloading and runtime invocation checks; do not trigger C++ builds.
* If the Unreal Editor is running, only perform Live Coding compilation. If the Unreal Editor is not running, incremental builds are permitted: C++ verification must explicitly target `YanGameEditor Win64 Development` and the current `YanGame.uproject`.
* Prioritize using target-specific `Engine/Build/BatchFiles/Build.bat`.

## Unreal Engine MCP

> Use the official Unreal Engine MCP via `unreal-mcp-proxy` in this workspace's `.mcp.json`. The proxy connects to the project's editor at `http://127.0.0.1:8010/mcp` and reconnects across editor restarts.

* Follow the `unreal-mcp` skill for connection, project skill discovery, safety, and recovery. Confirm the endpoint identifies the intended project and editor before changing assets.
* Discover before calling: use `list_toolsets`, `describe_toolsets`, and `describe_tools` to obtain the currently registered tool names and schemas, then dispatch through `call_tool` with the discovered `toolset_name`, `tool_name`, and `arguments`. Follow the live schemas if names or parameters differ between engine builds.
* After writing, read back and verify the affected assets or properties using the corresponding available read tools; do not rely solely on a successful write response.
* A connected proxy or cached catalog does not prove that the editor is reachable. Verify with a read-only tool call; if it fails, check the editor, configured endpoint, startup logs, and proxy connection. Do not assume the editor is closed or switch to an unrelated offline query tool.

## Comment Standards

* Braces `{}` must not be omitted in code.
* Comments should prioritize accurate function and variable names; provide professional and concise comments for source code according to UE standards, primarily using Chinese with technical terms in English.
* Publicly exposed methods use `/** */`; methods used only internally within the class use `//`.
* Use `//~Begin ...Interface` and `//~End ...Interface` to mark functions overridden from a parent class or interface.
* If there is no specific categorization requirement, omit `Category = ""`; if used, `Yan|` may be prepended.
* Do not use development progress words in code comments, such as `FIXED`, `Step`, `Week`, `Section`, `Phase`, `AC-x`.
* Do not use names of AI tools in code comments, such as Codex, Claude, Grok, Gemini, etc.
* Do not directly promote external implementation details, external documentation, or external skill trees into hard constraints for the current project.
* Do not add troubleshooting notes, pitfall records, or workarounds into code comments.
