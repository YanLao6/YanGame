#include "Camera/CameraGameplayTags.h"

namespace CameraGameplayTags
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(State_Perspective_FirstPerson, "State.Perspective.FirstPerson", "角色当前处于第一人称视角");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(State_Perspective_ThirdPerson, "State.Perspective.ThirdPerson", "角色当前处于第三人称视角");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(State_Perspective_Lock_FirstPerson, "State.Perspective.Lock.FirstPerson", "锁定第一人称视角，阻塞玩家手动切换");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(State_Perspective_Lock_ThirdPerson, "State.Perspective.Lock.ThirdPerson", "锁定第三人称视角，阻塞玩家手动切换");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(InputTag_TogglePerspective, "InputTag.TogglePerspective", "切换第一与第三人称视角输入标签");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(InputTag_Spectate_Enter, "InputTag.Spectate.Enter", "主动进入观战模式输入标签");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Cooldown_TogglePerspective, "Cooldown.TogglePerspective", "切换第一与第三人称视角防抖冷却标签");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Shot_Execution_Orbit, "Camera.Shot.Execution.Orbit", "处决与贴身抓取环绕构图运镜");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Shot_DomainExpansion, "Camera.Shot.DomainExpansion", "领域展开特写与后处理运镜");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Shot_LockOn_Duel, "Camera.Shot.LockOn.Duel", "单挑锁敌双目标构图运镜");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Shot_Death, "Camera.Shot.Death", "死亡拉远运镜");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Modifier_ADS, "Camera.Modifier.ADS", "开镜瞄准全局修饰运镜");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Modifier_Sprint, "Camera.Modifier.Sprint", "冲刺全局修饰运镜");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Modifier_Slide, "Camera.Modifier.Slide", "滑铲全局修饰运镜");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Modifier_WallGrind, "Camera.Modifier.WallGrind", "贴墙滑行倾角全局修饰运镜");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Modifier_Grapple, "Camera.Modifier.Grapple", "钩锁牵引全局修饰运镜");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Shake_Fire_Rifle, "Camera.Shake.Fire.Rifle", "步枪开火震屏");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Shake_Fire_Shotgun, "Camera.Shake.Fire.Shotgun", "霰弹枪开火震屏");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Shake_Hit_Light, "Camera.Shake.Hit.Light", "轻受击震屏");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Shake_Hit_Heavy, "Camera.Shake.Hit.Heavy", "重受击震屏");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Shake_Land_Heavy, "Camera.Shake.Land.Heavy", "重落地冲击震屏");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Shake_Blink_Snap, "Camera.Shake.Blink.Snap", "瞬移抽拉震屏");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Shake_Explosion, "Camera.Shake.Explosion", "爆炸冲击震屏");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Action_AimAtTarget, "Camera.Action.AimAtTarget", "镜头转向指定目标");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Camera_Action_AimAtKiller, "Camera.Action.AimAtKiller", "死亡镜头转向击杀者");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(GameplayCue_Camera_Impulse, "GameplayCue.Camera.Impulse", "瞬态镜头冲击与震屏表现");
}
