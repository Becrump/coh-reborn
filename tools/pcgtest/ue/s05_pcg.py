"""Step 5: the PCG graphs and their volumes; starts generation (on demand, partitioned 256 m).

PCG_PCGT_Buildings  one Create Points node per City Sample packed building (the tower and, for
                    two-part buildings, its ground-floor pack at the same transform), each feeding
                    Spawn Actor with "Collapse Actors": the packed building's mesh components become
                    instances in the partition actor's ISMs (no building actors at all)
PCG_PCGT_Plants     Nanite trees (Acer) and shrubs (Abelia) -> Static Mesh Spawner (ISM)
PCG_PCGT_Lamps      street lights (PBG SM_Streetlight, no lights, no shadows) -> Static Mesh Spawner
Every branch runs a Difference against actors tagged "Placeholder", so nothing spawns on the
two placeholder spots. Points come from the offline plan (plan_city.py) in world space; each
partition cell keeps the points inside it (cull outside volume).
PCGTEST_ONLY=buildings|plants|lamps limits it; PCGTEST_LIMIT=n keeps the first n points per node."""
import math
import os
import unreal
from common import *  # noqa

require_map()
P = plan()
ONLY = os.environ.get("PCGTEST_ONLY", "")
LIMIT = int(os.environ.get("PCGTEST_LIMIT", "0") or 0)
GDIR = ROOT + "/PCG"
LAMP_MESH = "/Game/ProceduralBuildingGenerator/Meshes/Slum/SM_Streetlight"


def new_graph(name):
    path = GDIR + "/" + name
    g = el.load_asset(path)
    if g:
        for n in list(g.nodes):
            g.remove_node(n)
    else:
        g = tools.create_asset(name, GDIR, unreal.PCGGraph, unreal.PCGGraphFactory())
    return g


def node(g, cls, x, y, **props):
    n, s = g.add_node_of_type(cls)
    n.set_node_position(x, y)
    for k, v in props.items():
        s.set_editor_property(k, v)
    return n, s


def edge(g, a, apin, b, bpin):
    assert g.add_edge(a, apin, b, bpin), (a, apin, b, bpin)


def placeholder_data(g, x, y):
    n, s = node(g, unreal.PCGDataFromActorSettings, x, y, mode=unreal.PCGGetDataFromActorMode.GET_SINGLE_POINT)
    sel = s.get_editor_property("actor_selector")
    sel.set_editor_property("actor_filter", unreal.PCGActorFilter.ALL_WORLD_ACTORS)
    sel.set_editor_property("actor_selection", unreal.PCGActorSelection.BY_TAG)
    sel.set_editor_property("actor_selection_tag", "Placeholder")
    sel.set_editor_property("select_multiple", True)
    sel.set_editor_property("must_overlap_self", False)
    s.set_editor_property("actor_selector", sel)
    return n


def points_node(g, x, y, pts, excl):
    """Create Points (world space) -> Difference(Placeholder)"""
    plist = []
    for p in pts[:LIMIT or None]:
        pt = unreal.PCGPoint()
        s = p.get("s", 1.0)
        pt.set_editor_property("transform", unreal.Transform(
            unreal.Vector(p["x"] * 100, p["y"] * 100, p["z"] * 100), unreal.Rotator(0, 0, p["yaw"]),
            unreal.Vector(s, s, s)))
        pt.set_editor_property("density", 1.0)
        pt.set_editor_property("bounds_min", unreal.Vector(-50, -50, 0))
        pt.set_editor_property("bounds_max", unreal.Vector(50, 50, 100))
        plist.append(pt)
    n, st = node(g, unreal.PCGCreatePointsSettings, x, y, coordinate_space=unreal.PCGCoordinateSpace.WORLD,
                 cull_points_outside_volume=True)
    st.set_editor_property("points_to_create", plist)
    d, ds = node(g, unreal.PCGDifferenceSettings, x + 300, y)
    edge(g, n, "Out", d, "Source")
    edge(g, excl, "Out", d, "Differences")
    return d, len(plist)


