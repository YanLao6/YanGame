#include "Security/YanMoverAbilityAuth.h"

#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "Engine/World.h"
#include "Framework/Threading.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeRWLock.h"
#include "Physics/GenericPhysicsInterface.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanMoverAbilityAuth)

namespace
{
	struct FMoverInputAuthRegistry
	{
		FCriticalSection Lock;
		TArray<const FMoverInputAuthRegistration*> Registrations;
	};

	FMoverInputAuthRegistry& GetMoverInputAuthRegistry()
	{
		static FMoverInputAuthRegistry Registry;
		return Registry;
	}
}

FMoverInputAuthRegistration::FMoverInputAuthRegistration(const TCHAR* InTagName, EMoverInputAuthRule InRule, FReadIntent InReadIntent, FClearIntent InClearIntent)
	: TagName(InTagName), Rule(InRule), ReadIntent(InReadIntent), ClearIntent(InClearIntent)
{
	FMoverInputAuthRegistry& Registry = GetMoverInputAuthRegistry();
	FScopeLock ScopeLock(&Registry.Lock);
	Registry.Registrations.Add(this);
}

FMoverInputAuthRegistration::FMoverInputAuthRegistration(const TCHAR* InTagName, FReadPulse InReadPulse, FWritePulse InWritePulse)
	: TagName(InTagName), Rule(EMoverInputAuthRule::Pulse), ReadPulse(InReadPulse), WritePulse(InWritePulse)
{
	FMoverInputAuthRegistry& Registry = GetMoverInputAuthRegistry();
	FScopeLock ScopeLock(&Registry.Lock);
	Registry.Registrations.Add(this);
}

FMoverInputAuthRegistration::~FMoverInputAuthRegistration()
{
	FMoverInputAuthRegistry& Registry = GetMoverInputAuthRegistry();
	FScopeLock ScopeLock(&Registry.Lock);
	Registry.Registrations.RemoveSingleSwap(this);
}

FYanMoverAbilityAuth::FYanMoverAbilityAuth()
{
	check(IsInGameThread());
	FMoverInputAuthRegistry& Registry = GetMoverInputAuthRegistry();
	FScopeLock ScopeLock(&Registry.Lock);
	Bindings.Reserve(Registry.Registrations.Num());
	for (const FMoverInputAuthRegistration* Registration : Registry.Registrations)
	{
		const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName(Registration->TagName), /*ErrorIfNotFound=*/false);
		const int32 BindingIndex = Bindings.Add({Registration->Rule, Registration->ReadIntent, Registration->ClearIntent,
			Registration->ReadPulse, Registration->WritePulse});
		if (!ensureMsgf(Tag.IsValid(), TEXT("移动输入授权标签不存在：%s"), Registration->TagName))
		{
			continue;
		}

		if (int32* ExistingIndex = BindingIndices.Find(Tag))
		{
			// 冲突通道不接受签发，但保留所有清理回调。
			if (*ExistingIndex != INDEX_NONE)
			{
				Bindings[*ExistingIndex].SlotIndex = INDEX_NONE;
				*ExistingIndex = INDEX_NONE;
			}
			ensureMsgf(false, TEXT("移动输入授权通道重复登记：%s"), Registration->TagName);
			continue;
		}

		if (!ensureMsgf((Registration->Rule == EMoverInputAuthRule::Pulse && Registration->ReadPulse && Registration->WritePulse)
			|| (Registration->Rule == EMoverInputAuthRule::Window && Registration->ReadIntent && Registration->ClearIntent),
			TEXT("移动输入授权绑定配置无效：%s"), Registration->TagName))
		{
			BindingIndices.Add(Tag, INDEX_NONE);
			continue;
		}

		Bindings[BindingIndex].SlotIndex = Registration->Rule == EMoverInputAuthRule::Pulse
			? PulseSlots.AddDefaulted() : WindowSlots.AddDefaulted();
		BindingIndices.Add(Tag, BindingIndex);
	}
}

