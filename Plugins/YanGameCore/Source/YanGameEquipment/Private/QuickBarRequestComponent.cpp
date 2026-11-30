#include "QuickBarRequestComponent.h"

#include "Equipment/QuickBarComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/InventoryItemInstance.h"
#include "Inventory/InventoryManagerComponent.h"
#include "ItemDisplay/ItemDisplayTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(QuickBarRequestComponent)

namespace
{
	FGameplayTagContainer GetSlotCategories(const UInventoryItemInstance& Item)
	{
		const UInventoryFragment_ItemDisplay* Fragment = Item.FindFragmentByClass<UInventoryFragment_ItemDisplay>();
		return Fragment ? Fragment->SlotCategoryTags : FGameplayTagContainer();
	}
}

UQuickBarRequestComponent::UQuickBarRequestComponent()
{
	SetIsReplicatedByDefault(true);
}

void UQuickBarRequestComponent::ServerPlaceItemInQuickBar_Implementation(UInventoryItemInstance* Item)
{
	if (UQuickBarComponent* QuickBar = GetQuickBar())
	{
		PlaceItem(*QuickBar, Item);
	}
}

void UQuickBarRequestComponent::ServerEquipItemFromQuickBar_Implementation(UInventoryItemInstance* Item)
{
	if (UQuickBarComponent* QuickBar = GetQuickBar())
	{
		const int32 SlotIndex = PlaceItem(*QuickBar, Item);
		if (SlotIndex != INDEX_NONE)
		{
			QuickBar->SetActiveSlotIndex(SlotIndex);
		}
	}
}

UQuickBarComponent* UQuickBarRequestComponent::GetQuickBar() const
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	APlayerController* Controller = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	return Controller ? Controller->FindComponentByClass<UQuickBarComponent>() : nullptr;
}

int32 UQuickBarRequestComponent::PlaceItem(UQuickBarComponent& QuickBar, UInventoryItemInstance* Item) const
{
	const AActor* Owner = GetOwner();
	const AActor* Controller = QuickBar.GetOwner();
	if (!Item || !Owner || !Owner->HasAuthority() || !Controller)
	{
		return INDEX_NONE;
	}

	const UInventoryManagerComponent* Inventory = Controller->FindComponentByClass<UInventoryManagerComponent>();
	if (!Inventory || !Inventory->GetAllItems().Contains(Item))
	{
		return INDEX_NONE;
	}

	const TArray<UInventoryItemInstance*> Slots = QuickBar.GetSlots();
	const int32 ExistingIndex = Slots.IndexOfByKey(Item);
	if (ExistingIndex != INDEX_NONE)
	{
		return ExistingIndex;
	}
	if (QuickBar.TryAddItem(Item))
	{
		return QuickBar.GetSlots().IndexOfByKey(Item);
	}

	const FGameplayTagContainer Categories = GetSlotCategories(*Item);
	for (int32 Index = 0; Index < Slots.Num(); ++Index)
	{
		const UInventoryItemInstance* Occupant = Slots[Index];
		if (!Occupant)
		{
			continue;
		}

		const FGameplayTagContainer OccupantCategories = GetSlotCategories(*Occupant);
		const bool bSameCategory = Categories.IsEmpty() ? OccupantCategories.IsEmpty() : Categories.HasAny(OccupantCategories);
		if (!bSameCategory)
		{
			continue;
		}

		const int32 PreviousActiveIndex = QuickBar.GetActiveSlotIndex();
		UInventoryItemInstance* Evicted = QuickBar.RemoveItemFromSlot(Index);
		if (!Evicted)
		{
			continue;
		}
		if (QuickBar.CanAddItemToSlot(Index, Item))
		{
			QuickBar.AddItemToSlot(Index, Item);
			return Index;
		}

		QuickBar.AddItemToSlot(Index, Evicted);
		if (PreviousActiveIndex == Index)
		{
			QuickBar.SetActiveSlotIndex(Index);
		}
	}
	return INDEX_NONE;
}
