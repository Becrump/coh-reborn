import unreal
from common import *  # noqa
g = el.load_asset("/Game/PCGTest/PCG/PCG_PCGT_Probe") or tools.create_asset("PCG_PCGT_Probe", "/Game/PCGTest/PCG", unreal.PCGGraph, unreal.PCGGraphFactory())
for c in ("PCGGetSplineSettings", "PCGCreateSurfaceFromSplineSettings", "PCGSurfaceSamplerSettings", "PCGSplineSamplerSettings",
          "PCGDistanceSettings", "PCGAttributeFilteringRangeSettings", "PCGSelfPruningSettings", "PCGTransformPointsSettings",
          "PCGDifferenceSettings", "PCGSpawnActorSettings", "PCGStaticMeshSpawnerSettings", "PCGMatchAndSetAttributesSettings",
          "PCGMetadataRotatorSettings", "PCGAttributeCastSettings", "PCGMergeSettings", "PCGPointExtentsModifierSettings", "PCGBoundsModifierSettings"):
    cls = getattr(unreal, c, None)
    if not cls:
        print(c, "MISSING"); continue
    n, s = g.add_node_of_type(cls)
    ins = [p.get_editor_property("properties").get_editor_property("label") for p in n.get_editor_property("input_pins")]
    outs = [p.get_editor_property("properties").get_editor_property("label") for p in n.get_editor_property("output_pins")]
    print(c, "IN", [str(x) for x in ins], "OUT", [str(x) for x in outs])
s = unreal.PCGSurfaceSamplerSettings(); print([p for p in dir(s) if not p.startswith("_") and "_" in p and p.islower()][:80])
s = unreal.PCGDistanceSettings(); print([p for p in dir(s) if p.islower() and not p.startswith("_")][-40:])
s = unreal.PCGTransformPointsSettings(); print([p for p in dir(s) if p.islower() and not p.startswith("_")][-40:])
for p in ("/Game/AtlasReborn/Materials/M_Reborn_Asphalt", "/Game/AtlasReborn/Materials/M_Reborn_Sidewalk"):
    print(p, el.does_asset_exist(p))
print([a for a in unreal.AssetRegistryHelpers.get_asset_registry().get_assets_by_path("/Game/AtlasReborn", True) if "M_Reborn" in str(a.asset_name)][:20])
