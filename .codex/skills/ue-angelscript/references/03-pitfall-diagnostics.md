# Pitfall Diagnostics & Decision Trees

Follow [YanGame validation scope](../../ue-testing-debugging/SKILL.md#yangame-validation-scope). Reload, restart and runtime checks below require the applicable authorized scope; diagnose with current bindings and build results first.

## 动态委托引用参数

**症状**：脚本编译或加载成功，但 `AddUFunction` 报 `Specified function is not compatible with delegate function`；日志中的 delegate 参数是 `const Struct&in`，Attempted Bind 却是传值。

**规则**：以实际导出的委托签名为准。输入引用参数必须显式写 `const Type&in`，不能以 C++ 风格的 `const Type&` 代替；输出和双向引用也要匹配方向。Mover 示例：

```angelscript
UFUNCTION()
private void HandlePostFinalize(const FMoverSyncState&in SyncState, const FMoverAuxStateContext&in AuxState)
{
}
```

**验证**：实际执行 `AddUFunction`，确认无兼容性错误，再触发事件确认回调运行。仅执行 C++ 几何测试，或仅确认脚本加载成功，均未覆盖这个边界。

## Unified Diagnostic Decision Tree

When AS compiler reports `"No matching signatures"` or `"Use name X instead"`:

```
┌─ Error contains "Use name X instead to override ..."?
│   └─ YES → Replace function name with X. Done. (FAMILY-3: K2_ prefix stripped)
│   └─ NO  → Continue
│
├─ Call form is TypeName::Fn(...) and TypeName ends with Statics/Library?
│   └─ YES → Look up the exported namespace and exact signature. (FAMILY-1)
│   └─ NO  → Continue
│
├─ Does the loaded binding differ from a recently changed C++ signature?
│   └─ YES → Check build/load state and the authorized validation scope. (PITFALL-8)
│   └─ NO  → Continue
│
├─ Does the function have meta=(WorldContext="XX")?
│   └─ YES → Inspect implicit context parameters before changing the interface. (PITFALL-9)
│   └─ NO  → Continue
│
├─ Is it a protected UFUNCTION?
│   └─ YES → Check exported name and caller access; do not change instancing. (PITFALL-11)
│   └─ NO  → Check AS plugin source / community channels for new edge case.
```

## PITFALL-1: VSCode Workspace Root Wrong → No IntelliSense

**Symptom**: No autocomplete, no jump-to-definition, F5 can't attach debugger
**Misdiagnosis**: Plugin version or socket port issue
**Root Cause**: VSCode must open `<Project>/Script/` as workspace root (extension convention)
**Fix**: Open `Script/` folder directly in VSCode. For dual workflow, use Multi-root
Workspace with Script/ as first folder.

## PITFALL-2: AS Class Member Init with String Literal

**Symptom**: `Expected ')' or ','` / `Instead found '<string constant>'`
**Bad Code**: `const FName SOME_PATH = "/Some/Path";`
**Root Cause**: AS class members don't support direct FName initialization from string literals
**Fix**:
```angelscript
// Option A: Initialize in function body
private FName SomePath;
UFUNCTION(BlueprintOverride)
void BeginPlay() { SomePath = FName("/Some/Path"); }

// Option B: Use const FString, convert at use site
private const FString SOME_PATH = "/Some/Path";
// Then: FName(SOME_PATH) where needed
```

## PITFALL-3: Subsystem Access Fails — StaticClass Deprecated

**Symptom**: `No matching signatures to 'UGameInstance::GetSubsystemByClass(UClass)'`
**Root Cause**: AS uses generic function syntax for subsystem access
**Fix**:
```angelscript
// ✅ Correct
UMySubsystem Sub = GameInstance.GetSubsystem<UMySubsystem>();
UMyWorldSubsystem WSub = GetWorld().GetSubsystem<UMyWorldSubsystem>();

// ❌ Wrong
UMySubsystem Sub = GameInstance.GetSubsystemByClass(UMySubsystem::StaticClass());
```

## PITFALL-4: USTRUCT Not Visible in AS — "Not a data type"

**Symptom**: `Identifier 'FMyStruct' is not a data type`
**Root Cause**: C++ USTRUCT must be `USTRUCT(BlueprintType)` AND module must be recompiled
**Fix**: Check the module loading phase, exported type and build result. Follow the project validation scope for C++ compilation. A script reload does not itself load new native reflection; report any required restart as pending until authorized.

## PITFALL-5: Reload AngelScript Menu Missing

**Symptom**: Tools → AngelScript submenu has no Reload option
**Fix**: Use console command `Angelscript.Reload` or `as.reload`. Three reload paths:
1. Console command for script reload; it does not establish that new native reflection was loaded
2. Save .as file in VSCode (plugin auto-pushes — best for daily dev)
3. Restart editor (nuclear option)

## PITFALL-6: DataTable Path Mismatch — SkipPackage

**Symptom**: `LoadPackage: SkipPackage: /Game/Xxx/DT_Yyy`
**Root Cause**: Content physical path vs code logical path mismatch
**Fix**: Enforce project namespace prefix `/Game/<ProjectName>/...` everywhere.
After any resource path change, grep `/Game/` across the project.

## PITFALL-7: UE5 V5 Flat Module — Include Path Fails

**Symptom**: `fatal error C1083: Cannot open include file`
**Root Cause**: With `BuildSettingsVersion.V5`, flat modules have no auto include paths
**Fix**: Add to Build.cs: `PublicIncludePaths.Add(ModuleDirectory);`
Then use module-root-relative paths: `#include "SubDir/MyHeader.h"`

## PITFALL-8: C++ Reflection Change → AS Still Shows Old Signatures

**Symptom**: New UFUNCTION added in C++ but AS reports "No matching signatures"
**Root Cause**: AS IntelliSense depends on compiled .dll reflection metadata, not header files
**Diagnosis**: Compare the current exported API with the intended declaration, the target build result, and the loaded module/database state. A generated-file timestamp alone does not prove which binary the editor loaded. Missing types can also come from GameFeature load order or export rules.

If new reflection needs an editor restart, explain that requirement and follow [YanGame validation scope](../../ue-testing-debugging/SKILL.md#yangame-validation-scope); do not restart solely because a signature lookup failed.

## PITFALL-9: WorldContextObject Hidden in AS Signatures

**Symptom**: `No matching signatures to 'MyStatics::Fn(UObject, FString)'`
**Root Cause**: `meta=(WorldContext=...)` parameters are hidden in AS (same as BP nodes).
If caller can't resolve as WorldContext (e.g., GameInstanceSubsystem), injection fails.
**Fix**: Design C++ static functions with explicit parameters:
```cpp
// ❌ Don't
static bool Fn(const UObject* WorldContextObject, FString Path);

// ✅ Do — explicit context
static bool Fn(UAbilitySystemComponent* ASC, FString Path);
```

## PITFALL-10: "may not be initialized" — Cascading False Positive

**Symptom**: `'bOk' may not be initialized.` on perfectly valid assignment
**Root Cause**: Right-side function call can't resolve (PITFALL-8 or 9) → AS treats return
as unknown → variable flagged uninitialized. **It's a cascade from signature error.**
**Fix**:
1. First fix any `No matching signatures` in the same block → warning auto-disappears
2. Only if no signature errors: add explicit initializer (`bool bOk = false;`)

## PITFALL-11: Ability Ending Name and Access

**Symptom**: `No matching signatures to 'K2_EndAbility()'`.

Check the exported script name and the calling context. The current project uses `EndAbility()` from derived Abilities. A protected C++ declaration is not proof that the operation has no script binding. Returning from activation does not automatically end a NonInstanced Ability. See [GAS lifetime and bindings](08-gas-integration.md#ability-lifetime-and-script-bindings) before changing instancing or adding a wrapper.

## PITFALL-12: GameInstanceSubsystem as WorldContext — ASC Resolution Fails

**Symptom**: Any world-scoped operation from GameInstanceSubsystem fails
**Root Cause**: `UGameInstanceSubsystem` is world-agnostic by design
**Fix**: Standard ASC resolution chain:
```angelscript
APlayerController PC = Gameplay::GetPlayerController(0);
// Then C++ static: PC → GetPlayerState → Cast<IAbilitySystemInterface> → GetASC()
```
**Rule**: GameInstanceSubsystem should never hold Actor references or resolve ASC.

## Meta-Tips

- **T1**: "No matching signatures" → first check FAMILY-1/3 writing rules (zero cost),
  then inspect current bindings, build/load state and implicit parameters before changing interfaces.
- **T2**: AS error messages are literal and precise. "Use name X instead" = X is the answer.
- **T3**: Diagnosis priority: VSCode AS errors > C++ Build errors > UE runtime log
- **T4**: Every time `No matching signatures` appears with `may not be initialized`,
  fix the signature error first — the init warning is always a cascade.
- **T5**: When adding a new `UBlueprintFunctionLibrary` subclass, always add a comment:
  `// AngelScript namespace: Xxx::` to help downstream AS authors.
