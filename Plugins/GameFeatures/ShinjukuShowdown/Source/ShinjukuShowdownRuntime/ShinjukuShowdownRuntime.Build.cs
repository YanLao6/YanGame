using UnrealBuildTool;

public class ShinjukuShowdownRuntime : ModuleRules
{
	public ShinjukuShowdownRuntime(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"GameplayAbilities",
				"GameplayTasks",
				"ChaosMover",
				"YanGameAbility",
				"YanGameplay",
				"AIModule",
				"ModularGameplayData",
				"ModularGameplayExperiences",
				"ModularGameplayActors",
				"YanGameMover",
				"Mover",
				"GameplayTags",
				"ModularGameplayAbilities", // UModularGameplayAbility 作为公开头中的基类
				"EquipManager",             // UGameplayAbility_RangedWeapon 作为公开头中的基类
				"ContextualAnimation",      // UMoverContextualAnimSceneActorComponent 的基类 UContextualAnimSceneActorComponent
				"GeometryCollectionEngine"  // AChaosDestructibleActor 的基类 AGeometryCollectionActor
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Slate",
				"SlateCore",
				"NetCore",           // FVector_NetQuantize 的序列化实现在 NetCore，import lib 不随 Engine 传递
				"EnhancedInput",
				"ModularGameplay",
				"NavigationSystem",
				"GameplayCameras",
				"TargetingSystem",
				"MotionWarping",
				"Niagara",
				"ModularTeams",      // 领域目标选择与友伤判断
				"ChaosSolverEngine", // Chaos 物理求解器协作
				"PhysicsCore",       // 读取表面物理材质以分发差异化摩擦 GameplayCue
				"FieldSystemEngine", // 向 UWorld::PhysicsField 提交 GPU 瞬态物理力场
				"AssetRegistry"      // 自动化测试按类发现项目内真实 GeometryCollection 资产
			}
		);

		SetupModulePhysicsSupport(Target);
	}
}
