using UnrealBuildTool;

public class YanGameUI : ModuleRules
{
	public YanGameUI(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// UI 使用会话 API；会话模块通过原生委托通知加载屏幕。
		// Session uses this module only through the loading-screen delegate.
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"ModularGameplay",
				"CommonLoadingScreen",
				"CommonUI",
				"ControlFlows",
				"CommonUser",
				"ModularGameplayExperiences",
				"UMG",
				"ModularGameplayUI",
				// 设置界面基类与设置树
				"GameSettings",
				"YanGameSetting",
				"InputCore",
				"EnhancedInput",
				"GameplayAbilities",
				"YanGameSession",
				"CoreUObject",
				"Engine",
				"SlateCore",
				"GameplayTags"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Slate",
				"ApplicationCore",
				"CommonGame",
				"ModularTeams",
				"HeroAssignmentSystem",
				"Mover",
				"YanGameMover"
			}
		);
	}
}
