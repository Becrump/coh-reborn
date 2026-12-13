# Body-conforming asset fitter (prototype)

First milestone of the canon spec `docs/hero-creator/body-conforming-asset-fitting.md`
(section 11): a standalone, headless Blender/Python prototype. No Unreal process is
used. Runs anywhere `pip install bpy scipy pillow` works (Blender 5.1 module, Python
3.13); the first runs were done in a cloud container, nothing ran on the shared PC.

## Run

```
export FITTER_ASSETS=<copy of the PC folders>   # paths in testset.json are relative to this
export FITTER_OUT=<output dir>
python -m tools.fitter.run_import              # bodies -> npz, import validation
python -m tools.fitter.run_suite all           # reference cages + items, then every body x item
python -m tools.fitter.headswap <targets> <donors>
python -m tools.fitter.run_render <body,...> [outfit,...]
python -m tools.fitter.shrinkwrap_baseline     # plain Shrinkwrap for comparison
python -m tools.fitter.report                  # report.md
```

Each stage logs to `$FITTER_OUT/run.log` and caches its heavy results (SDF grids, fits).
A full run of 8 bodies x 15 items is about 30 minutes on 4 CPU cores.

## What each file does

| file | spec | notes |
|---|---|---|
| `config.py` | 8 | every threshold, named |
| `skeleton.py` | 5.1 | canonical joints by name convention (MetaHuman/UE4/Mixamo/Meshy), never per body; LBS |
| `bodyio.py` | 5.1 | import + validation, fails loudly (no rig, unmapped joints, units, tri count) |
| `cage.py` | 3, 5.2, 5.3, 5.5, 11.4 | reference body cage (2,200 verts) and head cage (2,600 verts, face detail), skeleton coarse fit, non-rigid ICP with stiffness, validation |
| `sdf.py` | 5.4 | coarse grid + fine head/neck/wrist/ankle grids, exact distance near the surface, signed ray-crossing (winding) vote for inside |
| `fit.py` | 6, 7, 11.2 | K-triangle cage binding, rebuild (no searches), SDF press solve, thickness, rigid path, weight transfer, hide mask |
| `author.py` | 6 | test items on the reference body: Greystone pieces, flat face mask, flat chest star, belt + buckle, shoulder strap |
| `evaluate.py` | 9 | 4 extreme poses defined by bone directions (work from A- or T-pose), penetration, flips, stretch, weight quality |
| `headswap.py` | - | neck seam test: heads from other bodies on one body via the shared cage |
| `shrinkwrap_baseline.py` | - | plain Blender Shrinkwrap, same metrics |

## Porting to Unreal

Everything at fit time is plain arrays: KD-tree / BVH nearest and ray queries, sparse
Laplacian solves, trilinear grid sampling, linear blend skinning. All of it maps to
Geometry Script / GeometryProcessing (FDynamicMesh3, TMeshAABBTree3, FSparseMatrix
solvers or Eigen) or plain C++.

Blender-only steps, all offline and one-time:
- Building the reference cages uses Blender's voxel Remesh and Decimate modifiers
  (`cage.build_reference_body_cage`). The cage is an asset: build it once, check it,
  ship it. Unreal has equivalents (Geometry Script voxel remesh / simplify).
- Authoring the procedural test items uses bmesh and the Solidify modifier.
- File import (FBX/glTF/.blend) uses Blender's importers.
- `shrinkwrap_baseline.py` is the Blender Shrinkwrap modifier by definition.
