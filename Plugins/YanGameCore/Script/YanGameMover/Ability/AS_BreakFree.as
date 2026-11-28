/** 点按挣脱，由服务端结束 Clinch 或 WallGrind 的整对会话。 */
class UAS_CharacterBreakFree : UMoverInputAbility
{
	//~Begin UMoverInputAbility Interface
	UFUNCTION(BlueprintOverride)
	void ActivateAbility()
	{
		if (CachedMoverComp != nullptr)
		{
			MoverGameplay::ReleaseGrabbedState(CachedMoverComp.GetOwner());
		}
	}

	UFUNCTION(BlueprintOverride)
	void InputReleased()
	{
		EndAbility();
	}
	//~End UMoverInputAbility Interface
}
