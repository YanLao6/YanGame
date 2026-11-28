#include "WorldTrigger/WorldTriggerInputComponent.h"

#include "GameFramework/Pawn.h"
#include "MoverComponent.h"
#include "WorldTrigger/WorldTriggerInputs.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WorldTriggerInputComponent)

UWorldTriggerInputComponent* UWorldTriggerInputComponent::FindOrAdd(APawn* Pawn)
{
	if (!Pawn || !Pawn->FindComponentByClass<UMoverComponent>())
	{
		return nullptr;
	}

	if (UWorldTriggerInputComponent* Existing = Pawn->FindComponentByClass<UWorldTriggerInputComponent>())
	{
		return Existing;
	}

	UWorldTriggerInputComponent* NewComponent = NewObject<UWorldTriggerInputComponent>(Pawn);
	NewComponent->RegisterComponent();

	return NewComponent;
}

int32 UWorldTriggerInputComponent::NextRequestId(const int32 Serial)
{
	return Serial == MAX_int32 ? 1 : Serial + 1;
}

void UWorldTriggerInputComponent::RequestLaunch(const int32 TriggerId)
{
	if (TriggerId == 0)
	{
		return;
	}

	bPendingLaunch         = true;
	PendingLaunchTriggerId = TriggerId;
	LaunchRequestSerial    = NextRequestId(LaunchRequestSerial);
}

void UWorldTriggerInputComponent::RequestTeleport(const int32 TriggerId)
{
	if (TriggerId == 0)
	{
		return;
	}

	bPendingTeleport = true;
	TeleportRequestSerial = NextRequestId(TeleportRequestSerial);
	PendingTeleportTriggerId = TriggerId;
}

void UWorldTriggerInputComponent::OnRegister()
{
	Super::OnRegister();

	// MoverComponent 只在自己 BeginPlay 时收集一次输入源，按需挂上的组件须自行登记
	CachedMoverComp = GetOwner() ? GetOwner()->FindComponentByClass<UMoverComponent>() : nullptr;
	if (CachedMoverComp)
	{
		CachedMoverComp->InputProducers.AddUnique(this);
	}
}

void UWorldTriggerInputComponent::OnUnregister()
{
	if (IsValid(CachedMoverComp))
	{
		CachedMoverComp->InputProducers.Remove(this);
	}
	CachedMoverComp = nullptr;

	Super::OnUnregister();
}

void UWorldTriggerInputComponent::ProduceInput_Implementation(int32 SimTimeMs, FMoverInputCmdContext& InputCmdResult)
{
	// 每帧显式写入：脉冲位必须在投递后的次帧确定为 false，输入命令若被跨帧复用不会重复触发
	FWorldTriggerInputs& WorldInputs = InputCmdResult.InputCollection.FindOrAddMutableDataByType<FWorldTriggerInputs>();

	WorldInputs.bWantsWorldLaunch = bPendingLaunch;
	if (bPendingLaunch)
	{
		WorldInputs.WorldLaunchRequestId = LaunchRequestSerial;
		WorldInputs.WorldLaunchTriggerId = PendingLaunchTriggerId;
	}
	else
	{
		WorldInputs.WorldLaunchRequestId = 0;
		WorldInputs.WorldLaunchTriggerId = 0;
	}

	WorldInputs.bWantsWorldTeleport = bPendingTeleport;
	WorldInputs.WorldTeleportRequestId = bPendingTeleport ? TeleportRequestSerial : 0;
	WorldInputs.WorldTeleportTriggerId = bPendingTeleport ? PendingTeleportTriggerId : 0;

	bPendingLaunch   = false;
	bPendingTeleport = false;
}