const FYanMoverAbilityAuth::FBinding* FYanMoverAbilityAuth::FindBinding(FGameplayTag Channel) const
{
	const int32* Index = BindingIndices.Find(Channel);
	return Index && *Index != INDEX_NONE ? &Bindings[*Index] : nullptr;
}

EMoverInputAuthRule FYanMoverAbilityAuth::GetChannelRule(FGameplayTag Channel) const
{
	const FBinding* Binding = FindBinding(Channel);
	return Binding ? Binding->Rule : EMoverInputAuthRule::None;
}

int32 FYanMoverAbilityAuth::AllocateLocalPulseRequestId(const FGameplayTag Channel)
{
	check(IsInGameThread());
	const FBinding* Binding = FindBinding(Channel);
	if (!Binding || Binding->Rule != EMoverInputAuthRule::Pulse)
	{
		return 0;
	}

	UE::TWriteScopeLock ScopeLock(Lock);
	int32& Serial = PulseSlots[Binding->SlotIndex].LocalRequestSerial;
	Serial = Serial == MAX_int32 ? 1 : Serial + 1;
	return Serial;
}

void FYanMoverAbilityAuth::GrantPulse(const FGameplayTag Channel, const int32 ActivationId, const double ExpireDurationSeconds, const double NowSeconds)
{
	const FBinding* Binding = FindBinding(Channel);
	if (!Binding || Binding->Rule != EMoverInputAuthRule::Pulse || ActivationId == 0)
	{
		return;
	}

	UE::TWriteScopeLock ScopeLock(Lock);
	FPulseSlot& Slot = PulseSlots[Binding->SlotIndex];
	for (auto It = Slot.Grants.CreateIterator(); It; ++It)
	{
		if (NowSeconds > It.Value())
		{
			It.RemoveCurrent();
		}
	}
	if (Slot.Grants.Num() < 4 && !Slot.Grants.Contains(ActivationId))
	{
		Slot.Grants.Add(ActivationId, NowSeconds + FMath::Clamp(ExpireDurationSeconds, 0.1, DefaultPulseExpireSeconds));
	}
}

void FYanMoverAbilityAuth::OpenWindow(const FGameplayTag Channel, const double MaxDurationSeconds, const double NowSeconds)
{
	const FBinding* Binding = FindBinding(Channel);
	if (!Binding || Binding->Rule != EMoverInputAuthRule::Window)
	{
		return;
	}

	UE::TWriteScopeLock ScopeLock(Lock);
	FWindowSlot&        Slot = WindowSlots[Binding->SlotIndex];
	Slot.bOpen               = true;
	Slot.bActivationConsumed = false;
	Slot.bClosing = false;
	Slot.HardExpireAtSeconds = NowSeconds + FMath::Max(MaxDurationSeconds, 0.1);
	Slot.SoftExpireAtSeconds = Slot.HardExpireAtSeconds;
}

void FYanMoverAbilityAuth::CloseWindow(const FGameplayTag Channel, const double GraceSeconds, const double NowSeconds)
{
	const FBinding* Binding = FindBinding(Channel);
	if (!Binding || Binding->Rule != EMoverInputAuthRule::Window)
	{
		return;
	}

	UE::TWriteScopeLock ScopeLock(Lock);
	FWindowSlot&        Slot = WindowSlots[Binding->SlotIndex];
	if (!Slot.bOpen)
	{
		return;
	}

	Slot.bClosing = true;
	Slot.SoftExpireAtSeconds = FMath::Min(Slot.SoftExpireAtSeconds, NowSeconds + FMath::Max(GraceSeconds, 0.0));
}

void FYanMoverAbilityAuth::RevokeImmediate(const FGameplayTag Channel)
{
	const FBinding* Binding = FindBinding(Channel);
	if (!Binding)
	{
		return;
	}

	UE::TWriteScopeLock ScopeLock(Lock);
	if (Binding->Rule == EMoverInputAuthRule::Pulse)
	{
		// 保留历史裁决和序号水位，只撤销尚未完成的配对。
		FPulseSlot& Pulse = PulseSlots[Binding->SlotIndex];
		Pulse.Grants.Reset();
		Pulse.Pending.Reset();
	}
	else
	{
		FWindowSlot& Slot = WindowSlots[Binding->SlotIndex];
		Slot.bOpen = false;
		Slot.HardExpireAtSeconds = 0.0;
		Slot.SoftExpireAtSeconds = 0.0;
	}
}

