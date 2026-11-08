"""在同进程 Listen Server + 客户端 PIE 中验证远端操作；本体需有基础移动输入。"""
import json
import os
import time
import re
import unreal

worlds = unreal.EditorLevelLibrary.get_pie_worlds(True)
server_world = next(world for world in worlds if unreal.GameplayStatics.get_game_mode(world) is not None)
client_world = next(world for world in worlds if unreal.GameplayStatics.get_game_mode(world) is None)
client_player = unreal.GameplayStatics.get_player_controller(client_world, 0)
server_player = next(player for player in unreal.GameplayStatics.get_all_actors_of_class(server_world, unreal.PlayerController)
                     if not player.is_local_controller())
client_host = client_player.get_component_by_class(unreal.MahoragaSummonComponent)
server_host = server_player.get_component_by_class(unreal.MahoragaSummonComponent)
assert client_host is not None and server_host is not None
data = client_host.get_editor_property("MahoragaPawnData")
input_config = next(fragment for fragment in data.get_editor_property("fragments")
                    if fragment.get_class() == unreal.load_class(None, "/Script/ModularGameplayData.PawnDataFragment_InputConfig"))
command_actions = {}
for name in ["Summon", "Control"]:
    tag = unreal.GameplayTag()
    assert tag.import_text('(TagName="InputTag.ShinjukuShowdown.Mahoraga.' + name + '")')
    command_actions[name] = next(action for config in input_config.get_editor_property("InputConfig")
                                if (action := config.find_native_input_action_for_tag(tag, False)) is not None)
attack_tag = unreal.GameplayTag()
assert attack_tag.import_text('(TagName="InputTag.ShinjukuShowdown.Mahoraga.Attack")')
attack_action = next(action for config in input_config.get_editor_property("InputConfig")
                     if (action := config.find_native_input_action_for_tag(attack_tag, False)) is not None)
subsystem = unreal.get_default_object(unreal.load_class(None, "/Script/Engine.SubsystemBlueprintLibrary")).call_method(
    "GetLocalPlayerSubSystemFromPlayerController", args=(client_player, unreal.EnhancedInputLocalPlayerSubsystem.static_class()))
state = {"stage": "summon", "since": time.monotonic(), "checks": {}, "server_modes": []}
subsystem.inject_input_vector_for_action(command_actions["Summon"], unreal.Vector(1, 0, 0), [], [])


def advance(stage):
    state["stage"] = stage
    state["since"] = time.monotonic()


def ability_from(pawn):
    asc = pawn.get_ability_extension_component().get_modular_ability_system_component()
    paths = re.findall(r"NonReplicatedInstances=\(\"[^']+'([^']+)'", asc.get_editor_property("ActivatableAbilities").export_text())
    assert paths, "ASC 尚无可检查 ActorInfo 的实例"
    return unreal.find_object(None, paths[0])


