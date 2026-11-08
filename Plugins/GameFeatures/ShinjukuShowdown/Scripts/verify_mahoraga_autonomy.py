"""在现有单机 PIE 中验证自主追击与攻击；需已召唤且控制本体。"""
import json
import os
import time
import unreal

attribute = unreal.GameplayAttribute()
assert attribute.import_text('(AttributeName="Health",Attribute=/Script/YanGameAbility.YanHealthSet:Health,AttributeOwner="/Script/CoreUObject.Class\'/Script/YanGameAbility.YanHealthSet\'")')
ability_library = unreal.get_default_object(unreal.load_class(None, "/Script/GameplayAbilities.AbilitySystemBlueprintLibrary"))

world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
player = unreal.GameplayStatics.get_player_controller(world, 0)
host = player.get_component_by_class(unreal.MahoragaSummonComponent)
assert host is not None
summon = host.get_editor_property("Mahoraga")
assert summon is not None and player.get_controlled_pawn() != summon
origin = summon.get_actor_location()
transform = unreal.Transform(location=origin + summon.get_actor_forward_vector() * 350,
                             rotation=summon.get_actor_rotation())
spawn_library = unreal.get_default_object(unreal.GameplayStatics.static_class())
seed = spawn_library.call_method("BeginDeferredActorSpawnFromClass", args=(world, unreal.YanPlayerBotController.static_class(), transform,
    unreal.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN, None, unreal.SpawnActorScaleMethod.MULTIPLY_WITH_ROOT))
spawn_library.call_method("FinishSpawningActor", args=(seed, transform, unreal.SpawnActorScaleMethod.MULTIPLY_WITH_ROOT))
dummy = unreal.GameplayStatics.get_game_mode(world).spawn_default_pawn_at_transform(seed, transform)
seed.possess(dummy)
dummy.set_actor_tick_enabled(False)
state = {"start": time.monotonic(), "can_attack": summon.can_attack_target(dummy)}


def tick(delta_seconds):
    if time.monotonic() - state["start"] < 4.0:
        return
    unreal.unregister_slate_post_tick_callback(state["handle"])
    result = {
        "distance": summon.get_actor_location().distance(origin),
        "target_health": ability_library.call_method("GetFloatAttribute", args=(dummy, attribute))[0],
        "can_attack": state["can_attack"],
        "final_gap": summon.get_actor_location().distance(dummy.get_actor_location()),
    }
    result["result"] = "PASS" if result["distance"] > 50 and result["target_health"] < 100 else "FAIL"
    dummy.destroy_actor()
    seed.destroy_actor()
    output = os.path.join(unreal.Paths.project_saved_dir(), "Mahoraga", "autonomy.json")
    os.makedirs(os.path.dirname(output), exist_ok=True)
    with open(output, "w", encoding="utf-8") as stream:
        json.dump(result, stream, indent=2)
    state.update(result)
    print("MAHORAGA_AUTONOMY", json.dumps(result))


state["handle"] = unreal.register_slate_post_tick_callback(tick)
unreal._mahoraga_autonomy_state = state
print("MAHORAGA_AUTONOMY_STARTED")
