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
				"ContextualAnimation"       // UMoverContextualAnimSceneActorComponent 的基类 UContextualAnimSceneActorComponent
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Slate",
				"SlateCore",
				"NetCore",      // FVector_NetQuantize 的序列化实现在 NetCore，import lib 不随 Engine 传递
				"EnhancedInput",
				"ModularGameplay",
				"NavigationSystem",
				"GameplayCameras",
				"TargetingSystem",
				"MotionWarping",
				"Niagara",
				"ModularTeams",             // 领域目标选择与友伤判断
				"GeometryCollectionEngine", // 按墙摩擦沿面局部定向断裂应力
				"PhysicsCore"               // 读取表面物理材质以分发差异化摩擦 GameplayCue
			}
		);

		SetupModulePhysicsSupport(Target);
	}
}
