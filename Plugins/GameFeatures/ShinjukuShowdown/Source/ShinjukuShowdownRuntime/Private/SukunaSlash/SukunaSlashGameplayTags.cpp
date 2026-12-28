#include "SukunaSlash/SukunaSlashGameplayTags.h"

namespace SukunaSlashGameplayTags
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Ability_ShinjukuShowdown_SukunaSlash, "Ability.ShinjukuShowdown.SukunaSlash", "宿傩建筑斩击能力标签");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(InputTag_ShinjukuShowdown_SukunaSlash, "InputTag.ShinjukuShowdown.SukunaSlash", "宿傩建筑斩击输入触发标签");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Cooldown_ShinjukuShowdown_SukunaSlash, "Cooldown.ShinjukuShowdown.SukunaSlash", "宿傩建筑斩击冷却标签");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(GameplayCue_ShinjukuShowdown_SukunaSlash_SlashArc, "GameplayCue.ShinjukuShowdown.SukunaSlash.SlashArc", "宿傩斩击释放瞬间刀光弧线反馈 Cue");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(GameplayCue_ShinjukuShowdown_SukunaSlash_CutCrack, "GameplayCue.ShinjukuShowdown.SukunaSlash.CutCrack", "宿傩斩击有效切开建筑切口瞬间的裂痕反馈 Cue");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(GameplayCue_ShinjukuShowdown_SukunaSlash_DebrisBurst, "GameplayCue.ShinjukuShowdown.SukunaSlash.DebrisBurst", "宿傩斩击切出过小碎块时的碎尘飞散反馈 Cue");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(GameplayCue_ShinjukuShowdown_SukunaSlash_SurfaceScar, "GameplayCue.ShinjukuShowdown.SukunaSlash.SurfaceScar", "宿傩斩击扫过不可切地面或墙面留下斩痕瞬间的反馈 Cue");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(GameplayCue_ShinjukuShowdown_SukunaSlash_SkyscraperCollapse, "GameplayCue.ShinjukuShowdown.SukunaSlash.SkyscraperCollapse", "宿傩强斩触发摩天楼整段塔体错位滑落坍塌时的震撼反馈 Cue");
}
