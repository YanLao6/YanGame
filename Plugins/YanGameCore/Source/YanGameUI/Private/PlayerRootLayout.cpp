#include "PlayerRootLayout.h"

#include "GameplayTagContainer.h"
#include "Widgets/CommonActivatableWidgetContainer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayerRootLayout)

void UPlayerRootLayout::NativePreConstruct()
{
	if (!IsDesignTime())
	{
		const auto RegisterStack = [this](FName TagName, UCommonActivatableWidgetStack* Stack)
		{
			const FGameplayTag LayerTag = FGameplayTag::RequestGameplayTag(TagName);
			if (ensure(Stack) && LayerTag.IsValid() && GetLayerWidget(LayerTag) == nullptr)
			{
				RegisterLayer(LayerTag, Stack);
			}
		};

		RegisterStack(TEXT("UI.Layer.Game"), GameLayer_Stack.Get());
		RegisterStack(TEXT("UI.Layer.GameMenu"), GameMenu_Stack.Get());
		RegisterStack(TEXT("UI.Layer.Menu"), Menu_Stack.Get());
		RegisterStack(TEXT("UI.Layer.Modal"), Modal_Stack.Get());
	}

	Super::NativePreConstruct();
}
