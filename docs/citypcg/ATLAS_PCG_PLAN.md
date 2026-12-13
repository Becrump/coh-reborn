# Atlas Park, double scale: City Sample PCG build plan

Hand-off plan for building the new Atlas Park in Unreal 5.8 with Epic's City Sample PCG tools.
Written 2026-12-04 for Robert (City of Heroes REBORN). Read the whole file before starting.

## 1. Goal in one paragraph

Build a new Atlas Park that **reads as Atlas** from above and **feels like a real city** at street
level. Use the original Atlas Park only as a general layout and build it at **double scale**,
because the original was shrunk to fit 2004 hardware. Keep the relative placement of the
landmarks, main avenues, parks and lakes. Fill the extra space with real-city detail: more and
smaller blocks, side streets, alleys, continuous street walls, shops, street furniture, proper
parks. **No War Wall**: the city continues past the old wall line and opens onto the bay to the
north and east. Epic's City Sample PCG graphs fill the blocks. **We draw the streets.**

## 2. Hard rules

1. **We draw the street network. Epic's road graph must not invent it.** The first attempt
   (2026-12-03) gave Epic's graphs only a city outline and a few avenues. They invented diagonal
   arteries and a round island, about 700 of 1,021 lots came out bare, and the result did not
   look like Atlas or like a sensible city. Do not repeat that.
2. **Double scale:** scale the original Atlas layout ×2 linearly (×4 area). The in-wall area of
   the original is about 1.40 × 1.05 km, so the new core is about **2.8 × 2.1 km**, plus
   waterfront and outer districts.
3. **Placement fidelity, design freedom.** These must sit where Atlas has them, relative to each
   other: Atlas Plaza, City Hall at the head of the plaza, the Atlas statue in front of City Hall,
   the main avenues into the plaza, the parks, the lakes and ponds. Everything inside those areas
   is free to design. For parks, **only placement matters** (Robert).
4. **No War Wall.** The old wall line becomes, at most, a ring boulevard. The city and waterfront
   continue beyond it.
5. **Real parks, not grass patches:** winding paths, tree groves and wooded areas, open lawns,
   lakes with proper shores, a fountain plaza or two, benches, lamps, kiosks or a gazebo and a
   playground where packs allow.
6. **Real city feel, judged at eye level:** continuous street walls (frontage-first, 0–3 m
   setback, 0–1 m side gaps downtown), varied heights and styles by district, ground-floor shops
   with signage and awnings, sidewalks with furniture, traffic lights, crosswalks, parked cars,
   alleys, rooftop clutter and billboards. Crowds and traffic come later as a separately measured
   step.
7. **No original City of Heroes geometry, materials or textures in the city fabric.** The one
   exception is the two landmark models that already exist in the project (section 5).
8. **Performance from the start:** the target PC has an RTX 3070 with **8 GB VRAM**. The first
   attempt peaked at 7.5 GB because nothing streamed. Partitioned PCG output, World Partition
   cells and HLODs are requirements, not polish (section 8).
9. **Back up before changing any map or config.** Do not touch `G:\Projects\CitySample_Original`
   or `G:\Projects\HeroCityWorld` except to read them. Do not touch COHREBORN
   (`C:\UnrealProjects\COHREBORN`) in this task.

## 3. Where things are

