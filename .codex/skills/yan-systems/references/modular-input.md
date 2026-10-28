# Modular Input in YanGame

Use this reference before adding input bindings or replacing input asset configuration with code. Generic IA/IMC, trigger, modifier and rebinding behavior belongs to [ue-input-system](../../ue-input-system/SKILL.md). The contracts below are based on project source inspection; they do not establish any particular asset's saved properties or PIE behavior.

## Responsibilities and Interfaces

| Owner | Responsibility and boundary |
|---|---|
| `UInputAction` / `UInputMappingContext` | Logical input and device/context mappings; inspect the assets, not just their filenames |
| `FModularInputConfigAction` / `UModularInputConfig` | Action-to-InputTag entries in `NativeInputActions` and `AbilityInputActions`; does not contain IMCs or grant abilities |
| `UPawnDataFragment_InputConfig` | Pawn-scoped `InputConfig` array and `InputMappings`; queried by consumers, does not register itself; only one fragment is allowed |
| `UModularInputConfigComponent` | Enhanced Input binding component: `BindNativeAction`, `BindAbilityActions`, `RemoveBinds`, configuration registration and `FindInputActionForTag` |
| `UModularInputComponent` | Init-state-driven local Native input setup; default/PawnData IMCs, supported Native callbacks, readiness event and additional Native configurations |
| `UModularAbilityExtensionComponent` | Ability input binding and forwarding of InputTags to the ability system; consumes each PawnData input configuration |
| `UGameFeatureAction_AddInputContextMapping` | Adds/removes local-player IMCs for a feature; distinct from binding consumers |
| `UGameFeatureAction_AddInputBinding` | Adds/removes configurations through the Native and Ability components once present consumers are ready; does not add IMCs or grant abilities |

## Existing Call Paths

`UModularInputComponent::InitializePlayerInput` calls `InputActionMapping`, marks readiness, and sends `UModularInputConfigComponent::NAME_BindInputsNow` to the Controller and Pawn. `UModularAbilityExtensionComponent` also sends the Pawn event after its own setup. Follow the existing init-state flow rather than adding a competing `BeginPlay` installer.

`InputActionMapping` resets mappings with `ClearAllMappings`, then registers `DefaultInputMappings` and the PawnData fragment's `InputMappings`, before registering/binding Native actions from each PawnData `InputConfig`. Account for this reset when tracing feature overlays. In the current implementation, `bRegisterWithSettings == false` skips the whole entry, including activation; do not assume it only hides the mapping from the settings UI.

`UGameFeatureAction_AddInputBinding::HandlePawnExtension` responds to extension/readiness events. `AddInputBindingForPlayer` requires a local player, waits for all present Native/Ability consumers, then calls their `AddAdditionalInputConfig`. Native dispatch only supports the callbacks already implemented by `UModularInputComponent::BindNativeInputActions` (Move, Look_Mouse, Look_Stick, Crouch). Adding an arbitrary Native tag to an asset does not install a new handler; extend the existing appropriate consumer when necessary.

Each PawnData `InputConfig` is offered to both Native and Ability consumers, which bind their respective action lists. The array does not install IMCs or grant abilities. `UModularInputConfigComponent::AddInputMappings` and `RemoveInputMappings` currently only check arguments; inspect the implementation rather than treating these names as IMC installers.

`BindAbilityActions` currently binds `Triggered` to the pressed callback and `Completed` to the released callback. `Canceled` is not bound there. Inspect the action's triggers before using this path for Hold/Tap or cancellation-sensitive gameplay; do not silently change the global binding contract for one ability. Input configuration does not prove that a matching ability was granted by the Experience/AbilitySet.

`RegisterInputConfig` retains repeated entries to represent registrations by different consumers; `UnregisterInputConfig` removes one. `FindInputActionForTag` searches all registered Ability entries before Native entries. Reuse that query when an existing consumer needs the configured action; a second Tag-to-Action registry would duplicate the authority.

## Asset Discovery and Change Selection

Search project and plugin Content for candidate IA/IMC/InputConfig assets and inspect their references through the editor. Known search starting points include `Plugins/YanGameCore/Content/Input` and the active GameFeature's Content. For example, `Plugins/GameFeatures/ShinjukuShowdown/Content/Heros/PawnData/Data_Gojo` contains `InputConfig_Gojo.uasset` and `IMC_Gojo.uasset`; their presence alone does not prove contents or runtime use.

For an existing gameplay intent, prefer changing the relevant IA/IMC and InputConfig entries, then connect them through the existing PawnData or GameFeature action. For a new native callback, extend the component owning that behavior. Ability behavior should consume the existing GAS input path, with business logic in AngelScript where appropriate. Movement intent must follow [the Mover input contract](mover-input-contract.md); IA events do not provide a new network authority channel.

Track activation separately from user-settings registration. Reuse feature removal and binding handles; verify deactivate/reactivate and possession changes. `AddInputBinding` tracks already-bound Pawns, but this does not prove that every underlying registration path is duplicate-safe. `AddInputContextMapping` has separate registration/activation paths and an existing Controller/LocalPlayer tracking TODO; inspect ownership before choosing counted IMC registrations. Engine reference counting alone cannot fix unmatched calls.

Read back edited asset fields and references after saving. In PIE, check actual active IMCs/priorities, event timing, configured InputTag dispatch, and the granted ability where applicable; test interruption and feature teardown for stuck input and repeated callbacks. If assets/editor access is unavailable, report the unresolved asset properties and runtime behavior explicitly.

## Source Navigation

Paths are relative to the project root; locate by the symbols above rather than fixed line numbers.

- `Plugins/ModularGameplayData/Source/ModularGameplayData/`: `Public/DataAsset/ModularInputConfig.h`, `Public/DataAsset/Fragments/PawnDataFragment_InputConfig.h`, `Public/ActorComponent/ModularInputConfigComponent.h`, `Private/ActorComponent/ModularInputConfigComponent.cpp`, `Private/GameFeature/GameFeatureAction_AddInputContextMapping.cpp`.
- `Plugins/ModularGameplayExperiences/Source/ModularGameplayExperiences/Private/ActorComponent/ModularInputComponent.cpp`.
- `Plugins/ModularGameplayAbilities/Source/ModularGameplayAbilities/Private/`: `ActorComponent/ModularAbilityExtensionComponent.cpp`, `GameFeature/GameFeatureAction_AddInputBinding.cpp`.
- Engine `Plugins/EnhancedInput/Source/EnhancedInput/`: `Public/InputAction.h`, `Public/InputMappingContext.h`, `Public/InputTriggers.h`, `Public/EnhancedInputSubsystemInterface.h`, `Private/EnhancedInputSubsystemInterface.cpp`.