bool FYanMoverAbilityAuth::IsWindowAuthorized(const FGameplayTag Channel, const double NowSeconds) const
{
	const FBinding* Binding = FindBinding(Channel);
	if (!Binding || Binding->Rule != EMoverInputAuthRule::Window)
	{
		return false;
	}

	UE::TReadScopeLock ScopeLock(Lock);
	const FWindowSlot& Slot = WindowSlots[Binding->SlotIndex];
	return Slot.bOpen && NowSeconds <= Slot.SoftExpireAtSeconds && NowSeconds <= Slot.HardExpireAtSeconds;
}

bool FYanMoverAbilityAuth::CanConsumeWindowActivation(const FGameplayTag Channel, const double NowSeconds) const
{
	const FBinding* Binding = FindBinding(Channel);
	if (!Binding || Binding->Rule != EMoverInputAuthRule::Window)
	{
		return false;
	}

	UE::TReadScopeLock ScopeLock(Lock);
	return WindowSlots[Binding->SlotIndex].CanConsumeActivation(NowSeconds);
}

bool FYanMoverAbilityAuth::TryConsumeWindowActivation(const FGameplayTag Channel, const double NowSeconds)
{
	const FBinding* Binding = FindBinding(Channel);
	if (!Binding || Binding->Rule != EMoverInputAuthRule::Window)
	{
		return false;
	}
	UE::TWriteScopeLock ScopeLock(Lock);
	FWindowSlot& Slot = WindowSlots[Binding->SlotIndex];
	if (!Slot.CanConsumeActivation(NowSeconds))
	{
		return false;
	}
	Slot.bActivationConsumed = true;
	return true;
}

void FYanMoverAbilityAuth::BeginKinesisSession(const double MinEngageSeconds, const double MaxSessionSeconds, const double NowSeconds)
{
	UE::TWriteScopeLock ScopeLock(Lock);
	const double        EffectiveEngage = (MinEngageSeconds > 0.0)
	                                          ? FMath::Max(MinEngageSeconds - KinesisEngageJitterSlackSeconds, 0.0)
	                                          : 0.0;
	++KinesisSessionGeneration;
	KinesisSession.bActive              = true;
	KinesisSession.bConsumed            = false;
	KinesisSession.EngageReadyAtSeconds = NowSeconds + EffectiveEngage;
	KinesisSession.ExpireAtSeconds      = NowSeconds + FMath::Max(MaxSessionSeconds, EffectiveEngage + EndWindowGraceSeconds);
}

void FYanMoverAbilityAuth::EndKinesisSession(const bool bWasCancelled, const double GraceSeconds, const double NowSeconds)
{
	UE::TWriteScopeLock ScopeLock(Lock);
	if (!KinesisSession.bActive)
	{
		return;
	}

	// 被取消、已核销、或未按满门槛提前松手：立即废止会话，杜绝提前松手后延迟补发伪造事件
	if (bWasCancelled || KinesisSession.bConsumed || NowSeconds < KinesisSession.EngageReadyAtSeconds)
	{
		KinesisSession = FKinesisSessionSlot{};
		return;
	}

	KinesisSession.ExpireAtSeconds = FMath::Min(KinesisSession.ExpireAtSeconds, NowSeconds + FMath::Max(GraceSeconds, 0.0));
}

bool FYanMoverAbilityAuth::TryConsumeKinesisExecution(
	const bool bRequireSession, const bool bFromSessionEvent, const double MinIntervalSeconds, const double NowSeconds)
{
	if (!ReserveKinesisExecution(bRequireSession, bFromSessionEvent, NowSeconds))
	{
		return false;
	}
	FinishKinesisExecution(true, MinIntervalSeconds, NowSeconds);
	return true;
}