def volume(label, g):
    for a in actors.get_all_level_actors():
        if a.get_actor_label() == label:
            c = a.get_component_by_class(unreal.PCGComponent)
            if c:
                c.cleanup(True)
            actors.destroy_actor(a)
    el.save_loaded_asset(g)
    x0, y0, x1, y1 = P["bounds"]
    v = spawn(unreal.PCGVolume, (x0 + x1) / 2, (y0 + y1) / 2, 0, label=label, folder="PCGTest/Generators")
    v.set_actor_scale3d(unreal.Vector((x1 - x0) * 100 / 190, (y1 - y0) * 100 / 190, 3000))
    comp = v.get_component_by_class(unreal.PCGComponent)
    comp.set_graph(g)
    comp.set_editor_property("is_component_partitioned", True)
    comp.set_editor_property("generation_trigger", unreal.PCGComponentGenerationTrigger.GENERATE_ON_DEMAND)
    return comp


def buildings():
    g = new_graph("PCG_PCGT_Buildings")
    excl = placeholder_data(g, -400, 0)
    groups = {}
    for b in P["buildings"]:
        groups.setdefault(b["tpl"], []).append(b)
        if b["ground_tpl"]:
            groups.setdefault(b["ground_tpl"], []).append(b)
    y, total = 0, 0
    for tpl, pts in sorted(groups.items()):
        cls = el.load_blueprint_class(tpl.rsplit(".", 1)[0])
        if not cls:
            print("missing class", tpl)
            continue
        d, n = points_node(g, 0, y, pts, excl)
        sp, ss = node(g, unreal.PCGSpawnActorSettings, 700, y, template_actor_class=cls,
                      option=unreal.PCGSpawnActorOption.COLLAPSE_ACTORS)
        edge(g, d, "Out", sp, "In")
        total += n
        y += 250
    print("building graph: %d templates, %d points" % (len(groups), total))
    return volume("PCGT_Buildings", g)


def mesh_spawner(g, x, y, src, mesh_path, shadow, cull_cm):
    sm, sms = node(g, unreal.PCGStaticMeshSpawnerSettings, x, y)
    e = unreal.PCGMeshSelectorWeightedEntry()
    d = e.get_editor_property("descriptor")
    d.set_editor_property("static_mesh", el.load_asset(mesh_path.split(".")[0]))
    d.set_editor_property("cast_shadow", shadow)
    if cull_cm:
        d.set_editor_property("instance_end_cull_distance", cull_cm)
    e.set_editor_property("descriptor", d)
    e.set_editor_property("weight", 1)
    sms.set_editor_property("mesh_selector_type", unreal.PCGMeshSelectorWeighted)
    sms.get_editor_property("mesh_selector_parameters").set_editor_property("mesh_entries", [e])
    edge(g, src, "Out", sm, "In")


def plants():
    g = new_graph("PCG_PCGT_Plants")
    excl = placeholder_data(g, -400, 0)
    y = 0
    for kind, shadow, cull in (("trees", True, 0), ("shrubs", False, 15000)):
        by = {}
        for p in P[kind]:
            by.setdefault(p["mesh"], []).append(p)
        for mesh, pts in sorted(by.items()):
            d, n = points_node(g, 0, y, pts, excl)
            mesh_spawner(g, 700, y, d, mesh, shadow, cull)
            print(kind, mesh.split(".")[-1], n)
            y += 250
    return volume("PCGT_Plants", g)


def lamps():
    g = new_graph("PCG_PCGT_Lamps")
    excl = placeholder_data(g, -400, 0)
    d, n = points_node(g, 0, 0, P["lamps"], excl)
    mesh_spawner(g, 700, 0, d, LAMP_MESH, False, 40000)
    print("lamps", n)
    return volume("PCGT_Lamps", g)


comps = []
if ONLY in ("", "buildings"):
    comps.append(buildings())
if ONLY in ("", "plants"):
    comps.append(plants())
if ONLY in ("", "lamps"):
    comps.append(lamps())
for c in comps:
    c.generate(True)
print("generation started for", len(comps), "volume(s); run s05b_wait_save.py next")
