# Parts factory

Cuts a rigged character into hero-creator pieces, fits them to the base body, stress-tests
them and builds a review page. Dev-side only: Blender 5.x headless plus plain Python (Pillow).
It never touches the Unreal editor.

```
tools\partsfactory\partsfactory run <character.fbx|glb|gltf> --config tools\partsfactory\slots.json
```

Useful options: `--grip-anim Idle.glb` (take weapon/shield grip bones from an animation's first
frame; Paragon holds weapons in the idle, not in the bind pose), `--name greystone`, `--work <dir>` (default `.\partsfactory-work\<name>`),
`--review <dir>` (default next to the work dir), `--material-names materials.json`,
`--src-height 1.8` (if the file has no sensible units), `--stages refit check` (rerun part of it).
Environment: `PF_BLENDER` (blender.exe), `PF_BASE` (base body FBX).

Greystone takes about 80 s end to end.

## Stages

| stage | script | what it does |
|---|---|---|
| ingest | `ingest.py` | imports source + base body, rest pose, metres, faces -Y, feet on floor; maps bones to canonical MetaHuman/UE5 names (`bonemaps.json`: metahuman, ue4/Paragon, accurig, mixamo, meshy) |
| cut | `cut.py` | splits the source into islands, assigns each to a slot by the ordered rules in `slots.json` (material regex, body region, bones, side, front/back, size, height) |
| refit | `refit.py` | conforms each piece to the base body per bone (torso as one block); sizes the head region to the base head and grows hair/helmets to cover the base skull; drops a "head" that is not a whole head (closure test); weights: `source` (own), `base` (copied from the body) or `blend` (body weights near the skin, own weights further out, smoothed); tightens gloves/boots; pushes out clipping at rest and again for every stress pose (skinned: per vertex; rigid: one shift on the socket); rigid pieces get re-origined on their socket bone |
| check | `check.py` | hides the base head when a head piece replaces it; 7 stress poses (`poses.json`: rest, T, arms up, crouch, punch, kick, twist); measures stretch, poke-through, sink and gaps; Workbench contact sheets (assembled, close-ups, one per piece) |
| export | `export.py` | candidate FBX per piece + `export/manifest.json` (slot, kind, socket, tint channels, check results, status "pending") |

## Base body

`Rigged_M_med_nrw_combined.fbx` from the Fab pack "Male Base Mesh - Rigged metahuman UE5"
(MetaHuman body bone names, 351 bones). Skinned pieces are exported with that full skeleton
(armature named `Armature`); rigid pieces are static meshes with their origin at the socket bone head.
Every piece carries a `TintMask` vertex colour: R/G/B = its 1st/2nd/3rd material by area.

## Approval (always a person)

Open `review/<name>/index.html`, look at every sheet, choose approve/reject per piece, press
"Make decisions.json", save the text, then:

```
python tools\partsfactory\partsfactory.py approve --work <work dir> --decisions decisions.json
```

Only approved pieces are copied to `export/approved/` with their own manifest. Green on the
page means "no automatic flag", not "good".

## Getting characters out of Unreal

`unreal/export_skeletal_gltf.py` exports skeletal meshes, a `materials.json` (glTF Material_N ->
UE slot + base-colour texture) and the base-colour textures, read-only, with the
UnrealEditor-Cmd pythonscript commandlet (FBX export crashes headless, so glTF):

```
UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript "-script=C:/.../export_skeletal_gltf.py <out root> greystone=/Game/.../Greystone" -nullrhi -unattended -nosplash
```

**Never run it while the Unreal editor has the same project open.** The commandlet loads the
whole project; on CitySample the two together ran Windows out of memory and both crashed
(2026-12-05). Use forward slashes in the script path. Texture export through the commandlet is
written but not yet tested.

## Known limits (Greystone, second pass)

- Chest: still 150-200 body vertices come through (~37 mm) in T-pose, arms-up, crouch and twist; part of that count is the arm passing through the armholes, which is not real clipping.
- Legs: fine standing; crouch and kick (thigh horizontal) still pinch at the hip (stretch up to 15x on a few edges, ~600 pokes in crouch).
- Coat (loincloth flaps) keeps its own weights; blend weights made it worse (47x stretch).
- Belt is now skinned (blend); it no longer sinks, but stretches 8x on a few edges in deep poses.
- Rigid knee and shoulder guards still sink 4-8% in crouch/punch after the push-out shift.
- The head swap needs the base head hidden (manifest field `replaces_base_head`); the back of the neck shows a thin seam.
- LODs are not made yet; importing the FBX files into Unreal is untested.
