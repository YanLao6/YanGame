---
name: yan-reparent
description: Workflow routing for changing a Blueprint or WBP parent class. Use for reparent, rewriting an AngelScript class as C++ (or back), porting Lyra types to local types, or adding CoreRedirects for classes/structs. Core constraint: the old parent must survive until the new parent is persisted.
type: index
tags: [blueprint, widget, angelscript, cpp, coreredirects, migration]
requires: []
---

# Reparenting (routing)

Full procedure in `references/workflow.md`; read it before starting.

Default validation is compilation only. Follow [YanGame validation scope](../ue-testing-debugging/SKILL.md#yangame-validation-scope); the cold-load and asset-verification procedures below apply only when the user explicitly requests that validation. Preserve the old parent when migration persistence has not been verified.

Three rules to keep in mind:

- **Old parent lives until the new one is persisted.** Do not delete the old `.as` or C++ class before reparent, save and on-disk readback finish. Record the old parent's full path first, for rollback.
- **Same-name AS → C++:** the redirect needs `OverrideClassName`. Editor lifecycle changes and cold-load checks belong to an explicitly requested migration-validation scope, not default compilation verification.
- **Save with `only_if_is_dirty=False`;** done means the old path no longer appears in the on-disk uasset.
