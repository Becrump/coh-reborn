# CoHCityPCG: a loosely-Atlas city from Epic's City Sample PCG graphs

Fresh project `G:\Projects\CoHCityPCG` (a copy of City Sample 5.8 with the CitySamplePCG plugin).
Epic's graphs build the whole city; we only give them anchors from a loose Atlas Park layout:
the plaza with Paragon Hall and Atlas Statue placeholder spots, two lakes, parks, three landmark
pads, the bay/coast to the north and east, the main avenues. No City of Heroes geometry,
materials or textures are used.

## Important: build the city IN the demo map

Epic's graphs (`/CitySamplePCG/Levels/PCG/PCG_*`) reference several actors of
`/CitySamplePCG/Levels/L_CitySamplePCG_Demo` **by actor path** (the Districts, Roads, Lots,
Highways volumes, the plaza spline, two highway splines; see `exports/citypcg/refs.txt`).
In a copy of the map those references still point at the demo map, so Lots, Buildings and
everything after them come out empty ("No Valid Input Data Found"). So:

- the city is built in the demo map itself (`L_CitySamplePCG_Demo`); the untouched demo map
  files are backed up in `F:\Projects\CoHCityPCG_backup\plugin_demo_20261203`
- referenced actors must stay in the map: the main tower volumes (`PCG_2_1`, `PCG_4_1`) and
  `HighWay_2/3` stay, but are not generated (Atlas has no highway; the plaza keeps a Paragon
  Hall placeholder instead)
- to give the city a proper name later, rename the map in the editor (asset rename updates
  the soft references in the graphs) or duplicate the graphs and re-point their
  `Get_ActorDataByRef` nodes

## Run order (editor open on the map, Python remote execution on)

```
export MSYS_NO_PATHCONV=1            # Git Bash: keep /Game/... paths intact
python build_guides.py               # seed_v2.json -> exports/citypcg/guides.json (CPython + shapely)
python restart.py /CitySamplePCG/Levels/L_CitySamplePCG_Demo
python run.py s02_guides.py CITYPCG_MAPOK=L_CitySamplePCG_Demo   # our anchors into Epic's guide splines
python run.py s03_coast.py           # TerrainShaping spline = our land outline (bay N/E)
python gen_supervised.py /CitySamplePCG/Levels/L_CitySamplePCG_Demo 1_1,2_2,3_1_1,3_1_2,3_1_4,3_2_1,3_2_2,3_2_3,3_3_1,3_3_2,4_2,5_1,5_2 <log>
python run.py s04_anchors.py         # placeholders: PH_ParagonHall, PH_AtlasStatue, PH_LandmarkPad_1..3
python run.py s05_shots.py CITYPCG_SHOTS=<one spot>   # one shot per call (only the last queued shot is saved)
python run.py s06_flyseq.py CITYPCG_FLY=add           # flythrough camera for the benchmark
python bench_pie.py 204                               # restarts the editor, flies the path in PIE, CSV -> numbers
python run.py s06_flyseq.py CITYPCG_FLY=remove
python s00_quit.py                                    # then HLODs with the editor closed:
UnrealEditor-Cmd.exe G:\Projects\CoHCityPCG\CitySample.uproject /CitySamplePCG/Levels/L_CitySamplePCG_Demo -run=WorldPartitionBuilderCommandlet -Builder=WorldPartitionHLODsBuilder -AllowCommandletRendering
```

Generation order matters: Terrain, CentralPark footprint, Districts, Roads, Lots, Ground,
LeftOverLots, Parkings, Buildings, Rooftops, CentralPark visuals, CityEdge, OuterForest.
Each step reads the previous ones' output. Do not regenerate one volume alone in the middle
(e.g. Roads): the editor refreshes the dependents and Rooftops can end up floating over
rebuilt buildings. Regenerate from that volume to the end.

## Known engine problems (UE 5.8) and what the scripts do about them

- **PCG/GC crash**: "Illegal call to StaticFindObjectFast() while garbage collecting" in a PCG
  worker, at random during Lots or later. `restart.py` sets a 15 min GC interval and
  `gen_supervised.py` restarts the editor and carries on from the volume that was running.
  Each finished volume is saved.
- **GPU memory**: on the 8 GB RTX 3070 the editor ran out of video memory during generation
  (DXGI device removed). `restart.py` starts the editor with low scalability, 50% screen
  percentage, no virtual shadow maps / Lumen GI and 20 FPS.
- **"generated" flips**: a component reports generated before queued work is done;
  `gen_all.py` requires it to stay generated for 8 s.
- **Only one TerrainShaping spline**: copies with the same tag (for islands) make the Terrain
  graph output nothing. Islands are not terrain yet.
- **-game launch crashes**: `Assertion failed: DescriptorCache` in MeshPartitionEditor
  (MeshPartitionWorldUpdater.cpp:67) on the first frame, so `bench_cohcity.py` (-game) cannot run
  uncooked. `bench_pie.py` measures in PIE instead (editor viewport, letterboxed by the camera, so
  fewer pixels than 1080p: compare with care). A packaged build would avoid both.
- Missing texture `/Game/Textures/Noise/T_CloudNoise_4k` (also missing in Epic's original):
  harmless warnings from LeftOverLots / OuterForest.

## Extending the city (next zones)

Grow only into free space or sea, never over a neighbour zone (see docs/zones/zone_offsets.json).
Edit the seed (tools/pcgtest/gen_seed_v2.py) or `guides.json`: enlarge `city` / `terrain`,
add avenues to `arteries` (road stubs at the boundary already line up with the neighbours),
add `highrise` zones for tall cores, then rerun s02, s03 and the generation chain.

## City style presets (for later zones)

Atlas Park is the first preset. Each city gets its own building/prop/material mix by swapping
the building data asset the Buildings graph reads (`CitySampleBuildingBDF_*`), the street
furniture and the ground materials. Reserved:

| City | Style |
|---|---|
| Atlas Park | civic, art deco, classic downtown, park-heavy, waterfront |
| Steel Canyon | glass towers |
| Kings Row | brick, industrial |
| Skyway City | highways (the Highway splines/graph), modern |
| Talos Island | waterfront, modern towers |
| Independence Port | docks (Waterfront Baywalk kit) |
| Rogue Isles | gritty, Mediterranean |
| Praetoria | clean white |

## Files

| File | What |
|---|---|
| `build_guides.py` | anchors from the v2 seed -> guides.json (city outline, high-rise core, arteries, parks, lakes, sea, terrain outline, placeholders, stubs) |
| `s01_dup_map.py` | duplicate a map (kept for reference; duplicates do not work, see above) |
| `s02_guides.py` | reshape Epic's guide splines to our anchors |
| `s03_coast.py` | coastline |
| `s04_anchors.py` | placeholder markers |
| `s05_shots.py`, `s05b_cleanup_cam.py` | screenshots |
| `s06_flyseq.py`, `s07_pie.py`, `bench_pie.py`, `bench_cohcity.py`, `flythrough_cohcity.txt` | flythrough benchmark (PIE; the -game runner is kept for a packaged build) |
| `bench_coh_maps.py` | same flythrough idea on COHREBORN's Atlas HD and Kings Row, for comparison |
| `gen_all.py`, `gen_supervised.py`, `g_cmd.py` | generation in order, with restart |
| `restart.py`, `start_editor.cmd`, `wait_ready.py`, `s00_quit.py`, `run.py`, `cpcommon.py` | editor control |
| `watch_kits.ps1` | copies Fab kits from the launcher's cache into the project |
| `p*.py` | probes (graph inputs, actor references, outputs) |
