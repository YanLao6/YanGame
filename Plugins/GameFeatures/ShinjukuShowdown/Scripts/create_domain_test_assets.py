"""在编辑器中创建独立的领域测试资产，不修改已有玩法配置。"""
import unreal

ROOT = '/ShinjukuShowdown/Experiences/ExperienceDefinitions/DomainExpansion'
MAP_ROOT = '/ShinjukuShowdown/Maps/DomainExpansion'
tools = unreal.AssetToolsHelpers.get_asset_tools()
assets = unreal.EditorAssetLibrary
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)


def save(asset):
    assert assets.save_loaded_asset(asset, only_if_is_dirty=False), asset.get_path_name()


def blueprint(path, parent):
    result = unreal.load_asset(path)
    if result is None:
        factory = unreal.BlueprintFactory()
        factory.set_editor_property('ParentClass', parent)
        folder, name = path.rsplit('/', 1)
        result = tools.create_asset(name, folder, unreal.Blueprint, factory)
    assert result
    return result


def data(path, cls):
    result = unreal.load_asset(path)
    if result is None:
        factory = unreal.DataAssetFactory()
        factory.set_editor_property('DataAssetClass', cls)
        folder, name = path.rsplit('/', 1)
        result = tools.create_asset(name, folder, cls, factory)
    assert result
    return result


def finish_bp(bp):
    unreal.BlueprintEditorLibrary.compile_blueprint(bp)
    save(bp)
    return bp.generated_class()


def make_map(role):
    path = MAP_ROOT + '/L_Domain_' + role
    if assets.does_asset_exist(path):
        return path
    assert levels.new_level(path)
    mesh = unreal.load_asset('/Engine/BasicShapes/Cube')
    floor = actors.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(0, 0, -100))
    floor.static_mesh_component.set_static_mesh(mesh)
    floor.set_actor_scale3d(unreal.Vector(60, 60, 2))
    floor.set_actor_label('DomainFloor_' + role)
    for pos, scale in [((0, -3050, 500), (62, 1, 12)), ((0, 3050, 500), (62, 1, 12)),
                       ((-3050, 0, 500), (1, 60, 12)), ((3050, 0, 500), (1, 60, 12))]:
        wall = actors.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(*pos))
        wall.static_mesh_component.set_static_mesh(mesh)
        wall.set_actor_scale3d(unreal.Vector(*scale))
    for index, x in enumerate([-500, 500]):
        entry = actors.spawn_actor_from_class(unreal.DomainEntryPoint, unreal.Vector(x, 0, 130),
                                              unreal.Rotator(pitch=0, yaw=0 if index == 0 else 180, roll=0))
        entry.set_editor_property('ParticipantIndex', index)
        entry.set_actor_label('DomainEntry_' + str(index))
    light = actors.spawn_actor_from_class(unreal.PointLight, unreal.Vector(0, 0, 1800))
    light.light_component.set_editor_property('Intensity', 200000.0)
    light.light_component.set_editor_property('AttenuationRadius', 9000.0)
    light.light_component.set_editor_property('LightColor', unreal.Color(170, 200, 255) if role == 'Gojo' else unreal.Color(255, 180, 160))
    assert levels.save_current_level()
    return path


def make_preparation_effect(role):
    bp = blueprint(ROOT + '/' + role + '/GE_PreDomainExpansion_' + role, unreal.GameplayEffect.static_class())
    cdo = unreal.get_default_object(bp.generated_class())
    cdo.set_editor_property('DurationPolicy', unreal.GameplayEffectDurationType.INFINITE)
    component_class = unreal.load_class(None, '/Script/GameplayAbilities.TargetTagsGameplayEffectComponent')
    components = cdo.get_editor_property('GEComponents')
    component = components[0] if components else unreal.new_object(component_class, outer=cdo, name='PreparationTags')
    inherited = unreal.InheritedTagContainer()
    inherited.import_text('(CombinedTags=(GameplayTags=((TagName="PreDomainExpansion.' + role + '"))),Added=(GameplayTags=((TagName="PreDomainExpansion.' + role + '"))))')
    component.set_editor_property('InheritableGrantedTagsContainer', inherited)
    cdo.set_editor_property('GEComponents', [component])
    return finish_bp(bp)