bool FYanMoverAbilityAuth::ReserveKinesisExecution(const bool bRequireSession, const bool bFromSessionEvent, const double NowSeconds)
{
	UE::TWriteScopeLock ScopeLock(Lock);
	if (bKinesisExecutionReserved || NowSeconds < NextKinesisAllowedAtSeconds)
	{
		return false;
	}
	if (bRequireSession && (!bFromSessionEvent || !KinesisSession.bActive || KinesisSession.bConsumed
	    || NowSeconds < KinesisSession.EngageReadyAtSeconds || NowSeconds > KinesisSession.ExpireAtSeconds))
	{
		return false;
	}
	bKinesisExecutionReserved = true;
	if (bRequireSession)
	{
		ReservedKinesisSession = KinesisSessionGeneration;
	}
	return true;
}

void FYanMoverAbilityAuth::FinishKinesisExecution(const bool bCommitted, const double MinIntervalSeconds, const double NowSeconds)
{
	UE::TWriteScopeLock ScopeLock(Lock);
	if (!bKinesisExecutionReserved)
	{
		return;
	}
	if (bCommitted)
	{
		if (ReservedKinesisSession.IsSet() && ReservedKinesisSession.GetValue() == KinesisSessionGeneration)
		{
			KinesisSession.bConsumed = true;
			KinesisSession.bActive = false;
		}
		NextKinesisAllowedAtSeconds = NowSeconds + FMath::Max(MinIntervalSeconds, 0.0);
	}
	ReservedKinesisSession.Reset();
	bKinesisExecutionReserved = false;
}

void FYanMoverAbilityAuth::SetServerGrappleInput(const FGrappleInput& Input)
{
	UE::TWriteScopeLock ScopeLock(Lock);
	ServerGrappleInput = Input;
}

void FYanMoverAbilityAuth::ApplyServerGrappleInput(const int32 ServerFrame, const bool bIsResimulating, FYanCharacterInputs& InOutInputs)
{
	static const FGameplayTag GrappleTag = FGameplayTag::RequestGameplayTag(TEXT("Mover.Auth.Grapple"));
	const FBinding* Binding = FindBinding(GrappleTag);
	UE::TWriteScopeLock ScopeLock(Lock);

	FGrappleInput Input;
	const uint32 SlotIndex = static_cast<uint32>(ServerFrame) % GrappleInputHistorySize;
	const FGrappleInputFrame* Previous = GrappleInputHistory.Find(SlotIndex);
	if (Previous && Previous->ServerFrame == ServerFrame)
	{
		Input = Previous->Input;
	}
	else if (!bIsResimulating && ServerFrame != INDEX_NONE)
	{
		if (Binding && Binding->Rule == EMoverInputAuthRule::Window && Binding->SlotIndex != INDEX_NONE)
		{
			const FWindowSlot& Window = WindowSlots[Binding->SlotIndex];
			const double Now = FPlatformTime::Seconds();
			if (Window.bOpen && Now <= Window.SoftExpireAtSeconds && Now <= Window.HardExpireAtSeconds)
			{
				Input = ServerGrappleInput;
			}
		}
		GrappleInputHistory.Add(SlotIndex, FGrappleInputFrame{ServerFrame, Input});
	}

	InOutInputs.bIsGrapplingActive = Input.bPullSelf;
	InOutInputs.bGrapplePullsTarget = false;
	InOutInputs.GrappleHookLocation = Input.HookLocation;
	InOutInputs.GrappleAnchorPoint = Input.AnchorPoint;
	InOutInputs.GrappleTargetLocation = FVector::ZeroVector;
}

