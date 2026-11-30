using UnrealBuildTool;

public class YanGameEquipment : ModuleRules
{
    public YanGameEquipment(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
                "CoreUObject",
                "Engine",
            }
        );

        PrivateDependencyModuleNames.AddRange(new[]
        {
            "EquipManager",
            "GameplayAbilities",
            "GameplayMessageRuntime",
            "GameplayTags",
            "GameplayTasks",
            "ModularGameplayAbilities",
            "ModularGameplayExperiences",
            "ModularGameplayUI",
            "YanGameAbility",
            "YanGameUI",
            "CommonGame",
            "CommonUI",
            "DataRegistry",
            "InputCore",
            "SlateCore",
            "UMG",
        });
    }
}