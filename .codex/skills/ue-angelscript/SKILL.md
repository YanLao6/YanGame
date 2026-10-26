---
name: ue-angelscript
type: reference
tags: [unreal, angelscript, gameplay, scripting]
requires: []
description: "This skill provides comprehensive knowledge for developing Unreal Engine projects using AngelScript (Hazelight UE-AS fork). It should be used when the user is working on a UE+AngelScript project, writing .as scripts, integrating C++ with AS, debugging AS compilation errors, setting up a new UE-AS project, optimizing AS performance, or building UI, networking, or GAS systems with AngelScript. Covers the full stack from language syntax and UE integration to pitfall diagnostics, architecture patterns, workflow SOPs, and production-proven best practices distilled from public documentation and open community discussions."
---

# Unreal AngelScript — AI Development Skill

## Purpose

Provide an AI coding assistant with the procedural knowledge, diagnostic decision
trees, architecture patterns, and workflow SOPs needed to be an effective pair
programmer on any Unreal Engine + AngelScript project. All content is
project-agnostic — no proprietary code, no project-specific asset paths, no
business logic.

## When to Use

- Setting up a new UE-AS project (engine build, VSCode, directory structure)
- Writing AngelScript classes (Actor, Component, Widget, Subsystem, GA)
- Integrating C++ base layer with AS script layer
- Encountering `No matching signatures`, `may not be initialized`, or other AS errors
- Building networked gameplay (RPC, property replication)
- Creating UMG/CommonUI widgets with AS-native logic
- Working with GAS (Gameplay Ability System) via AngelscriptGAS plugin
- Optimizing AS performance (precompile, transpile, JIT)
- Migrating from HTML/Web prototypes to UE+AS
- Planning data-driven architecture (DataTable, DataAsset, Registry, Strategy pattern)

## Knowledge Architecture

Follow [YanGame validation scope](../ue-testing-debugging/SKILL.md#yangame-validation-scope): default to compilation verification only. This takes precedence over the restart and runtime-check recipes in this skill and its references.

For `AddUFunction` callbacks, consult the dynamic-delegate signature guidance in `references/03-pitfall-diagnostics.md`. Compilation does not prove runtime compatibility; exercise bindings only when runtime verification is explicitly requested.

For Rider API searches or inconclusive tool results, use [rider-mcp-memory](../rider-mcp-memory/SKILL.md).

For Rider debug launches blocked by AS startup errors, use [startup diagnostics hook](references/startup-error-hook.md). It documents the external log monitor, hook activation, compact diagnostics, and the boundary between live detection and verified automatic callback delivery.

```
references/
├── 01-language-and-setup.md        — AS syntax, C++ differences, environment setup
├── 02-ue-integration.md            — Actor/Component, networking, subsystems, blueprints
├── 03-pitfall-diagnostics.md       — 12+ pitfalls with symptom→root-cause→fix decision trees
├── 04-architecture-patterns.md     — Data-driven, strategy pattern, server-authoritative, naming
├── 05-workflow-sops.md             — Session onboard, registry expansion, feature spike, bugfix, etc.
├── 06-performance-and-build.md     — Benchmarks, precompile, transpile, JIT, shipping
├── 07-ui-and-commonui.md           — UMG + CommonUI + AS-native logic, BindWidget, ListView
├── 08-gas-integration.md           — AngelscriptGAS plugin pitfalls and patterns
├── 09-community-wisdom.md          — Distilled community consensus, decision matrix
└── 10-skill-tree-and-learning.md   — 20 sub-skills, dependency graph, team role matrix
```

## How to Use This Skill

### Reactive (error-driven)

When encountering an AS compilation or runtime error:

1. Read `references/03-pitfall-diagnostics.md` — match the symptom to a PITFALL/FAMILY entry
2. Follow the unified diagnostic decision tree (covers `No matching signatures`,
   `may not be initialized`, `SkipPackage`, `C1083`, `StaticClass deprecated`, etc.)
3. If the error involves GAS, also read `references/08-gas-integration.md`
4. If the error involves UI/BindWidget, also read `references/07-ui-and-commonui.md`

### Proactive (task-driven)

When starting a new task:

| Task | Reference to Read |
|------|-------------------|
| Set up new UE-AS project | `01-language-and-setup.md` |
| Write AS classes / override functions | `01-language-and-setup.md` § ScriptName rules |
| Add DataTable + Registry + GM commands | `04-architecture-patterns.md` + `05-workflow-sops.md` § Registry Expansion |
| GAS Ability lifecycle, ending, actor info or event activation | `references/08-gas-integration.md` |
| Build a new pipeline (items / events) | `04-architecture-patterns.md` § Spike methodology |
| Create UI widgets | `07-ui-and-commonui.md` |
| Network replication / RPC | `02-ue-integration.md` § Networking |
| Migrate HTML prototype to UE | `05-workflow-sops.md` § HTML-to-UE Migration |
| Optimize performance / ship | `06-performance-and-build.md` |
| Evaluate AS for a new project | `09-community-wisdom.md` § Decision Matrix |

### Key Rules (Always in Context)

1. **Reflection visibility**: C++ reflection changes (USTRUCT/UFUNCTION/UENUM) require a fresh editor session before AS can consume them. Default validation stops at compilation; do not close/reopen the editor automatically. Report that reflection visibility in AS remains unverified until a requested restart/runtime check.

2. **ScriptName Normalization**: AS renames UE reflection exports:
   - `UBlueprintFunctionLibrary` subclasses → namespace (`UGameplayStatics` → `Gameplay::`)
   - `K2_` prefix stripped on override (`K2_ActivateAbility` → `ActivateAbility`)
   - Type references keep U/A/F prefix (`UAbilitySystemComponent`)

3. **Data-Driven Architecture**: All constants in DataTable/UDataAsset. No hardcoded
   values in .as/.cpp. Strategy pattern (N executors + Registry) over god if-else.

4. **Server Authoritative**: Random sources, AI decisions, validation, damage — all
   server-side. Use `COND_SkipReplication` for sealed fields.

5. **UInterface Not Supported**: AS does not support `class X : Base, IFoo`.
   Use component-based design + Cast, or WBP 1-node thunk for ListView entry widgets.

6. **AS FName Literal**: Use `n"Name"` for compile-time FName. Never write
   `const FName X = "string";` as class member — use function body or `const FString`.

7. **Explicit Over Implicit**: For C++ static functions called from AS, use explicit
   parameters (ASC, PC, PS) instead of `meta=(WorldContext=...)`.
