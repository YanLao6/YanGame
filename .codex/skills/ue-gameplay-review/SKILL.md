---
name: ue-gameplay-review
description: Review Unreal Engine gameplay changes for behavior, authority, lifecycle, assets and verification; use for YanGame Gameplay review after the Perforce change set is identified.
type: workflow
tags: [unreal, gameplay, review, testing]
requires: []
---

# Gameplay review

Use `ue-perforce-review` to establish the exact change set when Perforce is involved. Check the requested behavior against project contracts, complete call paths, existing reusable systems and relevant engine source. External examples suggest questions; only local requirements establish project rules.

## Checkpoints

- Trace input or trigger through validation, simulation, authoritative result, replication and presentation. Check access control, invalid input, duplicate calls, cancellation and teardown.
- Verify Actor/Component and ability lifecycle: ownership, initialization order, delegate registration/removal, world teardown, possession changes, respawn and GameFeature activation/deactivation.
- For networked behavior, identify server authority, client prediction, reconciliation, late join and replay/rollback behavior. Never infer network correctness from compilation.
- For GAS, inspect grants/removal, ASC actor info, activation and cost/cooldown gates, effect context/targets, tag ownership and server validation. Read [GAS review](references/gas-review.md) when applicable.
- For Mover, inspect simulation-thread-safe inputs, serialization, reconciliation, interpolation, transitions and all producers/consumers. Read [Mover review](references/mover-review.md) when applicable.
- For Enhanced Input, trace IA/IMC assets, mapping context lifetime and bindings; verify gameplay input is routed through the project's input system.
- For assets, check references, redirects, cooking reachability, Blueprint configuration, save/reload evidence and missing or stale dependencies. Text diff cannot prove binary asset contents.
- Check module ownership and dependencies, cross-module exports, UObject lifetime/GC, thread affinity, null/error handling, logs and meaningful tests. Report concrete failure paths rather than style preferences.

## Cold start validation

A cold start means a new UE process after the old editor process has exited, loading the actual `YanGame.uproject`. It does not imply deleting caches, doing a clean engine rebuild, cooking or launching PIE. First verify process state and the intended target. If C++ changed, build `YanGameEditor Win64 Development` for this project with the engine `Build.bat` before starting; pure AngelScript uses its appropriate script validation path. Start the editor only when the user authorized that scope. Record process start, build result, startup log boundary, module/plugin load, AngelScript diagnostics, asset load errors and exit state. For automation tests, use the UE Editor command line `-ExecCmds="Automation RunTest <exact test>;Quit"` and `-ReportExportPath=<path>` where suitable; check the exported results and the same run's log. Test selection must follow the changed behavior. PIE, two-client networking and packaged/cooked runs are separate evidence and require their own scope.

For each finding state trigger, code/asset evidence, impact and the validation that would discriminate it. Distinguish static review, build, cold start, asset readback, automation, PIE and multiplayer results; state what remains unverified. An empty findings list means only that no confirmed issue was found in the inspected snapshot.
