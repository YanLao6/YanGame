# Python Asset Editing and Persistence

Use when reading or editing UE assets through editor Python, including Rider MCP. These are UE/Python boundaries, not changes to the MCP protocol. Follow the project's authorization and validation scope; a document-only task does not require opening the editor or changing assets.

## Reflection and object selection

- For Blueprint defaults, resolve the generated class and its CDO. Do not assume every C++ Blueprint field, such as `ParentClass`, is exposed on the Python Blueprint wrapper.
- Check the loaded type's properties and callable signatures. Python wrapper names and original reflected names can differ. If a snake_case name is absent, test the exact reflected name after verifying it exists; an absent Python alias does not establish an absent UPROPERTY.
- Constructor keyword support is type-specific. In the inspected build, `unreal.Key(key_name=...)` failed, while constructing `unreal.Key()` and setting `KeyName` succeeded. Do not infer all struct constructors accept property keywords.
- `EditDefaultsOnly` can reject `set_editor_property` on a standalone struct instance. For a verified struct that supports text import, construct a temporary value using `import_text`, check its return value, inspect all fields/references, then assign it to the owning asset's property. This is a narrow fallback, not permission to bypass read-only restrictions on arbitrary objects. Preserve unrelated fields and validate object paths before assignment.

## Saving an authorized change

An editor method may mutate memory without marking the package dirty. In the inspected UE 5.8 source, `UInputMappingContext::MapKey` appends a mapping and requests an input rebuild, but does not call `Modify` or mark the package dirty. `save_loaded_asset` defaults to saving only dirty packages; a successful return alone does not establish that the new mapping reached disk.

For an existing IMC, mark the owning asset modified before changing mappings, then save the specific asset. When intentionally saving a known changed target regardless of dirty state, use `only_if_is_dirty=False` on that target. Do not save all dirty packages or overwrite unrelated editor work.

After writing, read back the mappings/properties. To verify persistence within an authorized asset-editing task, save and reload the affected packages, then reacquire the objects/CDOs and compare the intended values. References retained before a Blueprint compile or package reload can be stale. Reload only clean, scoped packages: reloading a package with unsaved changes can discard them. Saving success, in-memory readback and post-reload readback are distinct evidence.

## Failure and retry

Python execution is not an asset transaction. An exception can leave earlier assignments, created objects or saved files in place. Before retrying a failed edit, inspect the affected state and resume the missing operation. Avoid appending the same mapping, trigger or grant again. Do not treat a readback assertion failure as a reason to rerun the entire mutation batch.

## Evidence boundary

Verified during the Blue asset configuration on UE 5.8, 2026-10-26/27: exact reflected property names, `Key` construction, AbilitySet struct text import, and IMC save/reload. The initial existing-IMC save was skipped until the asset was marked modified and explicitly saved; subsequent package reload and editor restart preserved E/Q mappings. These observations do not establish identical behavior for every plugin version or asset type.

Source locations for rechecking after upgrades:

- `Engine/Plugins/EnhancedInput/Source/EnhancedInput/Private/InputMappingContext.cpp`: `UInputMappingContext::MapKey`.
- `Engine/Source/Editor/UnrealEd/Private/Subsystems/EditorAssetSubsystem.cpp`: `SaveLoadedAsset`, forwarding `bOnlyIfIsDirty` to package saving.

For Rider-specific result interpretation, see [rider-mcp-memory](../../rider-mcp-memory/SKILL.md).