def tick(delta_seconds):
    try:
        elapsed = time.monotonic() - state["since"]
        client_summon = client_host.get_editor_property("Mahoraga")
        server_summon = server_host.get_editor_property("Mahoraga")
        if state["stage"] == "summon":
            if not client_summon or not server_summon:
                if elapsed > 5:
                    raise RuntimeError("远端召唤或 Actor 引用复制超时")
                return
            state["checks"]["remote_summon_replicated"] = True
            summon_state = server_summon.get_editor_property("PlayerState")
            state["summon_state"] = summon_state.get_path_name()
            summon_asc = server_summon.get_ability_extension_component().get_modular_ability_system_component()
            state["checks"]["asc_owned_by_summon_player_state"] = summon_asc.get_owner() == summon_state
            state["checks"]["no_pawn_asc"] = not server_summon.get_components_by_class(unreal.AbilitySystemComponent)
            subsystem.inject_input_vector_for_action(command_actions["Control"], unreal.Vector(1, 0, 0), [], [])
            advance("control")
        elif state["stage"] == "control" and elapsed > 0.5:
            state["checks"]["server_possession"] = server_player.get_controlled_pawn() == server_summon
            state["checks"]["client_possession"] = client_player.get_controlled_pawn() == client_summon
            state["checks"]["client_camera"] = client_player.get_view_target() == client_summon
            state["checks"]["independent_server_player_state"] = server_summon.get_editor_property("PlayerState") != server_player.get_editor_property("PlayerState")
            state["checks"]["independent_client_player_state"] = client_summon.get_editor_property("PlayerState") != client_player.get_editor_property("PlayerState")
            state["checks"]["stable_summon_player_state"] = server_summon.get_editor_property("PlayerState").get_path_name() == state["summon_state"]
            state["checks"]["summon_state_network_owner"] = server_summon.get_editor_property("PlayerState").get_owner() == server_player
            state["checks"]["server_actor_info_player"] = ability_from(server_summon).get_actor_info().get_editor_property("PlayerController") == server_player
            state["checks"]["client_actor_info_player"] = ability_from(client_summon).get_actor_info().get_editor_property("PlayerController") == client_player
            state["server_origin"] = server_summon.get_actor_location()
            state["client_origin"] = client_summon.get_actor_location()
            advance("move")
        elif state["stage"] == "move":
            if elapsed < 0.8:
                subsystem.inject_input_vector_for_action(unreal.load_asset("/YanGameCore/Input/IA_Move"), unreal.Vector(0, 1, 0), [], [])
                return
            state["server_distance"] = server_summon.get_actor_location().distance(state["server_origin"])
            state["client_distance"] = client_summon.get_actor_location().distance(state["client_origin"])
            state["checks"]["server_movement"] = state["server_distance"] > 20
            state["checks"]["client_movement"] = state["client_distance"] > 20
            subsystem.inject_input_vector_for_action(attack_action, unreal.Vector(1, 0, 0), [], [])
            advance("attack")
        elif state["stage"] == "attack":
            mode = str(server_summon.get_editor_property("Combo").get_current_mode())
            if mode != "None" and mode not in state["server_modes"]:
                state["server_modes"].append(mode)
            if elapsed < 0.6:
                return
            state["checks"]["remote_attack_reached_server"] = bool(state["server_modes"])
            subsystem.inject_input_vector_for_action(command_actions["Summon"], unreal.Vector(1, 0, 0), [], [])
            advance("hide")
        elif state["stage"] == "hide" and elapsed > 0.5:
            state["checks"]["server_returned"] = server_player.get_controlled_pawn() == server_host.get_editor_property("OriginalPawn")
            state["checks"]["client_returned"] = client_player.get_controlled_pawn() == client_host.get_editor_property("OriginalPawn")
            state["checks"]["server_hidden"] = server_summon.get_editor_property("hidden") and not server_summon.get_actor_enable_collision()
            state["checks"]["client_hidden"] = client_summon.get_editor_property("hidden") and not client_summon.get_actor_enable_collision()
            state["checks"]["returned_summon_state_stable"] = server_summon.get_editor_property("PlayerState").get_path_name() == state["summon_state"]
            state["checks"]["server_actor_info_returned"] = ability_from(server_summon).get_actor_info().get_editor_property("PlayerController") is None
            state["checks"]["client_actor_info_returned"] = ability_from(client_summon).get_actor_info().get_editor_property("PlayerController") is None
            state["checks"]["server_ai_locally_controlled"] = ability_from(server_summon).is_locally_controlled()
            state["checks"]["client_ai_not_locally_controlled"] = not ability_from(client_summon).is_locally_controlled()
            subsystem.inject_input_vector_for_action(command_actions["Summon"], unreal.Vector(1, 0, 0), [], [])
            advance("show")
        elif state["stage"] == "show" and elapsed > 0.5:
            state["checks"]["server_visible"] = not server_summon.get_editor_property("hidden")
            state["checks"]["client_visible"] = not client_summon.get_editor_property("hidden")
            state["original_origin"] = client_host.get_editor_property("OriginalPawn").get_actor_location()
            advance("original_move")
        elif state["stage"] == "original_move":
            if elapsed < 0.5:
                subsystem.inject_input_vector_for_action(unreal.load_asset("/YanGameCore/Input/IA_Move"), unreal.Vector(0, 1, 0), [], [])
                return
            state["original_distance"] = client_host.get_editor_property("OriginalPawn").get_actor_location().distance(state["original_origin"])
            state["checks"]["original_input_restored"] = state["original_distance"] > 20
            subsystem.inject_input_vector_for_action(command_actions["Control"], unreal.Vector(1, 0, 0), [], [])
            advance("repeat_control")
        elif state["stage"] == "repeat_control" and elapsed > 0.5:
            state["checks"]["second_possession"] = client_player.get_controlled_pawn() == client_summon
            subsystem.inject_input_vector_for_action(command_actions["Control"], unreal.Vector(1, 0, 0), [], [])
            advance("repeat_return")
        elif state["stage"] == "repeat_return" and elapsed > 0.5:
            state["checks"]["second_return"] = client_player.get_controlled_pawn() == client_host.get_editor_property("OriginalPawn")
            state["original_origin"] = client_host.get_editor_property("OriginalPawn").get_actor_location()
            advance("repeat_original_move")
        elif state["stage"] == "repeat_original_move":
            if elapsed < 0.5:
                subsystem.inject_input_vector_for_action(unreal.load_asset("/YanGameCore/Input/IA_Move"), unreal.Vector(0, 1, 0), [], [])
                return
            state["second_original_distance"] = client_host.get_editor_property("OriginalPawn").get_actor_location().distance(state["original_origin"])
            state["checks"]["second_original_input_restored"] = state["second_original_distance"] > 20
            finish()
    except Exception as error:
        state["error"] = str(error)
        finish()


def finish():
    unreal.unregister_slate_post_tick_callback(state["handle"])
    state["result"] = "PASS" if state["checks"] and all(state["checks"].values()) and "error" not in state else "FAIL"
    result = {key: value for key, value in state.items() if key not in {"handle", "client_origin", "server_origin", "original_origin"}}
    output = os.path.join(unreal.Paths.project_saved_dir(), "Mahoraga", "network-smoke.json")
    with open(output, "w", encoding="utf-8") as stream:
        json.dump(result, stream, ensure_ascii=False, indent=2)
    print("MAHORAGA_NETWORK", json.dumps(result, ensure_ascii=False))


state["handle"] = unreal.register_slate_post_tick_callback(tick)
unreal._mahoraga_network_state = state
print("MAHORAGA_NETWORK_STARTED")
