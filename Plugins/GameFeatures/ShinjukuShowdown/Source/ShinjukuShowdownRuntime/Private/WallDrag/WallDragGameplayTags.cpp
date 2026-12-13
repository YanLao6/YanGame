#include "WallDrag/WallDragGameplayTags.h"

namespace WallDragGameplayTags
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Ability_ShinjukuShowdown_WallDrag, "Ability.ShinjukuShowdown.WallDrag", "按墙摩擦抓取与推进技能标签");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(InputTag_ShinjukuShowdown_WallDrag, "InputTag.ShinjukuShowdown.WallDrag", "按墙摩擦技能输入标签（默认绑定 F 键）");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Status_ShinjukuShowdown_WallDrag_Active, "Status.ShinjukuShowdown.WallDrag.Active", "攻方处于按墙摩擦全流程会话中的活跃状态标签");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Status_ShinjukuShowdown_WallDrag_Immunity, "Status.ShinjukuShowdown.WallDrag.Immunity", "甩飞结束后的短时防连抓免疫状态标签");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Cooldown_ShinjukuShowdown_WallDrag, "Cooldown.ShinjukuShowdown.WallDrag", "按墙摩擦技能冷却标签");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(GameplayCue_ShinjukuShowdown_WallDrag_Impact, "GameplayCue.ShinjukuShowdown.WallDrag.Impact", "抓持飞行撞击表面的瞬间反馈 Cue");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(GameplayCue_ShinjukuShowdown_WallDrag_Scrape_Default, "GameplayCue.ShinjukuShowdown.WallDrag.Scrape.Default", "默认表面材质的持续按面摩擦反馈 Cue");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(GameplayCue_ShinjukuShowdown_WallDrag_Scrape_Concrete, "GameplayCue.ShinjukuShowdown.WallDrag.Scrape.Concrete", "混凝土墙面按面摩擦反馈 Cue");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(GameplayCue_ShinjukuShowdown_WallDrag_Scrape_Glass, "GameplayCue.ShinjukuShowdown.WallDrag.Scrape.Glass", "玻璃幕墙按面摩擦反馈 Cue");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(GameplayCue_ShinjukuShowdown_WallDrag_Scrape_Metal, "GameplayCue.ShinjukuShowdown.WallDrag.Scrape.Metal", "金属表面按面摩擦反馈 Cue");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(GameplayCue_ShinjukuShowdown_WallDrag_Fling, "GameplayCue.ShinjukuShowdown.WallDrag.Fling", "甩飞终结释放瞬间反馈 Cue");
}
