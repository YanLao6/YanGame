"""在编辑器内创建魔虚罗配置；仅保存本功能资产与 Sukuna 的 PawnData。"""
import unreal

ROOT = "/ShinjukuShowdown/Mahoraga"
LIB = unreal.EditorAssetLibrary
TOOLS = unreal.AssetToolsHelpers.get_asset_tools()
CHANGED = []


def asset(path, cls, factory):
    result = LIB.load_asset(path) if LIB.does_asset_exist(path) else None
    if result is None:
        folder, name = path.rsplit("/", 1)
        result = TOOLS.create_asset(name, folder, cls, factory)
    assert result, path
    result.modify()
    if result not in CHANGED:
        CHANGED.append(result)
    return result


def blueprint(path, parent):
    factory = unreal.BlueprintFactory()
    factory.set_editor_property("parent_class", parent)
    return asset(path, unreal.Blueprint, factory)


def cdo(bp):
    return unreal.get_default_object(bp.generated_class())


def imported(cls, text):
    value = cls()
    assert value.import_text(text), text
    return value


def key(name):
    result = unreal.Key()
    result.set_editor_property("KeyName", name)
    return result


def input_action(name):
    obj = asset(ROOT + "/Input/" + name, unreal.InputAction, unreal.InputAction_Factory())
    obj.set_editor_property("value_type", unreal.InputActionValueType.BOOLEAN)
    return obj


def mapping(name, entries):
    obj = asset(ROOT + "/Input/" + name, unreal.InputMappingContext, unreal.InputMappingContext_Factory())
    obj.unmap_all()
    for action, button in entries:
        obj.map_key(action, key(button))
    return obj


summon_action = input_action("IA_MahoragaSummon")
control_action = input_action("IA_MahoragaControl")
attack_action = input_action("IA_MahoragaAttack")
commands = mapping("IMC_MahoragaCommands", [(summon_action, "Q"), (control_action, "E")])
combat = mapping("IMC_MahoragaCombat", [(attack_action, "LeftMouseButton")])
factory = unreal.DataAssetFactory()
factory.set_editor_property("data_asset_class", unreal.ModularInputConfig)
combat_input = asset(ROOT + "/Input/InputConfig_MahoragaCombat", unreal.ModularInputConfig, factory)
combat_input.set_editor_property("NativeInputActions", [imported(unreal.ModularInputConfigAction,
    '(InputAction="/Script/EnhancedInput.InputAction\'' + attack_action.get_path_name() + '\'",InputTag=(TagName="InputTag.ShinjukuShowdown.Mahoraga.Attack"))')])
command_input = asset(ROOT + "/Input/InputConfig_MahoragaCommands", unreal.ModularInputConfig, factory)
command_input.set_editor_property("NativeInputActions", [imported(unreal.ModularInputConfigAction,
    '(InputAction="/Script/EnhancedInput.InputAction\'' + action.get_path_name() + '\'",InputTag=(TagName="InputTag.ShinjukuShowdown.Mahoraga.' + tag + '"))')
    for action, tag in [(summon_action, "Summon"), (control_action, "Control")]])

movement_path = ROOT + "/Input/IMC_MahoragaMovement"
movement = LIB.load_asset(movement_path) if LIB.does_asset_exist(movement_path) else LIB.duplicate_asset("/YanGameCore/Input/IMC_DefaultPawn", movement_path)
assert movement
movement.modify()
data = movement.get_editor_property("default_key_mappings")
rows = [r for r in data.get_editor_property("mappings") if str(r.get_editor_property("key").get_editor_property("KeyName")) in {"W", "A", "S", "D", "Mouse2D"}]
data.set_editor_property("mappings", rows)
movement.set_editor_property("default_key_mappings", data)
CHANGED.append(movement)

damage_path = ROOT + "/GE_MahoragaDamage"
damage = LIB.load_asset(damage_path) if LIB.does_asset_exist(damage_path) else LIB.duplicate_asset("/YanGameCore/Abilities/Abilities/Mover/GE_MeleeStrike", damage_path)
assert damage
damage.modify()
damage_defaults = cdo(damage)
modifiers = list(damage_defaults.get_editor_property("modifiers"))
assert len(modifiers) == 1
attribute_text = modifiers[0].get_editor_property("attribute").export_text()
modifiers[0] = imported(unreal.GameplayModifierInfo, f"(Attribute={attribute_text},ModifierOp=AddBase,ModifierMagnitude=(MagnitudeCalculationType=ScalableFloat,ScalableFloatMagnitude=(Value=20.0)))")
damage_defaults.set_editor_property("modifiers", modifiers)
CHANGED.append(damage)