| What | Where |
|---|---|
| Project to build in | `G:\Projects\CoHCityPCG\CitySample.uproject` (clean City Sample 5.8 copy, 108 GB) |
| Epic's PCG demo map (graphs work only here, see 7) | `/CitySamplePCG/Levels/L_CitySamplePCG_Demo` (now the startup map) |
| Backup of the untouched demo map | `F:\Projects\CoHCityPCG_backup\plugin_demo_20261203` |
| Backup of the first-attempt city (map + external actors/objects + DefaultEngine.ini, 2026-12-04, editor closed) | `F:\Projects\CoHCityPCG_backup\demo_city_20261204` (copy back into `Plugins\Experimental\CitySamplePCG\Content\` to restore) |
| Epic's PCG graphs | `/CitySamplePCG/Levels/PCG/PCG_*` (plugin `Plugins\Experimental\CitySamplePCG`) |
| First-attempt scripts and README (run order, crash workarounds) | repo `Becrump/coh-reborn`, branch `claude/project-thread-7zvoam`, `tools/citypcg/` |
| Earlier PCG tests and layout seed | same branch, `tools/pcgtest/` (`gen_seed_v2.py`, `plan_city.py`) |
| Original Atlas layout tools | repo `tools/reborn/` (`plan_roads.py` -> `roads.json`, `atlas_layout.py` -> `layout.json`, `render_guide.py` -> guide renders) |
| Original Atlas data (outputs) | `C:\Users\rtcru\CoHReborn\out\atlas_reborn\`: `roads.json` (traced from the zone geometry; main lines right, but it has bogus straight segments), `roads_dense.json`, `roads_regular.json`, `layout.json`, `lots_plan.json`, `buildings_catalog.json`, `heightmap.png`, `surface.png`, `ground_z.npy`, `road_area.wkt`, `signals.json` |
| True overhead of the original Atlas | `C:\Users\rtcru\CoHReborn\out\atlas_reborn\guide\color_top.png`: 4104×3400 px, 0.5 m/px, Blender x −870..1182, y −1064..636. UE X = bx, UE Y = −by; pixel of UE (x,y): col = (x+870)/0.5, row = (636+y)/0.5. Crop, then rotate 180° for north up. Same folder: `z_top`/`z_bottom`/`matid_top` (.exr/.npy), `classes_small.png`, `meta.json` |
| In-game Atlas map | `C:\Users\rtcru\CoHReborn\out\atlas_park\textures\RV_Atlas_Map01.png` (512²): frame pixels (30,93)-(482,432) = UE x −545..863, y −317..746, with +X to the left. Statue (40.2, 95.4), City Hall (38.7, 201.3), UE metres at 1x |
| **Steps 1–2 already drafted (offline, not yet in the editor)** | `tools/citypcg/atlas/core_streets.py` (Atlas streets hand-drawn over `color_top.png`, 1x UE metres) and `tools/citypcg/atlas/build_atlas2x.py` (×2 plan: ring boulevard, bay N/E with 3 islands, parks, secondary streets, blocks) -> `C:\Users\rtcru\ClaudeProjects\COHReborn\exports\citypcg\plan4\atlas2x.json` + `atlas2x_overlay.png` (left: original overhead ×2 under the streets; right: colour plan). 3.56 × 2.87 km, 236 streets, 406 blocks. Review and refine these rather than start over. Also `s08_atlas_plaza.py` (City Hall + statue + paving; untested, coordinates still 1x), `s09_topdown.py` (ortho top-down capture of any UE map), `compare_atlas.py` |
| Existing Atlas map, for the overhead reference | COHREBORN (`C:\UnrealProjects\COHREBORN`), Atlas HD level `/Game/AtlasPark4/AtlasPark` (used for the section 9 numbers). For a fresh capture use `tools/citypcg/s09_topdown.py` (`CITYPCG_TD=cx,cy,width_m,px`); `color_top.png` above is usually enough |
| Zone frame | `docs/zones/zone_offsets.json` (Atlas at 0,0; map east = game −x, map north = game −z) |
| Old War Wall rectangle (game feet) | x −1792..2816, z −2432..1024 |
| Paragon City zone map | `/mnt/project-files/reference/paragon_city_zones_map_labeled.png` (Atlas: sea to the north-east and east, inlet to the north-west) |

## 4. Step-by-step

### Step 0: quick proof on the plaza (about a day, before the full build)

The goal is still the whole Atlas map. This is a first check inside that build, not a smaller target.
The street plan is done. The open risks are in the generation, so prove them on one small piece
first: about **600 × 600 m around the plaza**, cut from `atlas2x.json`.

Pass when all four hold:
1. **Our streets are the streets.** Epic's Districts/Roads steps add no invented streets. If they
   do, stop feeding them guides and build the road and lot data straight from our plan instead.
2. **Blocks fill.** Bare ground is under 10% of the lot area. Check the missing
   `T_CloudNoise_4k` texture first (see 7).
3. **Output is partitioned.** "Is Partitioned" is ticked on every PCG component, and the output
   lands in grid cells rather than on one city-wide actor.
4. **Evidence.** 4–6 eye-level shots plus a VRAM reading on the 8 GB card.

Send Robert the result. If it passes, scale to the full plan. If it fails, report what failed
and the proposed fix before going further.

### Step 1: overhead reference (do this first)

1. Take a true top-down orthographic capture of the existing Atlas map (Atlas HD in COHREBORN),
   or reuse the original guide renders from `tools/reborn/render_guide.py`. The capture must
   show the plaza, City Hall, statue, streets, parks and lakes.
2. Scale it ×2 around the plaza centre, north up.
3. Trace the features to keep as a simple data file (`atlas_x2_anchors.json`): plaza polygon,
   City Hall footprint and facing, statue point, main avenues (centrelines), park polygons, lake
   polygons, the old wall line (future ring boulevard), coastline to the north and east.

**Checkpoint A:** send Robert a side-by-side image: the original overhead, then the ×2 overhead
with the traced anchors on top. Keep working while he looks, unless he objects.

### Step 2: street plan (our streets, not Epic's)

Write a plan script (Python, offline) that produces the full street network as splines:

- **Boulevards:** the original main avenues at ×2, about 30–40 m wide, with medians where they
  meet the plaza.
- **Ring boulevard** on the old wall line.
- **Secondary streets:** split every original block (now 4× the area) into real city blocks of
  about **80–150 m** in the core and 120–200 m at the edges, about 16–22 m wide.
- **Alleys and service lanes,** about 6–8 m, through long blocks downtown.
- **Waterfront road and promenade** along the bay to the north and east, with piers. The inlet
  to the north-west gets 1–2 bridges.
- Outer districts beyond the ring: a regular, sensible grid, with avenues continuing outward.
- Output: road splines tagged by class (boulevard, street, alley, waterfront), plus closed
  **block polygons** with a district tag and a height band (core towers near the plaza, then
  mid-rise, then low-rise and waterfront).

**Checkpoint B:** plan image overlaid on the ×2 Atlas overhead, with labels. Keep going unless
Robert objects.

### Step 3: feed the plan to Epic's graphs

- Epic's chain (in order): Terrain → CentralPark footprint → Districts → Roads → Highways → Lots
  → Ground → LeftOverLots → Parkings → Buildings → Rooftops → visuals → CityEdge → OuterForest.
- **Replace the Roads step's output with our splines.** Either make the road graph take our
  splines as its only input with its procedural road growth turned off, or skip Epic's road
  graph and generate road meshes, sidewalks and markings from our splines with Epic's road
  pieces and materials (City Sample `Content\Road`). Lots must then come from **our block
  polygons**.
- **Terrain:** our coastline, not Epic's round island. Only one TerrainShaping spline works, so
  islands need separate meshes or landscape edits.
- **Highways:** off (Atlas has none). Keep the referenced highway actors in the map but don't
  generate them.
- **Plaza, City Hall and statue:** exclusion areas, built separately (section 5).
- **Parks:** exclusion for buildings, then a park graph (section 6).

### Step 4: generate in order with the supervised runner

Use `tools/citypcg/gen_supervised.py` (it restarts the editor after the UE 5.8 PCG/GC crash and
resumes from the volume it was on). Regenerate from any changed volume **to the end of the
chain**, never one volume in the middle.

**Checkpoint C:** 6–10 screenshots at 1920×1080: aerial over the plaza, the plaza from the
statue towards City Hall, a boulevard at eye level, a side street, an alley, a park path, the
lake shore, the waterfront. Also report the bare-ground percentage in city blocks (target **under
10%**).

### Step 5: detail pass (instanced, with cull distances)

Kits confirmed copied into `G:\Projects\CoHCityPCG\Content\` (log: `exports/citypcg/kits.log`): `Waterfront_Baywalk`, `CitySampleCrowd`, `Deko_MatrixDemo`. Megaplants and Megascans are in the plugin (`Plugins\Experimental\CitySamplePCG\Content\Megaplants`). Check that the others are present before relying on them. Kits listed as in the project: Water Front Baywalk Modular Kit (waterfront and piers), Dekogon City
Props (Freeway Props, Apartment Tech Props), Realistic Starter VFX Pack Vol 2 (steam vents, fire),
Free American Sedans (taxi, police), City Sample props and vehicles. Also available: City Street
Props (Deko_MatrixDemo), SoulCity, Megaplants, Nanite Plants, Free Shrubs Pack, Electric Dreams
(`F:`/launcher, for PCG examples).

Add storefront signs, awnings, billboards (rooftops, building sides, along boulevards), benches,
bins, hydrants, bus stops, planters, traffic lights at junctions, crosswalks, parked cars along
curbs, rooftop clutter and ground decals. Measure FPS and VRAM before and after.

### Step 6: streaming, HLODs, measurement

See section 8. Then run the flythrough (`tools/citypcg/bench_pie.py`) and compare with the
earlier numbers (section 9).

### Step 7: crowds and traffic (separate, measured)

City Sample Crowds (Mass, MetaHuman pedestrians) and Mass traffic on our road network. Measure
the CPU cost on its own. Drop density if 1% lows fall below about 30 FPS.

## 5. Landmarks

- **City Hall (Paragon Hall spot):** `/Game/CityOfHeroes/AtlasPark/SM_CityHall` is already in
  the project. Place it at the head of the plaza, at the scale of the ×2 layout, facing down the
  plaza axis.
- **Atlas statue:** `/Game/CityOfHeroes/Statues/SM_Atlas_Statue_Original` on
  `SM_Atlas_Square_Pedestal`, in front of the City Hall steps on the same axis.
- Robert plans to import new versions later, so place each landmark on a tagged pad
  (`Landmark_ParagonHall`, `Landmark_AtlasStatue`) that a model swap can reuse.
- **Atlas Plaza:** large paved civic plaza with planters, fountains, flagpoles, lamps and trees
  around the edge. Keep buildings back from it so City Hall and the statue read from a distance.
- Keep 2–3 open **landmark pads** (paved or park ground, no buildings) near boulevards or the
  waterfront for future iconic buildings.

## 6. Parks

- Atlas park positions at ×2 scale. Sizes may grow.
- Inside each park: path network (curved, with a few straight promenades), groves and denser
  woods (Megaplants: Black Alder, Beech, Maple, Aspen, Hazel, Hornbeam, Silver Birch, Ginkgo,
  Black Poplar), shrubs, open lawns, the lake or pond with a shore edge (rocks, reeds, a small
  pier), a fountain plaza, benches, lamps, bins, and a gazebo, kiosk or playground if a pack has
  one.
- PCG Biome Core (engine plugin, Experimental) is an option for layered planting.
- All foliage instanced, Nanite where available, with sensible cull distances.

## 7. Known gotchas (UE 5.8 + CitySamplePCG)

- **Epic's graphs reference demo-map actors by actor path** (Districts, Roads, Lots and Highways
  volumes, the plaza spline, two highway splines). In a duplicated map, Lots, Buildings and later
  steps come out empty ("No Valid Input Data Found"). Either build in `L_CitySamplePCG_Demo`
  (after backup), or rename it in the editor, or duplicate the graphs and re-point their
  `Get_ActorDataByRef` nodes. The main-tower volumes (`PCG_2_1`, `PCG_4_1`) and `HighWay_2/3`
  must stay in the map.
- **PCG/GC crash** ("Illegal call to StaticFindObjectFast() while garbage collecting") at random
  during Lots or later. `restart.py` sets a 15-minute GC interval, and `gen_supervised.py`
  restarts and resumes.
- **VRAM:** the editor ran out of GPU memory during generation on the 8 GB card. Start the
  editor with low scalability, 50% screen percentage, no VSM or Lumen GI, 20 FPS cap
  (`restart.py`).
- **Standalone / `-game` crashes on the first frame:** `Assertion failed: DescriptorCache` in
  MeshPartitionEditor (`MeshPartitionWorldUpdater.cpp:67`). Use Play-in-Editor, or a packaged
  build. **Never leave a `-game` launch running unattended.** The crash reporter's "Send and
  Restart" relaunches it in a loop.
- **"Generated" flag flips early:** require it to stay generated for about 8 s (`gen_all.py`).
- Only **one TerrainShaping spline** works. Extra copies make Terrain output nothing.
- Missing `/Game/Textures/Noise/T_CloudNoise_4k` (also missing in Epic's original). LeftOverLots, Buildings and OuterForest read it through `Write_Attribute_fromTexture`. It may be why OuterForest made 0 instances and many lots stayed bare (not verified), so check it before blaming the layout.
- Python cannot set the PCG volumes' **Is Partitioned** flag, so it needs a C++ editor utility
  or a manual tick in the Details panel.
- Fab kits added through the launcher's "Add to Project" may land in another project named
  "CitySample". Check `G:\Projects\HeroCityWorld\Content\CitySampleCrowd` (a stray copy of City
  Sample Crowds is there and can be deleted).

## 8. Performance requirements

- **Partitioned PCG:** tick **Is Partitioned** on every generating PCG volume, with a 256 m grid,
  before generating. The first attempt put all output on 14 city-wide volumes, so nothing
  streamed and the HLOD builder produced **0** HLODs.
- **World Partition:** about 256 m cells and 768 m loading range for the main grid. Tall
  buildings and terrain need a larger cell or far grid, or HLODs.
- **HLODs:** build with
  `UnrealEditor-Cmd.exe G:\Projects\CoHCityPCG\CitySample.uproject /CitySamplePCG/Levels/L_CitySamplePCG_Demo -run=WorldPartitionBuilderCommandlet -Builder=WorldPartitionHLODsBuilder -AllowCommandletRendering`
  (editor closed). Confirm the HLOD actor count is above 0.
- Everything instanced, Nanite on buildings and plants, no per-lamp shadowed lights (emissive
  lamps, a few non-shadow lights near the plaza).
- **Budgets:** VRAM under 6 GB at High on the 8 GB card. 60+ FPS average and 1% low above 30 in
  the flythrough at High, 1080p.

## 9. Baseline numbers (2026-12-03 attempt, High, 30 m/s flythrough)

| Map | Avg FPS | 1% low | Peak VRAM | Note |
|---|---|---|---|---|
| First City Sample PCG attempt | 72 | 26 | 7.5 GB | PIE, about half of 1080p, no streaming |
| Atlas HD (COHREBORN) | 87.5 | 45 | 3.9 GB | |
| Kings Row (COHREBORN) | 72.0 | 17 | | |

## 10. Deliverables and check-ins

1. Checkpoint A image (old Atlas overhead and ×2 with anchors).
2. Checkpoint B image (street plan over the ×2 overhead).
3. Checkpoint C screenshots plus bare-ground percentage.
4. Detail pass screenshots, FPS and VRAM before and after.
5. Streaming and HLOD result (HLOD count) and flythrough numbers compared with section 9.
6. All scripts committed to `Becrump/coh-reborn` on a branch from `origin/main`, under
   `tools/citypcg/` with a README run order, PR into `main`. The PC project folder is not a git
   clone.
7. A short write-up of what was done, what was compiled or tested, and what is left.

## 11. Later, not now

- Other zones (Steel Canyon, Kings Row, Skyway, Talos, Independence Port), each with its own
  style preset (README "City style presets"). A ×2 Atlas will overlap the old one-world
  neighbour positions, so neighbours shift when they are added.
- Importing the CoH game systems (powers, enemies, missions, UI) from COHREBORN into this
  project.
- Higher-quality Paragon Hall and Atlas statue models.
- The City Sample Houdini files (`CitySample_HoudiniFiles.zip`, in the project) give more control
  over massing and freeways. They need a paid Houdini Indie licence, so they are optional for
  Skyway City later.
