#pragma once

#include "Components/ActorComponent.h"
#include "QuickBarRequestComponent.generated.h"

class UInventoryItemInstance;
class UQuickBarComponent;

/** 通过拥有者 Pawn 把轮盘的物品落位请求送到服务器。 */
UCLASS(Blueprintable, ClassGroup = (Inventory), meta = (BlueprintSpawnableComponent))
class UQuickBarRequestComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UQuickBarRequestComponent();

	/** 只放入快捷栏，不改变激活槽位。 */
	UFUNCTION(Server, Reliable, BlueprintCallable, Category = "QuickBar")
	void ServerPlaceItemInQuickBar(UInventoryItemInstance* Item);

	/** 放入快捷栏并激活对应槽位。 */
	UFUNCTION(Server, Reliable, BlueprintCallable, Category = "QuickBar")
	void ServerEquipItemFromQuickBar(UInventoryItemInstance* Item);

private:
	UQuickBarComponent* GetQuickBar() const;
	int32 PlaceItem(UQuickBarComponent& QuickBar, UInventoryItemInstance* Item) const;
};