transition = blueprint(ROOT + "/GA_MahoragaTransition", unreal.load_class(None, "/Script/Angelscript.GameplayAbility_MahoragaTransition"))
strikes = []
montage_root = "/YanShooterContent/Characters/Heroes/Mannequin/Animations/Actions/"
for index, montage_name in enumerate(["AM_MM_Pistol_Melee", "AM_MM_Rifle_Melee", "AM_MM_Shotgun_Melee"], 1):
    strike = blueprint(ROOT + f"/GA_MahoragaStrike{index}", unreal.load_class(None, "/Script/Angelscript.GameplayAbility_MahoragaStrike"))
    defaults = cdo(strike)
    defaults.set_editor_property("DamageEffect", damage.generated_class())
    defaults.set_editor_property("Montage", LIB.load_asset(montage_root + montage_name))
    defaults.set_editor_property("Duration", 0.65 if index < 3 else 0.85)
    defaults.set_editor_property("Range", 180.0 if index < 3 else 220.0)
    unreal.BlueprintEditorLibrary.compile_blueprint(strike)
    strikes.append(strike)

factory = unreal.DataAssetFactory()
factory.set_editor_property("data_asset_class", unreal.ModularPawnData)
pawn_data = asset(ROOT + "/PawnData_Mahoraga", unreal.ModularPawnData, factory)
fragment_class = unreal.load_class(None, "/Script/ModularGameplayData.PawnDataFragment_InputConfig")
fragments = list(pawn_data.get_editor_property("fragments"))
if not any(f.get_class() == fragment_class for f in fragments):
    fragments.append(unreal.new_object(fragment_class, outer=pawn_data, name="MovementInput"))
pawn_data.set_editor_property("fragments", fragments)
input_fragment = next(f for f in fragments if f.get_class() == fragment_class)
input_config = list(input_fragment.get_editor_property("InputConfig"))
if not input_config:
    input_config.append(LIB.load_asset("/YanGameCore/Input/InputConfig_Simple"))
if combat_input not in input_config:
    input_config.append(combat_input)
if command_input not in input_config:
    input_config.append(command_input)
input_fragment.set_editor_property("InputConfig", input_config)
input_fragment.set_editor_property("InputMappings", [imported(unreal.InputMappingContextAndPriority,
    '(InputMapping="/Script/EnhancedInput.InputMappingContext\'' + context.get_path_name() + '\'",Priority=' + str(priority) + ',bRegisterWithSettings=True)')
    for context, priority in [(movement, 0), (combat, 1), (commands, 10)]])

ability_fragment_class = unreal.load_class(None, "/Script/ModularGameplayAbilities.PawnDataFragment_AddAbilities")
if not any(f.get_class() == ability_fragment_class for f in fragments):
    fragments.append(unreal.new_object(ability_fragment_class, outer=pawn_data, name="Abilities"))
abilities = next(f for f in fragments if f.get_class() == ability_fragment_class)
abilities.set_editor_property("GrantedAttributes", [imported(unreal.ModularAttributeSetGrant,
    '(AttributeSetType="/Script/CoreUObject.Class\'/Script/YanGameAbility.' + name + '\'")')
    for name in ["YanHealthSet", "YanBaseCombatSet"]])
pawn_data.set_editor_property("fragments", fragments)

