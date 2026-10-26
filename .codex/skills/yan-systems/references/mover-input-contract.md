# Mover Input Contract

`FYanCharacterInputs` is the channel for a locally controlled Ability's own movement intent. Field docs live in `Plugins/YanGameCore/Source/YanGameMover/Public/YanMoverDataModelTypes.h`; this file keeps only the rules. Movement imposed on another pawn uses server-authored ChaosMover actions; it must not overwrite that pawn's uploaded input.

## Input ownership

The input collection contains independent `FMoverDataStructBase` blocks:

- `FYanCharacterInputs` (`YanGameMover`): character movement Ability intents.
- `FWorldTriggerInputs` (`YanGameMover/WorldTrigger`): launch-pad and teleporter requests, written by `UYanWorldTriggerInputComponent`. Request IDs retain rollback-safe duplicate suppression in `FYanWorldTriggerState`.
- `FAimControlInputs` (`ShinjukuShowdownRuntime/Components`): aim-control presence, throttle and Pawn-relative camera offset, written by `UAimControlComponent` in the same gameplay module. The server clamps the offset and validates throttle before deriving the target.

Producers write only their own block; consumers must tolerate a missing block. The core movement module must not depend on the gameplay module. Each block owns serialization, reconciliation, interpolation and merge behavior. Input wire layouts must match between clients and servers.

## Hard constraints

- **Single writer.** Only a locally controlled `UMoverInputAbility` subclass writes, inside `ProduceMoverInput`. `ProduceInput` runs on the local end only; the server replays the replicated struct for remote pawns.
- **Single reader.** Sim-side modes (`GenerateMove`) and transitions (`Evaluate`) use replicated inputs and simulation sync state; they must not read camera, game-thread state or Actor references. Side-channel reads are not reproducible on server resim and are the main source of rollback jitter.
- **Mutable copies must be independent.** In the current engine, `FMoverDataCollection` deep-copies through assignment, while its implicit copy constructor shares its data pointers. Create an empty tick/input/sync structure and then assign when making a mutable simulation view or a rollback test snapshot.
- **Mode switches follow a persistent flag.** Never use the one-shot `FCharacterDefaultInputs::SuggestedMovementMode` (not reproducible in resim). Enter and exit apply the same intent and geometric validity rules, so an invalid intent cannot re-enter within the same simulation step (grapple `EnterCheck`/`ExitCheck` is the template).

## Pulse vs persistent flag

Decide by how long the reader needs to see it, not by key feel.

| Form | When | Examples |
|---|---|---|
| Single-frame pulse | Reader finishes every decision on the trigger frame | `bWantsToAirDash`, `bWantsToBlink`, `bWantsToBreakFree` |
| Persistent flag | Reader keeps state across frames, or sampling can miss a tick | `bIsGrapplingActive`, `bWantsToSlide`, `bWantsToClinch` |

Anything consumed across threads or tick domains must be persistent. `bWantsToClinch`: the server must read it on the game thread to apply effects to the victim, and game ticks do not map 1:1 to sim ticks, so a pulse gets sampled away. Duplicate enqueues are filtered sim-side by tag.

## Upload a geometric value or derive it on both ends

One test: **is the value a pure function of replicated inputs plus static config?**

- Yes → do not upload; both ends derive it (air-dash direction comes from `FCharacterDefaultInputs`, speed from transition config).
- No → choose the authority model explicitly. Prefer server reconstruction when the mechanic permits it. Upload geometry only when the mechanic requires the originating client's observation, then validate it against server-owned state and the relevant time. Existing `BlinkTargetPoint`, `GrappleAnchorPoint`, and `ClinchAnchorPoint` preserve client observations because local collision/interpolation can differ; their existence does not make those values trusted.

## Shared time base

Timings both sides must agree on cannot be timed locally. `ClinchFallStartSimTimeMs` is taken from `UMoverComponent::GetLastTimeStep` by the originator; that is the server sim timeline, which client prediction also uses. Per-side timers would grow a vertical gap of g·Δt·t because the two effects start one round trip apart.

## 服务器角色数据通道

适用于当前 YanGame 的 ChaosMover Pawn。新增 RPC 前先复用已有通道：服务器能从自身状态和已有输入推导的数据，不另收一份客户端位置、方向、速度、距离或时间步。反作弊的重点是减少客户端可决定的结果和几何参数；减少字节数本身不等于输入可信。