def make_exterior(role):
    path = MAP_ROOT + '/L_DomainExterior_' + role
    if assets.does_asset_exist(path):
        return path
    assert levels.new_level(path)
    # 外部占位场景只提供视觉标记，不能用测试地板覆盖主地图碰撞。
    mesh = unreal.load_asset('/Engine/BasicShapes/Cylinder')
    marker = actors.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(0, 0, 0))
    marker.static_mesh_component.set_static_mesh(mesh)
    marker.static_mesh_component.set_collision_profile_name('NoCollision')
    marker.static_mesh_component.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
    marker.set_actor_scale3d(unreal.Vector(24, 24, 0.05))
    marker.set_actor_label('DomainExterior_' + role)
    for index, x in enumerate([-500, 500]):
        point = actors.spawn_actor_from_class(unreal.DomainEntryPoint, unreal.Vector(x, 0, 130))
        point.set_editor_property('ParticipantIndex', index)
        point.set_actor_label('DomainReturn_' + str(index))
    assert levels.save_current_level()
    return path


def make_domain_resource():
    attribute = '(AttributeName="Domain",Attribute="/Script/ShinjukuShowdownRuntime.Attribute_JujutsuSorcerer:Domain")'
    bp = blueprint(ROOT + '/GE_InitializeDomain', unreal.GameplayEffect.static_class())
    cdo = unreal.get_default_object(bp.generated_class())
    cdo.set_editor_property('DurationPolicy', unreal.GameplayEffectDurationType.INSTANT)
    modifier = unreal.GameplayModifierInfo()
    modifier.import_text('(Attribute=' + attribute + ',ModifierOp=Override,ModifierMagnitude=(MagnitudeCalculationType=ScalableFloat,ScalableFloatMagnitude=(Value=100.0)))')
    cdo.set_editor_property('Modifiers', [modifier])
    return attribute, finish_bp(bp)


def create():
    dirty_maps = unreal.EditorLoadingAndSavingUtils.get_dirty_map_packages()
    assert not dirty_maps, 'Save existing map edits before creating test maps'
    original_world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world().get_path_name().split('.')[0]
    interior = make_map('Gojo')
    exteriors = {role: make_exterior(role) for role in ['Gojo', 'Sukuna']}
    if original_world.startswith('/') and not original_world.startswith('/Temp'):
        assert levels.load_level(original_world)

    definitions = {}
    for role in ['Gojo', 'Sukuna']:
        definition = data(ROOT + '/' + role + '/DA_LevelInstance_' + role, unreal.LevelInstanceDefinition)
        definition.set_editor_property('ExteriorLevel', unreal.load_asset(exteriors[role]))
        definition.set_editor_property('InteriorLevel', unreal.load_asset(interior) if role == 'Gojo' else None)
        save(definition)
        definitions[role] = definition
    domain_attribute, initialize_effect = make_domain_resource()
    expansion_classes = {}
    for role in ['Gojo', 'Sukuna', 'GojoSukuna']:
        name = 'GA_DomainAdversarial_GojoSukuna' if role == 'GojoSukuna' else 'GA_DomainExpansion_' + role
        parent = unreal.GameplayAbility_DomainAdversarial if role == 'GojoSukuna' else unreal.GameplayAbility_DomainExpansion
        bp = blueprint(ROOT + '/' + role + '/' + name, parent.static_class())
        settings = unreal.get_default_object(bp.generated_class()).get_editor_property('Domain')
        settings.set_editor_property('LevelDefinition', definitions['Gojo' if role == 'GojoSukuna' else role])
        settings.set_editor_property('TargetLevelDefinition', definitions['Sukuna'] if role == 'GojoSukuna' else None)
        attribute = unreal.GameplayAttribute()
        attribute.import_text(domain_attribute)
        settings.set_editor_property('DomainAttribute', attribute)
        settings.set_editor_property('InitializeDomainEffect', initialize_effect)
        unreal.get_default_object(bp.generated_class()).set_editor_property('Domain', settings)
        expansion_classes[role] = finish_bp(bp)

    preparation_classes = {}
    for role in ['Gojo', 'Sukuna']:
        effect = make_preparation_effect(role)
        bp = blueprint(ROOT + '/' + role + '/GA_PreDomainExpansion_' + role, unreal.GameplayAbility_PreDomainExpansion.static_class())
        cdo = unreal.get_default_object(bp.generated_class())
        cdo.set_editor_property('PreparationEffect', effect)
        tag = unreal.GameplayTag()
        tag.import_text('(TagName="PreDomainExpansion.' + role + '")')
        cdo.set_editor_property('HeroTag', tag)
        cdo.set_editor_property('ExpansionAbility', expansion_classes[role])
        preparation_classes[role] = finish_bp(bp)

    manager = blueprint(ROOT + '/BP_DomainExpansionComponent', unreal.DomainExpansionComponent.static_class())
    unreal.get_default_object(manager.generated_class()).set_editor_property('AdversarialAbility', expansion_classes['GojoSukuna'])
    manager_class = finish_bp(manager)

    configure_inputs_and_experiences(expansion_classes, preparation_classes, manager_class)


