#include "Domain/DomainGameplayTags.h"

namespace DomainGameplayTags
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Event_ShinjukuShowdown_Domain_Start, "Event.ShinjukuShowdown.Domain.Start", "领域展开会话启动事件标签");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(PreDomainExpansion_Gojo, "PreDomainExpansion.Gojo", "五条悟领域前摇状态标签");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(PreDomainExpansion_Sukuna, "PreDomainExpansion.Sukuna", "宿傩领域前摇状态标签");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(InputTag_ShinjukuShowdown_Domain_Expand, "InputTag.ShinjukuShowdown.Domain.Expand", "通用领域展开输入标签");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(InputTag_ShinjukuShowdown_Domain_Gojo, "InputTag.ShinjukuShowdown.Domain.Gojo", "五条悟无量空处输入标签");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(InputTag_ShinjukuShowdown_Domain_Sukuna, "InputTag.ShinjukuShowdown.Domain.Sukuna", "宿傩伏魔御厨子输入标签");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Ability_ShinjukuShowdown_Domain, "Ability.ShinjukuShowdown.Domain", "领域展开技能分类标签");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Status_ShinjukuShowdown_Domain_Active, "Status.ShinjukuShowdown.Domain.Active", "角色正在维持或身处领域展开期间的状态标签");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Status_ShinjukuShowdown_Domain_UnlimitedVoidOverload, "Status.ShinjukuShowdown.Domain.UnlimitedVoidOverload", "五条悟无量空处信息过载禁锢状态标签");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Status_ShinjukuShowdown_Domain_MalevolentShrineTarget, "Status.ShinjukuShowdown.Domain.MalevolentShrineTarget", "目标处于宿傩伏魔御厨子斩击范围内的状态标签");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Status_ShinjukuShowdown_Domain_Clash, "Status.ShinjukuShowdown.Domain.Clash", "双领域押合抵消必中期间的状态标签");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Status_ShinjukuShowdown_Domain_Burnout, "Status.ShinjukuShowdown.Domain.Burnout", "领域结束后的术式熔断与冷却状态标签");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(GameplayCue_ShinjukuShowdown_Domain_Open, "GameplayCue.ShinjukuShowdown.Domain.Open", "领域展开瞬间视听反馈 Cue");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(GameplayCue_ShinjukuShowdown_Domain_Shatter, "GameplayCue.ShinjukuShowdown.Domain.Shatter", "领域结界破碎或消散视听反馈 Cue");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(GameplayCue_ShinjukuShowdown_Domain_ShrineSlash, "GameplayCue.ShinjukuShowdown.Domain.ShrineSlash", "伏魔御厨子范围斩击命中反馈 Cue");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Shot_ShinjukuShowdown_DomainExpansion_FaceCloseup, "Camera.Shot.ShinjukuShowdown.DomainExpansion.FaceCloseup", "领域展开前摇第1段正面头肩特写运镜");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Shot_ShinjukuShowdown_DomainExpansion_EyesCloseup, "Camera.Shot.ShinjukuShowdown.DomainExpansion.EyesCloseup", "领域展开前摇第2段双眼极近特写运镜");
}
