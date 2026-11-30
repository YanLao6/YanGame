#pragma once

#include "Actor/YanCuttableActor.h"
#include "StaticMeshCuttableActor.generated.h"


class UStaticMeshComponent;

/** 从蓝图配置的静态网格初始化可切割的 Geometry Collection。 */
UCLASS(BlueprintType, Blueprintable)
class YANGAMECUTTING_API AStaticMeshCuttableActor : public AYanCuttableActor
{
	GENERATED_BODY()

public:
	AStaticMeshCuttableActor();

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Components")
	TObjectPtr<UStaticMeshComponent> CutMesh;

protected:
	//~Begin AActor Interface
	virtual void BeginPlay() override;
	//~End AActor Interface
};