def configure_inputs_and_experiences(expansion_classes, preparation_classes, manager_class):

    imc = unreal.load_asset(ROOT + '/IMC_DomainExpansion')
    if imc is None:
        imc = tools.create_asset('IMC_DomainExpansion', ROOT, unreal.InputMappingContext, unreal.InputMappingContext_Factory())
    imc.modify()
    imc.unmap_all()
    input_config = data(ROOT + '/InputConfig_DomainExpansion', unreal.ModularInputConfig)
    input_entries = []
    for role, key_name in [('Gojo', 'E'), ('Sukuna', 'Q')]:
        action = unreal.load_asset(ROOT + '/IA_Domain_' + role)
        if action is None:
            action = tools.create_asset('IA_Domain_' + role, ROOT, unreal.InputAction, unreal.InputAction_Factory())
        action.set_editor_property('ValueType', unreal.InputActionValueType.BOOLEAN)
        save(action)
        key = unreal.Key()
        key.set_editor_property('KeyName', key_name)
        imc.map_key(action, key)
        entry = unreal.ModularInputConfigAction()
        entry.import_text('(InputAction="' + action.get_path_name() + '",InputTag=(TagName="InputTag.ShinjukuShowdown.Domain.' + role + '"))')
        input_entries.append(entry)
    input_config.set_editor_property('AbilityInputActions', input_entries)
    save(input_config)
    save(imc)

    team_bp = blueprint(ROOT + '/BP_DomainTestTeams', unreal.load_class(None, '/Script/YanGameplay.YanTeamCreationComponent'))
    unreal.get_default_object(team_bp.generated_class()).set_editor_property('TeamsToCreate', {
        0: unreal.load_asset('/YanGameCore/System/Teams/TeamDA_Red'),
        1: unreal.load_asset('/YanGameCore/System/Teams/TeamDA_Blue')})
    team_class = finish_bp(team_bp)

    template = unreal.get_default_object(unreal.load_asset('/ShinjukuShowdown/Experiences/ExperienceDefinitions/GojoRed/Experience_GojoRed').generated_class())
    template_actions = template.get_editor_property('Actions')
    ability_template = template_actions[1].get_editor_property('AbilitiesList')[0]
    mapping_template = template_actions[3].get_editor_property('InputMappings')[0]
    core = unreal.load_asset('/YanGameCore/Experiences/ActionSets/ActionSet_Core')
    component_template = core.get_editor_property('Actions')[0].get_editor_property('ComponentList')[0]
    for role in ['Gojo', 'Sukuna', 'GojoSukuna']:
        ability_set = data(ROOT + '/' + role + '/AbilitySet_Domain_' + role, unreal.ModularAbilitySet)
        grants = []
        for hero in (['Gojo', 'Sukuna'] if role == 'GojoSukuna' else [role]):
            for cls, tag_name in [(preparation_classes[hero], 'InputTag.ShinjukuShowdown.Domain.' + hero), (expansion_classes[hero], '')]:
                grant = unreal.ModularAbilitySet_GameplayAbility()
                grant.import_text('(Ability="' + cls.get_path_name() + '",AbilityLevel=1,InputTag=(TagName="' + tag_name + '"))')
                grants.append(grant)
        ability_set.set_editor_property('GrantedGameplayAbilities', grants)
        attribute_grant = unreal.ModularAbilitySet_AttributeSet()
        attribute_grant.import_text('(AttributeSet="/Script/ShinjukuShowdownRuntime.Attribute_JujutsuSorcerer")')
        ability_set.set_editor_property('GrantedAttributes', [attribute_grant])
        save(ability_set)
        exp = blueprint(ROOT + '/' + role + '/Experience_Domain_' + role, unreal.ModularExperienceDefinition.static_class())
        cdo = unreal.get_default_object(exp.generated_class())
        cdo.set_editor_property('GameFeaturesToEnable', ['ShinjukuShowdown'])
        cdo.set_editor_property('DefaultPawnData', unreal.load_asset('/ShinjukuShowdown/Heros/PawnData/PawnData_' + ('Sukuna' if role == 'Sukuna' else 'Gojo')))
        cdo.set_editor_property('ActionSets', template.get_editor_property('ActionSets'))
        actions = []
        add_components = unreal.new_object(unreal.load_class(None, '/Script/GameFeatures.GameFeatureAction_AddComponents'), outer=cdo)
        component = component_template.copy()
        component.import_text('(ActorClass="/Script/YanGameplay.YanGameState",ComponentClass="' + manager_class.get_path_name() + '",bClientComponent=False,bServerComponent=True,AdditionFlags=0)')
        team_component = component_template.copy()
        team_component.import_text('(ActorClass="/Script/YanGameplay.YanGameState",ComponentClass="' + team_class.get_path_name() + '",bClientComponent=True,bServerComponent=True,AdditionFlags=0)')
        add_components.set_editor_property('ComponentList', [component, team_component])
        actions.append(add_components)
        add_abilities = unreal.new_object(template_actions[1].get_class(), outer=cdo)
        player_entry = ability_template.copy()
        player_entry.import_text('(ActorClass="/Script/YanGameplay.YanPlayerState",GrantedAbilities=,GrantedAttributes=,GrantedEffects=,GrantedAbilitySets=("' + ability_set.get_path_name() + '"))')
        state_entry = ability_template.copy()
        state_entry.import_text('(ActorClass="/Script/YanGameplay.YanGameState",GrantedAbilities=((AbilityType="' + expansion_classes['GojoSukuna'].get_path_name() + '")),GrantedAttributes=,GrantedEffects=,GrantedAbilitySets=)')
        add_abilities.set_editor_property('AbilitiesList', [player_entry, state_entry])
        actions.append(add_abilities)
        binding = unreal.new_object(template_actions[2].get_class(), outer=cdo)
        binding.set_editor_property('InputConfigs', [input_config])
        actions.append(binding)
        mapping = unreal.new_object(template_actions[3].get_class(), outer=cdo)
        mapping_entry = mapping_template.copy()
        mapping_entry.import_text('(InputMapping="' + imc.get_path_name() + '",Priority=20,bRegisterWithSettings=False)')
        mapping.set_editor_property('InputMappings', [mapping_entry])
        actions.append(mapping)
        cdo.set_editor_property('Actions', actions)
        finish_bp(exp)
        print('CREATED', exp.get_path_name())


if not globals().get('DOMAIN_SKIP_CREATE', False):
    create()