void FYanMoverAbilityAuth::SanitizeServerInputs(const int32 ServerFrame, FYanCharacterInputs& InOutInputs, const double NowSeconds,
	const bool bIsResimulating, const FCharacterDefaultInputs* CharacterInputs, const bool bRemoteInput, const bool bAllowPulse)
{
	// 贴墙的权威运动由双人会话下发；所有端只用输入表达按住意图。
	InOutInputs.WallGrindPath.Reset();
	InOutInputs.WallGrindEntrySpeed = 0.f;
	InOutInputs.WallGrindStartSimTimeMs = 0.0;
	InOutInputs.bHasServerWallGrindInput = false;

	UE::TWriteScopeLock ScopeLock(Lock);
	for (const FBinding& Binding : Bindings)
	{
		if (Binding.Rule == EMoverInputAuthRule::Pulse && Binding.WritePulse)
		{
			FPulseInput Admitted;
			if (Binding.SlotIndex != INDEX_NONE)
			{
				FPulseInput Input = Binding.ReadPulse(InOutInputs, CharacterInputs);
				if (bRemoteInput && Input.ActivationId <= 0)
				{
					Input = {};
				}
				Admitted = EvaluatePulse_Locked(PulseSlots[Binding.SlotIndex], ServerFrame, Input, NowSeconds, bIsResimulating, bAllowPulse);
			}
			Binding.WritePulse(InOutInputs, Admitted);
			continue;
		}

		if (Binding.ClearIntent && (Binding.SlotIndex == INDEX_NONE || !EvaluateWindow_Locked(WindowSlots[Binding.SlotIndex],
			ServerFrame, Binding.ReadIntent(InOutInputs) != 0, NowSeconds, bIsResimulating)))
		{
			Binding.ClearIntent(InOutInputs);
		}
	}
}

FYanMoverAbilityAuth::FPulseInput FYanMoverAbilityAuth::EvaluatePulse_Locked(FPulseSlot& Slot, const int32 ServerFrame,
	const FPulseInput& Input, const double NowSeconds, const bool bIsResimulating, const bool bAllowPulse)
{
	const bool bHasFrame = ServerFrame != INDEX_NONE;
	const uint32 HistoryIndex = static_cast<uint32>(ServerFrame) % PulseHistorySize;
	if (bIsResimulating || (bHasFrame && ServerFrame <= Slot.LastEvaluatedFrame))
	{
		const FPulseAdmission* Previous = Slot.RecentAdmissions.Find(HistoryIndex);
		return bAllowPulse && bHasFrame && Previous && Previous->ServerFrame == ServerFrame
			&& static_cast<int64>(Slot.LastEvaluatedFrame) - ServerFrame < PulseHistorySize ? Previous->Input : FPulseInput{};
	}
	if (bHasFrame)
	{
		Slot.LastEvaluatedFrame = ServerFrame;
	}

	const bool bNewInput = Input.ActivationId != 0 && FMoverPulseState::IsNewRequest(Input.RequestId, Slot.LastObservedRequestId);
	if (bNewInput)
	{
		Slot.LastObservedRequestId = Input.RequestId;
	}
	if (!bAllowPulse)
	{
		for (const auto& Pending : Slot.Pending)
		{
			Slot.Grants.Remove(Pending.Input.ActivationId);
		}
		Slot.Pending.Reset();
		if (bNewInput)
		{
			Slot.Grants.Remove(Input.ActivationId);
		}
		return {};
	}

	Slot.Pending.RemoveAll([NowSeconds](const FPendingPulse& Pending) { return NowSeconds > Pending.ExpiresAt; });
	if (bNewInput && Slot.Pending.Num() < 4 && !Slot.Pending.ContainsByPredicate([&Input](const FPendingPulse& Pending)
	{
		return Pending.Input.ActivationId == Input.ActivationId;
	}))
	{
		Slot.Pending.Add({.Input = Input, .ExpiresAt = NowSeconds + DefaultPulseExpireSeconds});
	}

	FPulseInput Admitted;
	if (bHasFrame)
	{
		// 每通道每帧只能接受一个请求。当多个授权同时就绪时优先当前输入，其余不留到下一帧。
		Slot.Pending.RemoveAll([&](const FPendingPulse& Pending)
		{
			const double* GrantExpiry = Slot.Grants.Find(Pending.Input.ActivationId);
			if (!GrantExpiry || NowSeconds > *GrantExpiry)
			{
				return false;
			}
			Slot.Grants.Remove(Pending.Input.ActivationId);
			if (Admitted.RequestId == 0 || (bNewInput && Pending.Input.RequestId == Input.RequestId))
			{
				Admitted = Pending.Input;
			}
			return true;
		});
		if (Admitted.RequestId != 0)
		{
			Slot.Pending.RemoveAll([&Admitted](const FPendingPulse& Pending)
			{
				return !FMoverPulseState::IsNewRequest(Pending.Input.RequestId, Admitted.RequestId);
			});
			// 只为重模拟保留这次裁决，不以运动效果成功作为核销条件。
			Slot.RecentAdmissions.Add(HistoryIndex, {.ServerFrame = ServerFrame, .Input = Admitted});
		}
	}
	return Admitted;
}

