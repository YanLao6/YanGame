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

uint8 UWorldTriggerInputComponent::NextRequestId(uint8& Serial)
{
	++Serial;
	if (Serial == 0)
	{
		++Serial;
	}
	return Serial;
}

void UWorldTriggerInputComponent::RequestLaunch(FVector AdditiveVelocity)
{
	bPendingLaunch        = true;
	PendingLaunchVelocity = AdditiveVelocity;
	NextRequestId(LaunchRequestSerial);
}

void UWorldTriggerInputComponent::RequestTeleport(FVector Location, FRotator Rotation, bool bOverrideVelocity, FVector ExitVelocity)
{
	bPendingTeleport = true;
	NextRequestId(TeleportRequestSerial);
	PendingTeleportLocation           = Location;
	PendingTeleportRotation           = Rotation;
	bPendingTeleportOverridesVelocity = bOverrideVelocity;
	PendingTeleportExitVelocity       = ExitVelocity;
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
		WorldInputs.WorldLaunchVelocity  = PendingLaunchVelocity;
	}

	WorldInputs.bWantsWorldTeleport = bPendingTeleport;
	if (bPendingTeleport)
	{
		WorldInputs.WorldTeleportRequestId          = TeleportRequestSerial;
		WorldInputs.WorldTeleportLocation           = PendingTeleportLocation;
		WorldInputs.WorldTeleportRotation           = PendingTeleportRotation;
		WorldInputs.bWorldTeleportOverridesVelocity = bPendingTeleportOverridesVelocity;
		WorldInputs.WorldTeleportExitVelocity       = PendingTeleportExitVelocity;
	}

	bPendingLaunch   = false;
	bPendingTeleport = false;
}