pawn = blueprint(ROOT + "/B_Mahoraga", unreal.load_class(None, "/Script/Angelscript.MahoragaPawn"))
defaults = cdo(pawn)
defaults.set_editor_property("MoverComponentClass", unreal.load_class(None, "/ShinjukuShowdown/Mover/B_MoverComponent.B_MoverComponent_C"))
source = unreal.get_default_object(unreal.load_class(None, "/ShinjukuShowdown/Heros/B_DefaultPawn_Shinju.B_DefaultPawn_Shinju_C"))
source_mesh = source.get_components_by_class(unreal.SkeletalMeshComponent)[0]
source_capsule = source.get_component_by_class(unreal.CapsuleComponent)
defaults.get_component_by_class(unreal.CapsuleComponent).set_capsule_size(source_capsule.get_unscaled_capsule_radius(), source_capsule.get_unscaled_capsule_half_height(), False)
mesh = defaults.get_editor_property("Mesh")
mesh.set_skeletal_mesh_asset(source_mesh.get_editor_property("skeletal_mesh_asset"))
mesh.set_anim_instance_class(source_mesh.get_editor_property("anim_class"))
combo = defaults.get_editor_property("Combo")
attack_tag = imported(unreal.GameplayTag, '(TagName="InputTag.ShinjukuShowdown.Mahoraga.Attack")')
assert str(unreal.GameplayTagLibrary.get_tag_name(attack_tag)) != "None"
modes = {}
for index, strike in enumerate(strikes, 1):
    mode = unreal.ComboMode()
    mode.set_editor_property("ability", strike.generated_class())
    if index < len(strikes):
        rule = unreal.ComboTransition()
        rule.set_editor_property("next_mode", f"Strike{index + 1}")
        rule.set_editor_property("input_tag", attack_tag)
        rule.set_editor_property("ability", transition.generated_class())
        mode.set_editor_property("transitions", [rule])
    modes[f"Strike{index}"] = mode
combo.set_editor_property("ComboModes", modes)
combo.set_editor_property("StartingMode", "Strike1")
combo.set_editor_property("AttackInputTag", attack_tag)
unreal.BlueprintEditorLibrary.compile_blueprint(pawn)
pawn_data.set_editor_property("pawn_class", pawn.generated_class())

host = blueprint(ROOT + "/BPC_MahoragaSummon", unreal.MahoragaSummonComponent)
host_defaults = cdo(host)
host_defaults.set_editor_property("MahoragaPawnData", pawn_data)
host_defaults.set_editor_property("SummonDistance", 250.0)
unreal.BlueprintEditorLibrary.compile_blueprint(host)

sukuna = LIB.load_asset("/ShinjukuShowdown/Heros/PawnData/PawnData_Sukuna")
sukuna.modify()
fragments = list(sukuna.get_editor_property("fragments"))
host_class = host.generated_class().get_path_name()
component_fragment = next((f for f in fragments if f.get_class() == unreal.load_class(None, "/Script/ModularGameplayData.PawnDataFragment_AddComponents")
    and any(entry.get_editor_property("ComponentClass") == host.generated_class() for entry in f.get_editor_property("Components"))), None)
if component_fragment is None:
    component_fragment = unreal.new_object(unreal.load_class(None, "/Script/ModularGameplayData.PawnDataFragment_AddComponents"), outer=sukuna, name="MahoragaSummon")
    fragments.append(component_fragment)
component_fragment.set_editor_property("Scope", unreal.PawnDataFragmentScope.CONTROLLER)
assert unreal.OUUPropertyPathHelpersLibrary.set_property_value_from_string(component_fragment, "Components",
    '((ComponentClass="/Script/Engine.BlueprintGeneratedClass\'' + host_class + '\'",bServerComponent=True,bClientComponent=False))')
all_fragments = [f for group in sukuna.get_editor_property("fragment_sets") for f in group.get_editor_property("fragments")] + fragments
source_input = next((f for f in all_fragments if f.get_class() == unreal.load_class(None, "/Script/ModularGameplayData.PawnDataFragment_InputConfig")), None)
if source_input is None:
    source_input = unreal.new_object(unreal.load_class(None, "/Script/ModularGameplayData.PawnDataFragment_InputConfig"), outer=sukuna, name="SummonCommandInput")
    fragments.append(source_input)
configs = list(source_input.get_editor_property("InputConfig"))
if command_input not in configs:
    configs.append(command_input)
source_input.set_editor_property("InputConfig", configs)
mappings = list(source_input.get_editor_property("InputMappings"))
if not any(entry.get_editor_property("InputMapping") == commands for entry in mappings):
    mappings.append(imported(unreal.InputMappingContextAndPriority,
        '(InputMapping="/Script/EnhancedInput.InputMappingContext\'' + commands.get_path_name() + '\'",Priority=10,bRegisterWithSettings=True)'))
source_input.set_editor_property("InputMappings", mappings)
sukuna.set_editor_property("fragments", fragments)
if source_input.get_outer() != sukuna and source_input.get_outer() not in CHANGED:
    CHANGED.append(source_input.get_outer())
CHANGED.append(sukuna)

for obj in CHANGED:
    assert LIB.save_loaded_asset(obj, only_if_is_dirty=False), obj.get_path_name()
    print("SAVED", obj.get_path_name())
print("MAHORAGA_SETUP_COMPLETE", len(CHANGED))
