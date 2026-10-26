# GAS Integration with AngelScript

Use the project's existing Ability base and ASC ownership model. In YanGame this normally means `UYanGameplayAbility` and the PlayerState-owned ASC. The engine binding layer is `UAngelscriptGASAbility`; adding a native wrapper is not a prerequisite for writing an Ability.

## Ability lifetime and script bindings

Returning from `ActivateAbility()` does not automatically end an Ability, including a `NonInstanced` Ability. Choose instancing for the state and tasks the Ability owns, not as an ending workaround. A stateful toggle normally needs an instance; a completed one-shot explicitly ends.

Minimal lifecycle example, not a cost/cooldown or network-policy template:

```angelscript
class UAbility_LifecycleExample : UYanGameplayAbility
{
    default InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;

    UFUNCTION(BlueprintOverride)
    void ActivateAbility()
    {
        EndAbility();
    }
}
```

The current project uses the script name `EndAbility()`. A failure to resolve `K2_EndAbility()` does not prove the operation is unavailable. Distinguish the C++ declaration, exported script name/signature, and access from the actual caller. Protected access from a derived Ability and access through an unrelated object are different cases. Consult current bindings and compile diagnostics before introducing a wrapper or changing instancing.

Use `ActivateAbilityFromEvent` when activation needs a GameplayEvent payload, and configure the matching Ability trigger. Check the exported parameter signature. For task delegates, also check reference direction and actual callback compatibility; compilation alone does not execute the binding.

## ASC and routing

- Inside an Ability, prefer actor-info accessors, including `GetAbilitySystemComponentFromActorInfo()`. Do not find player index zero to identify the activating player.
- Outside an Ability, resolve the ASC from the relevant gameplay actor and the project's ownership contract. A local PlayerController is not a prerequisite for server-side GAS.
- Reuse configured AbilitySets, InputConfig/InputTags and existing input dispatch. `TryActivateAbilitiesByTag` matches Ability asset tags, not spec dynamic source tags. Use the existing input routing when those dynamic tags represent input; do not add a second spec scanner by default.
- Use a spec handle when identifying a particular granted spec, and a class/tag when that is the intended identity. No general `FGameplayAbilitySpecHandle` instability has been established for this project. Check the specific exported API and handle lifetime if a call fails.

For static helpers, inspect the exported namespace and implicit parameters rather than mechanically stripping every C++ suffix. Verify the current WorldContext binding before changing a public interface. Add a native helper only when an actual missing operation and a stable ownership boundary justify it.

## Validation and evidence

Follow [YanGame validation scope](../../ue-testing-debugging/SKILL.md#yangame-validation-scope). A C++ change does not itself authorize restarting the editor, invoking an Ability, or running PIE. Diagnose stale reflection using the build result, loaded module and current binding database; record any required restart as pending outside the authorized scope.

For a scoped runtime check, cover the relevant lifecycle: grant, activation, input/event delivery, cancellation/end cleanup and removal. Select cases from the actual behavior; there is no mandatory number of cases or requirement to add GM commands. Report compilation, saved asset readback and runtime evidence separately.

Local evidence, checked against UE 5.8 on 2026-10-27:

- `Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/Abilities/GameplayAbility.cpp`: `CallActivateAbility`, `ActivateAbility` and `K2_EndAbility`; activation callback return is not a general auto-end path.
- `Engine/Plugins/AngelscriptGAS/Source/Private/AngelscriptGASAbility.cpp`: detection of AngelScript activation overrides.
- `Plugins/GameFeatures/ShinjukuShowdown/Script/Blue/GameplayAbility_UpBlue.as`: current `EndAbility()` and `WaitInputPress` use compiled in the editor. This is binding/compilation evidence, not proof of PIE behavior.
