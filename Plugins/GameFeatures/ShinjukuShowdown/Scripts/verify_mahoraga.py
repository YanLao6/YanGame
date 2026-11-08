"""在单机 PIE 中验证连招和显隐；需已接管魔虚罗且配置有效队伍。"""
import json
import os
import time
import unreal

world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
player = unreal.GameplayStatics.get_player_controller(world, 0)
host = player.get_component_by_class(unreal.MahoragaSummonComponent)
assert host is not None
data = host.get_editor_property("MahoragaPawnData")
input_config = next(fragment for fragment in data.get_editor_property("fragments")
                    if fragment.get_class() == unreal.load_class(None, "/Script/ModularGameplayData.PawnDataFragment_InputConfig"))
summon_tag = unreal.GameplayTag()
assert summon_tag.import_text('(TagName="InputTag.ShinjukuShowdown.Mahoraga.Summon")')
summon_action = next(action for config in input_config.get_editor_property("InputConfig")
                     if (action := config.find_native_input_action_for_tag(summon_tag, False)) is not None)
attack_tag = unreal.GameplayTag()
assert attack_tag.import_text('(TagName="InputTag.ShinjukuShowdown.Mahoraga.Attack")')
attack_action = next(action for config in input_config.get_editor_property("InputConfig")
                     if (action := config.find_native_input_action_for_tag(attack_tag, False)) is not None)
attribute = unreal.GameplayAttribute()
assert attribute.import_text('(AttributeName="Health",Attribute=/Script/YanGameAbility.YanHealthSet:Health,AttributeOwner="/Script/CoreUObject.Class\'/Script/YanGameAbility.YanHealthSet\'")')
ability_library = unreal.get_default_object(unreal.load_class(None, "/Script/GameplayAbilities.AbilitySystemBlueprintLibrary"))


def health(actor):
    value, found = ability_library.call_method("GetFloatAttribute", args=(actor, attribute))
    assert found
    return value

summon = host.get_editor_property("Mahoraga")
assert summon is not None and player.get_controlled_pawn() == summon
combo = summon.get_editor_property("Combo")
subsystem = unreal.get_default_object(unreal.load_class(None, "/Script/Engine.SubsystemBlueprintLibrary")).call_method(
    "GetLocalPlayerSubSystemFromPlayerController", args=(player, unreal.EnhancedInputLocalPlayerSubsystem.static_class()))

transform = unreal.Transform(location=summon.get_actor_location() + summon.get_actor_forward_vector() * 140,
                             rotation=summon.get_actor_rotation())
spawn_library = unreal.get_default_object(unreal.GameplayStatics.static_class())
seed = spawn_library.call_method("BeginDeferredActorSpawnFromClass", args=(world, unreal.YanPlayerBotController.static_class(), transform,
    unreal.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN, None, unreal.SpawnActorScaleMethod.MULTIPLY_WITH_ROOT))
spawn_library.call_method("FinishSpawningActor", args=(seed, transform, unreal.SpawnActorScaleMethod.MULTIPLY_WITH_ROOT))
dummy = unreal.GameplayStatics.get_game_mode(world).spawn_default_pawn_at_transform(seed, transform)
seed.possess(dummy)
dummy.set_actor_tick_enabled(False)
state = {"start": time.monotonic(), "modes": [], "input_count": 0, "checks": {},
         "original_health": health(host.get_editor_property("OriginalPawn"))}
combo.stop_combo()
subsystem.inject_input_vector_for_action(attack_action, unreal.Vector(1, 0, 0), [], [])


def tick(delta_seconds):
    try:
        elapsed = time.monotonic() - state["start"]
        mode = str(combo.get_current_mode())
        if mode != "None" and mode not in state["modes"]:
            state["modes"].append(mode)
        if elapsed < 1.2:
            if elapsed > 0.18 * (state["input_count"] + 1):
                combo.submit_input(combo.get_editor_property("AttackInputTag"))
                state["input_count"] += 1
            return
        if "combo" not in state["checks"]:
            state["checks"]["combo"] = all(name in state["modes"] for name in ["Strike1", "Strike2", "Strike3"])
            state["dummy_health"] = health(dummy) if dummy else None
            state["checks"]["damage"] = state["dummy_health"] is not None and state["dummy_health"] < 100
            state["checks"]["original_health_unchanged"] = health(host.get_editor_property("OriginalPawn")) == state["original_health"]
            combo.stop_combo()
            subsystem.inject_input_vector_for_action(summon_action, unreal.Vector(1, 0, 0), [], [])
            return
        if elapsed < 1.5:
            return
        if "hidden" not in state["checks"]:
            state["checks"]["hidden"] = summon.get_editor_property("hidden") and not summon.get_actor_enable_collision()
            state["checks"]["returned"] = player.get_controlled_pawn() == host.get_editor_property("OriginalPawn")
            state["checks"]["combo_stopped"] = not combo.is_combo_active()
            subsystem.inject_input_vector_for_action(summon_action, unreal.Vector(1, 0, 0), [], [])
            return
        if elapsed < 1.8:
            return
        state["checks"]["visible_again"] = not summon.get_editor_property("hidden") and summon.get_actor_enable_collision()
        state["checks"]["autonomous_controller"] = summon.get_controller().get_class().get_name() == "MahoragaController"
        state["result"] = "PASS" if all(state["checks"].values()) else "FAIL"
        finish()
    except Exception as error:
        state["error"] = str(error)
        state["result"] = "ERROR"
        finish()


def finish():
    unreal.unregister_slate_post_tick_callback(state["handle"])
    dummy.destroy_actor()
    seed.destroy_actor()
    result = {key: value for key, value in state.items() if key != "handle"}
    output = os.path.join(unreal.Paths.project_saved_dir(), "Mahoraga", "standalone-smoke.json")
    os.makedirs(os.path.dirname(output), exist_ok=True)
    with open(output, "w", encoding="utf-8") as stream:
        json.dump(result, stream, ensure_ascii=False, indent=2)
    print("MAHORAGA_SMOKE", json.dumps(result, ensure_ascii=False))


state["handle"] = unreal.register_slate_post_tick_callback(tick)
unreal._mahoraga_smoke_state = state
print("MAHORAGA_SMOKE_STARTED")
