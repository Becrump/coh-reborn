# Parts factory

Cuts a rigged character into hero-creator pieces, fits them to the base body, stress-tests
them and builds a review page. Dev-side only: Blender 5.x headless plus plain Python (Pillow).
It never touches the Unreal editor.

```
tools\partsfactory\partsfactory run <character.fbx|glb|gltf> --config tools\partsfactory\slots.json
```

Useful options: `--name greystone`, `--work <dir>` (default `.\partsfactory-work\<name>`),
`--review <dir>` (default next to the work dir), `--material-names materials.json`,
`--src-height 1.8` (if the file has no sensible units), `--stages refit check` (rerun part of it).
Environment: `PF_BLENDER` (blender.exe), `PF_BASE` (base body FBX).

Greystone takes about 80 s end to end.

## Stages

| stage | script | what it does |
|---|---|---|
| ingest | `ingest.py` | imports source + base body, rest pose, metres, faces -Y, feet on floor; maps bones to canonical MetaHuman/UE5 names (`bonemaps.json`: metahuman, ue4/Paragon, accurig, mixamo, meshy) |
| cut | `cut.py` | splits the source into islands, assigns each to a slot by the ordered rules in `slots.json` (material regex, body region, bones, side, front/back, size, height) |
| refit | `refit.py` | conforms each piece to the base body per bone (torso as one block), moves weights to base bone names (or copies them from the body), tightens gloves/boots, pushes out clipping; rigid pieces get re-origined on their socket bone |
| check | `check.py` | 7 stress poses (`poses.json`: rest, T, arms up, crouch, punch, kick, twist); measures stretch, poke-through, sink and gaps; Workbench contact sheets (assembled, close-ups, one per piece) |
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

`unreal/export_skeletal_gltf.py` exports skeletal meshes from a project with the
UnrealEditor-Cmd pythonscript commandlet, read-only (see notes in the file: FBX export crashes
headless, so glTF; materials need a `materials.json` name map; no textures).

## Known limits (first test, Greystone)

- Chest and legs still poke through the body in twist/arms-up/crouch (up to ~90 mm) and stretch at the hip in kick.
- Rigid belt sinks into the body in crouch; rigid knee/shoulder pieces partly sink in deep poses.
- Greystone's "head" is only face skin + neck strip + ears (his helmet/hair cover the rest); ~39% of it sits inside the base face, so it is not a usable head swap yet and the bald base skull shows above the hair.
- Source weights beat copied base weights on Greystone; `weights: "base"` is used only for gloves and boots.
- LODs are not made yet; Unreal import of the FBX files is untested.