bool FYanMoverAbilityAuth::EvaluateWindow_Locked(FWindowSlot& Slot, const int32 ServerFrame, const bool bInputFlag, const double NowSeconds, const bool bIsResimulating)
{
	constexpr uint32 HistorySize = 256;
	const bool bHasFrame = ServerFrame != INDEX_NONE;
	const uint32 HistoryIndex = static_cast<uint32>(ServerFrame) % HistorySize;
	if (bIsResimulating || (bHasFrame && ServerFrame <= Slot.LastEvaluatedFrame))
	{
		const int32* AllowedFrame = Slot.RecentAllowedFrames.Find(HistoryIndex);
		return bInputFlag && bHasFrame && AllowedFrame && *AllowedFrame == ServerFrame
			&& static_cast<int64>(Slot.LastEvaluatedFrame) - ServerFrame < HistorySize;
	}

	if (bHasFrame)
	{
		Slot.LastEvaluatedFrame = ServerFrame;
	}
	if (!bInputFlag)
	{
		return false;
	}

	const bool bValid = Slot.bOpen && NowSeconds <= Slot.SoftExpireAtSeconds && NowSeconds <= Slot.HardExpireAtSeconds;
	if (!bValid)
	{
		Slot.bOpen = false;
		return false;
	}
	if (bHasFrame)
	{
		Slot.RecentAllowedFrames.Add(HistoryIndex, ServerFrame);
	}
	return true;
}

namespace YanMoverSecurity
{
	bool HasBlockingObjectNear_PhysicsThread(
		const FChaosMoverSimulationDefaultInputs& SimInputs,
		const FVector&                            Center,
		float                                     Radius,
		ECollisionChannel                         ObjectType)
	{
		Chaos::EnsureIsInPhysicsThreadContext();

		if (!SimInputs.World || Radius <= 0.f || !IsFiniteVector(Center))
		{
			return false;
		}

		// SpherecastMulti 在物理线程安全运行且不解引用 AActor；微小位移同时覆盖起始重叠（bStartPenetrating）与邻域阻挡
		TArray<FHitResult>          Hits;
		FCollisionObjectQueryParams ObjectParams(ObjectType);
		const FVector               SweepEnd = Center + FVector(0.0, 0.0, 1.0);
		if (!Chaos::Private::FGenericPhysicsInterface_Internal::SpherecastMulti(
				SimInputs.World,
				Radius,
				Hits,
				Center,
				SweepEnd,
				SimInputs.CollisionChannel,
				SimInputs.CollisionQueryParams,
				SimInputs.CollisionResponseParams,
				ObjectParams))
		{
			return false;
		}

		for (const FHitResult& Hit : Hits)
		{
			if (Hit.bBlockingHit || Hit.bStartPenetrating)
			{
				return true;
			}
		}
		return !Hits.IsEmpty();
	}

