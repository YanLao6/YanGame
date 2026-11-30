#pragma once

#include "GameFramework/Actor.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace GameplayWidgetBindings
{
	inline UActorComponent* FindComponent(const AActor* Owner, FName ClassName)
	{
		if (Owner)
		{
			for (UActorComponent* Component : Owner->GetComponents())
			{
				for (const UClass* Type = IsValid(Component) ? Component->GetClass() : nullptr; Type; Type = Type->GetSuperClass())
				{
					if (Type->GetFName() == ClassName)
					{
						return Component;
					}
				}
			}
		}
		return nullptr;
	}

	// 访问玩法模块的已有反射契约，不让 UI DLL 反向链接挂载它的玩法 DLL。
	class FCall
	{
	public:
		FCall(UObject* InObject, FName FunctionName)
			: Object(InObject)
			, Function(IsValid(InObject) ? InObject->FindFunction(FunctionName) : nullptr)
			, Params(Function)
		{
		}

		template <typename PropertyType>
		const PropertyType* Find(FName Name) const
		{
			return Function ? FindFProperty<PropertyType>(Function, Name) : nullptr;
		}

		void Invoke()
		{
			if (Function)
			{
				Object->ProcessEvent(Function, Params.GetStructMemory());
			}
		}

		void SetIndex(int32 Index)
		{
			if (const FIntProperty* Input = Find<FIntProperty>(TEXT("Index")))
			{
				Input->SetPropertyValue_InContainer(Data(), Index);
			}
		}

		bool BoolResult() const
		{
			const FBoolProperty* Return = Find<FBoolProperty>(TEXT("ReturnValue"));
			return Return && Return->GetPropertyValue_InContainer(Data());
		}

		int32 IntResult() const
		{
			const FIntProperty* Return = Find<FIntProperty>(TEXT("ReturnValue"));
			return Return ? Return->GetPropertyValue_InContainer(Data()) : 0;
		}

		float FloatResult() const
		{
			const FFloatProperty* Return = Find<FFloatProperty>(TEXT("ReturnValue"));
			return Return ? Return->GetPropertyValue_InContainer(Data()) : 0.0f;
		}

		uint8* Data() const { return Params.GetStructMemory(); }

	private:
		UObject* Object;
		UFunction* Function;
		mutable FStructOnScope Params;
	};
}
