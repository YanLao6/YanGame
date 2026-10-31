"""重新加载后检查领域测试资产引用；不启动 PIE。"""
import unreal
import json

root = '/ShinjukuShowdown/Experiences/ExperienceDefinitions/DomainExpansion'
paths = unreal.EditorAssetLibrary.list_assets(root, recursive=True, include_folder=False)
packages = []
for path in paths:
    asset = unreal.load_asset(path)
    assert asset
    packages.append(asset.get_outermost())
result = unreal.EditorLoadingAndSavingUtils.reload_packages(packages, unreal.ReloadPackagesInteractionMode.ASSUME_POSITIVE)
assert result[0], str(result)
report = {'reload': True, 'assets': len(paths), 'experiences': [], 'maps': []}

for role in ['Gojo', 'Sukuna', 'GojoSukuna']:
    path = root + '/' + role + '/Experience_Domain_' + role
    cdo = unreal.get_default_object(unreal.load_asset(path).generated_class())
    actions = cdo.get_editor_property('Actions')
    assert len(actions) == 4, path
    components = actions[0].get_editor_property('ComponentList')
    assert len(components) == 2 and 'BP_DomainExpansionComponent_C' in components[0].export_text()
    assert 'BP_DomainTestTeams_C' in components[1].export_text()
    entries = actions[1].get_editor_property('AbilitiesList')
    assert len(entries) == 2
    assert 'YanGameState' in entries[1].export_text() and 'GA_DomainAdversarial_GojoSukuna_C' in entries[1].export_text()
    assert len(actions[2].get_editor_property('InputConfigs')) == 1
    assert len(actions[3].get_editor_property('InputMappings')) == 1
    ability_set = unreal.load_asset(root + '/' + role + '/AbilitySet_Domain_' + role)
    grants = ability_set.get_editor_property('GrantedGameplayAbilities')
    assert len(grants) == (4 if role == 'GojoSukuna' else 2)
    name = 'GA_DomainAdversarial_GojoSukuna' if role == 'GojoSukuna' else 'GA_DomainExpansion_' + role
    ability = unreal.get_default_object(unreal.load_asset(root + '/' + role + '/' + name).generated_class())
    settings = ability.get_editor_property('Domain')
    definition = settings.get_editor_property('LevelDefinition')
    expected_role = 'Gojo' if role == 'GojoSukuna' else role
    assert definition.get_name() == 'DA_LevelInstance_' + expected_role
    assert 'L_DomainExterior_' + expected_role in definition.get_editor_property('ExteriorLevel').get_path_name()
    interior = definition.get_editor_property('InteriorLevel')
    assert (interior is None) if role == 'Sukuna' else ('L_Domain_Gojo' in interior.get_path_name())
    target_definition = settings.get_editor_property('TargetLevelDefinition')
    assert (target_definition is not None and target_definition.get_name() == 'DA_LevelInstance_Sukuna') if role == 'GojoSukuna' else target_definition is None
    attribute_text = settings.get_editor_property('DomainAttribute').export_text()
    assert 'AttributeName="Domain"' in attribute_text
    assert '/Script/ShinjukuShowdownRuntime.Attribute_JujutsuSorcerer:Domain' in attribute_text
    effect = unreal.get_default_object(settings.get_editor_property('InitializeDomainEffect'))
    assert effect.get_editor_property('DurationPolicy') == unreal.GameplayEffectDurationType.INSTANT
    modifiers = effect.get_editor_property('Modifiers')
    assert len(modifiers) == 1
    assert modifiers[0].get_editor_property('ModifierOp') == unreal.GameplayModOp.OVERRIDE
    modifier_attribute = modifiers[0].get_editor_property('Attribute').export_text()
    assert 'AttributeName="Domain"' in modifier_attribute
    assert '/Script/ShinjukuShowdownRuntime.Attribute_JujutsuSorcerer:Domain' in modifier_attribute
    assert modifiers[0].get_editor_property('ModifierMagnitude').get_editor_property('ScalableFloatMagnitude').get_editor_property('Value') == 100.0
    attribute_grants = ability_set.get_editor_property('GrantedAttributes')
    assert len(attribute_grants) == 1 and 'Attribute_JujutsuSorcerer' in attribute_grants[0].export_text()
    report['experiences'].append({'path': path, 'grants': len(grants), 'settings': settings.export_text()})

for name in ['L_Domain_Gojo', 'L_DomainExterior_Gojo', 'L_DomainExterior_Sukuna']:
    map_path = '/ShinjukuShowdown/Maps/DomainExpansion/' + name
    world = unreal.load_asset(map_path)
    points = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.DomainEntryPoint)
    assert sorted(p.get_editor_property('ParticipantIndex') for p in points) == [0, 1], map_path
    if 'Exterior' in name:
        meshes = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.StaticMeshActor)
        assert all(m.static_mesh_component.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION for m in meshes)
    report['maps'].append({'path': map_path, 'entries': 2})

for role in ['Gojo', 'Sukuna']:
    cdo = unreal.get_default_object(unreal.load_asset(root + '/' + role + '/GE_PreDomainExpansion_' + role).generated_class())
    components = cdo.get_editor_property('GEComponents')
    assert len(components) == 1
    assert 'PreDomainExpansion.' + role in components[0].get_editor_property('InheritableGrantedTagsContainer').export_text()
    pre = unreal.get_default_object(unreal.load_asset(root + '/' + role + '/GA_PreDomainExpansion_' + role).generated_class())
    for prop in ['PreparationEffect', 'ExpansionAbility', 'CameraMotion', 'PreparationVFX', 'PreparationSound']:
        assert pre.get_editor_property(prop), (role, prop)

mapping = unreal.load_asset(root + '/IMC_DomainExpansion')
assert len(mapping.get_editor_property('DefaultKeyMappings').get_editor_property('Mappings')) == 2
inputs = unreal.load_asset(root + '/InputConfig_DomainExpansion').get_editor_property('AbilityInputActions')
assert len(inputs) == 2
for item in inputs:
    assert 'InputTag.ShinjukuShowdown.Domain.' in item.export_text()
with open(unreal.Paths.project_saved_dir() + 'DomainAssetVerification.json', 'w', encoding='utf-8') as output:
    json.dump(report, output, ensure_ascii=False, indent=2)
print('DOMAIN_ASSETS_VERIFIED', len(paths))