	FVector SweepClampedTarget_PhysicsThread(
		const FChaosMoverSimulationDefaultInputs& SimInputs,
		const FVector&                            Start,
		const FVector&                            DesiredEnd,
		float                                     InSurfaceClearance)
	{
		Chaos::EnsureIsInPhysicsThreadContext();

		if (!SimInputs.World || !IsFiniteVector(Start) || !IsFiniteVector(DesiredEnd))
		{
			return Start;
		}

		const FVector Delta = DesiredEnd - Start;
		if (Delta.IsNearlyZero())
		{
			return Start;
		}

		// 取略小于胶囊半径的球体在物理线程验证直线通路：既不卡住正常贴地面微凸，又能挡住隔墙伪造终点
		const float        ProbeRadius = FMath::Max(SimInputs.PawnCollisionRadius - 4.0f, 8.0f);
		TArray<FHitResult> Hits;
		if (Chaos::Private::FGenericPhysicsInterface_Internal::SpherecastMulti(
				SimInputs.World,
				ProbeRadius,
				Hits,
				Start,
				DesiredEnd,
				SimInputs.CollisionChannel,
				SimInputs.CollisionQueryParams,
				SimInputs.CollisionResponseParams))
		{
			const FHitResult& BlockingHit = Hits.Last();
			if (BlockingHit.bBlockingHit)
			{
				if (BlockingHit.bStartPenetrating)
				{
					return Start;
				}
				const FVector Dir = Delta.GetSafeNormal();
				return BlockingHit.Location - Dir * FMath::Max(InSurfaceClearance, 0.0f);
			}
		}

		return DesiredEnd;
	}
}

void UYanMoverSecuritySubsystem::Deinitialize()
{
	TMap<FObjectKey, TSharedPtr<FYanMoverAbilityAuth>> RetiredAuth;
	{
		UE::TWriteScopeLock ScopeLock(MapLock);
		RetiredAuth = MoveTemp(AuthByActor);
	}
	for (const auto& Entry : RetiredAuth)
	{
		if (AActor* Actor = Cast<AActor>(Entry.Key.ResolveObjectPtr()))
		{
			Actor->OnEndPlay.RemoveDynamic(this, &ThisClass::HandleActorEndPlay);
			Actor->OnDestroyed.RemoveDynamic(this, &ThisClass::HandleActorDestroyed);
		}
	}
	Super::Deinitialize();
}

TSharedPtr<FYanMoverAbilityAuth> UYanMoverSecuritySubsystem::FindOrCreateAuth(AActor* Actor)
{
	check(IsInGameThread());
	if (!IsValid(Actor) || Actor->IsActorBeingDestroyed() || Actor->GetWorld() != GetWorld())
	{
		return nullptr;
	}

	const FObjectKey Key(Actor);
	{
		UE::TReadScopeLock ScopeLock(MapLock);
		if (const TSharedPtr<FYanMoverAbilityAuth>* Existing = AuthByActor.Find(Key))
		{
			return *Existing;
		}
	}

	UE::TWriteScopeLock          ScopeLock(MapLock);
	TSharedPtr<FYanMoverAbilityAuth>& Entry = AuthByActor.FindOrAdd(Key);
	if (!Entry.IsValid())
	{
		Entry = MakeShared<FYanMoverAbilityAuth>();
		Actor->OnEndPlay.AddUniqueDynamic(this, &ThisClass::HandleActorEndPlay);
		Actor->OnDestroyed.AddUniqueDynamic(this, &ThisClass::HandleActorDestroyed);
	}
	return Entry;
}

TSharedPtr<FYanMoverAbilityAuth> UYanMoverSecuritySubsystem::FindAuth(const AActor* Actor) const
{
	if (!Actor)
	{
		return nullptr;
	}

	UE::TReadScopeLock ScopeLock(MapLock);
	if (const TSharedPtr<FYanMoverAbilityAuth>* Existing = AuthByActor.Find(FObjectKey(Actor)))
	{
		return *Existing;
	}
	return nullptr;
}

void UYanMoverSecuritySubsystem::HandleActorEndPlay(AActor* Actor, EEndPlayReason::Type /*EndPlayReason*/)
{
	HandleActorDestroyed(Actor);
}

void UYanMoverSecuritySubsystem::HandleActorDestroyed(AActor* Actor)
{
	Actor->OnEndPlay.RemoveDynamic(this, &ThisClass::HandleActorEndPlay);
	Actor->OnDestroyed.RemoveDynamic(this, &ThisClass::HandleActorDestroyed);
	UE::TWriteScopeLock ScopeLock(MapLock);
	AuthByActor.Remove(FObjectKey(Actor));
}