| 数据与调用位置 | 服务器读取通道 | 边界与用途 |
|---|---|---|
| 角色位置：游戏线程中的 Mover 运动状态 | `UMoverComponent::GetSyncState().SyncStateCollection` 中的 `FMoverDefaultSyncState::GetLocation_WorldSpace()` | 对 ChaosMover 角色的运动状态判定优先读此通道，不必依赖具体组件子类。它是最近已捕获的输出；结合 `GetLastTimeStep()` 判断所处阶段，不能充当任意历史帧的状态。缺少数据块时应跳过或明确降级。 |
| 角色位置：当前游戏世界的碰撞查询、挂接与表现 | 服务器 `Pawn->GetActorLocation()`，或 Mover 的 `UpdatedComponent` 世界 Transform | 读取服务器当前世界中的实体位置是有效的；不能用客户端 RPC 覆盖它。当前物理粒子、游戏线程组件和已捕获 Mover 状态可能处于不同更新阶段，不能仅凭字段名认为同时刻一致。 |
| 角色位置与身体朝向：物理步、重模拟 | 当前回调传入的 `StartState.SyncState` 中的 `FMoverDefaultSyncState`，用 `GetLocation_WorldSpace()` / `GetOrientation_WorldSpace()` | 使用本次模拟步的状态。物理线程不读取 Pawn、Controller、Camera 或组件的最新游戏线程缓存。历史命中校验需要对应帧的历史状态，最新快照不能替代。 |
| 玩家视角朝向：服务器游戏线程技能、操控物体 | `Mover->GetLastInputCmd().InputCollection` 中的 `FCharacterDefaultInputs.ControlRotation` | `UYanHeroInputComponent::ProduceInput_Implementation` 从拥有端 Controller 写入，随后随 NetworkPhysics 输入传输。它是最近用于模拟的输入，包含 Pitch / Yaw；无需再上报 CameraDirection。依然属于客户端意图，不能据此宣称已防止自瞄或非法命中。 |
| 玩家视角朝向：物理步、重模拟 | 本步 `InputCmd.InputCollection` 中的 `FCharacterDefaultInputs.ControlRotation` | 必须与该步位置一起使用。不能在回滚时读 `GetLastInputCmd()` 的游戏线程缓存，也不能用 `OrientationIntent` 或身体旋转替代视角。 |
| 游戏线程瞄准原点与前向 | `UMoverQueryLibrary::GetOwnerViewLocationAndForward` | 复用项目已有接口：原点为 `Pawn::GetPawnViewLocation()`，方向为上述 Mover 输入；缺输入时此通用接口回退到身体朝向。要求真实视角的调用方须先检查输入是否存在、是否有限。当前 `APawn` 默认视点为 Actor 位置加 `BaseEyeHeight`，不包含第三人称肩偏、弹簧臂碰撞或第一人称头骨偏移。 |
| 拥有端相机与动画的即时视角 | 本地 `Controller->GetControlRotation()` / `Pawn->GetControlRotation()` | 是 Mover 视角输入的来源，适合本地表现。`APawn::GetControlRotation()` 无 Controller 时返回零；远端玩家的 Controller 不会在其他客户端普遍存在。服务器远端 Pawn 的技能判定应消费已接收的 Mover 输入，不能假定 Controller 当前值与之自动同步。 |

`UChaosMoverBackendComponent::FinalizeFrame` 汇总模拟输出，并以受控物理粒子的 Transform 更新默认状态，再调用 `UMoverComponent::SetSimulationOutput` 更新 `GetSyncState()` 和 `GetLastInputCmd()` 的缓存。这也是游戏线程与物理线程必须区分读取入口的原因。

项目当前 `UYanCharacterAnimInstance::UpdateEssentialValues` 用 `YanPawn.GetControlRotation().Pitch` 计算 `AimPitch`；它与输入生产器在拥有端同源，但这不表示远端动画已经消费了 Mover 的网络输入。涉及远端瞄准动画时应检查这条读取路径，复用现有 Mover 输入，避免另建视角上传 RPC。身体朝向与视角朝向在 `FaceMovement` 模式下可以不同。

典型用法：`AYanAttractionActor` 在服务器复用瞄准接口计算自身移动；客户端的 `SubmitControlInput` 只提交变化后的 `-1/0/1` 推拉状态，服务器用自己的帧时间、距离和速度配置推进。服务器检查操控阶段和输入范围，位置、视点、目标距离及球速都不由该 RPC 提供。技能命中、遮挡、权限等规则仍须由各自权威模块裁决。

实现依据：`YanGameplay/Private/Hero/YanHeroInputComponent.cpp`、`YanGameMover/Private/MoverLibrary/MoverQueryLibrary.cpp`、`YanGameMover/Private/Actor/YanAttractionActor.cpp`、`YanGameCore/Script/YanGameplay/Hero/YanCharacterAnimInstance.as`；引擎 `MoverComponent`、`ChaosMoverBackend`、`FCharacterDefaultInputs::NetSerialize` 与 `APawn::GetControlRotation/GetPawnViewLocation`。接口以符号定位，不绑定行号。

## Adding a field

Update `NetSerialize`, `ShouldReconcile`, `Merge`, `Interpolate`. `ShouldReconcile` is the one usually forgotten (symptom: under- or over-correction). `FCharacterDefaultInputs` needs no change.

## Boundaries

- External attraction uses `RefreshRadialAttractionToTarget` to deliver `FYanAttractionSettings` through an Authority action. The action only updates `FYanAttractionState`; `UChaosAttractionMode` derives a bounded three-dimensional directional input each physics step and reuses `UChaosFlyingMode`. The inner-radius lock persists until source cancellation, including while the pawn falls behind the center. Mode registration and `UChaosAttractionEnterCheck::TransitionToMode` belong to the character's Mover component Blueprint. Configuration, state ownership and verification scope: `Docs/Developer/AttractionMovement.md`.
- Grapple direction validity lives in `UChaosGrapplingExitCheck::IsHookOutsideForwardHemisphere`: a vertical dividing plane through the simulated player location follows only `FCharacterDefaultInputs::ControlRotation.Yaw`. Pitch, Roll and hook height do not tilt the plane. Hook position comes from `FYanCharacterInputs::GrappleHookLocation`, independently of the pulling meeting point. A horizontal angle of 90° or greater ends the grapple; directly above/below lies on the plane and also exits. The Ability reuses this check during game-thread finalization for cleanup, including target-only pulling and synchronized-start waiting.
- Movement intent only. Damage and hit resolution go through GAS TargetData.
- Projectiles are cosmetic plus a hit probe on the local end; the server neither spawns them nor treats their collision as movement truth.
- Client-authoritative hits are cheatable; server-side validation of uploaded geometry (range, facing, target existence) is a known, unimplemented hardening item.

## See also

- `MoverGrapplingAbility.as` (symmetric enter/exit), `MoverSlideAbility.as` with `CharacterSlideCheck`/`CharacterSlideExitCheck`
- `ue-mover` skill and its `references/chaosmover.md`
- `Docs/Spec_ChaosMover网络确定性改造.md` — design basis and acceptance criteria
