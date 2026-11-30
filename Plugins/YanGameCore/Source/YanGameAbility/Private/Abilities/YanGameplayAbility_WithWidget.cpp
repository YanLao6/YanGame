#include "Abilities/YanGameplayAbility_WithWidget.h"

#include "Blueprint/UserWidget.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanGameplayAbility_WithWidget)

void UYanGameplayAbility_WithWidget::OnGiveAbility(const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilitySpec& Spec)
{
	Super::OnGiveAbility(ActorInfo, Spec);

	if (!IsInstantiated() || !WidgetExtensionHandles.IsEmpty())
	{
		return;
	}

	AActor* ContextActor = ActorInfo ? ActorInfo->OwnerActor.Get() : nullptr;
	UWorld* World = ContextActor ? ContextActor->GetWorld() : nullptr;
	UUIExtensionSubsystem* ExtensionSubsystem = World ? World->GetSubsystem<UUIExtensionSubsystem>() : nullptr;
	if (!ExtensionSubsystem)
	{
		return;
	}

	const int32 WidgetCount = FMath::Min(WidgetClasses.Num(), WidgetExtensionPointTags.Num());
	for (int32 Index = 0; Index < WidgetCount; ++Index)
	{
		if (WidgetClasses[Index] && WidgetExtensionPointTags[Index].IsValid())
		{
			FUIExtensionHandle Handle = ExtensionSubsystem->RegisterExtensionAsWidgetForContext(WidgetExtensionPointTags[Index], ContextActor, WidgetClasses[Index], -1);
			if (Handle.IsValid())
			{
				WidgetExtensionHandles.Add(MoveTemp(Handle));
			}
		}
	}
}

void UYanGameplayAbility_WithWidget::OnRemoveAbility(const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilitySpec& Spec)
{
	TArray<FUIExtensionHandle> Handles = MoveTemp(WidgetExtensionHandles);
	WidgetExtensionHandles.Reset();
	for (FUIExtensionHandle& Handle : Handles)
	{
		Handle.Unregister();
	}

	Super::OnRemoveAbility(ActorInfo, Spec);
}
