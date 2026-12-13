# Body-conforming fitter: first prototype results (2026-12-13)

This is the first milestone from section 11 of `body-conforming-asset-fitting.md`. The code is in `tools/fitter`. It ran headless in Blender 5.1 (bpy module) with numpy and scipy, in a cloud container. Nothing ran on the PC and there was no Unreal step. Full tables are in `report.md` in the run output. Contact sheets are in `/mnt/project-files/fitting/prototype-run1/`.

## Verdict in one paragraph

The core idea works for thin, surface-hugging items on bodies with clean skin-like surfaces:
- The flat face mask conforms smoothly on 6 of 8 heads.
- The chest star, shoulder strap, belt and buckle all fit cleanly on MetaHuman-like and smooth-suited bodies.
- A MetaHuman-to-MetaHuman head swap holds to about 5 mm.

It does not yet hold up in three cases:
- **Extreme poses.** Rigid shoulder pads go 60-140 mm into the deltoid with arms up. Garments go 30-100 mm into the body.
- **Clothed AI-generated bodies.** On Meshy and Hunyuan bodies, the cage wraps the jacket, lapels and sculpted emblems instead of the body underneath.
- **Head donors from Meshy or Hunyuan.** Their necks are clothing, so the seam gaps are 10-30 cm.

Plain Shrinkwrap ("sprayed-on skin") is worse almost everywhere. It is only competitive on the cleanest MetaHuman bodies.

## Test set and why

| id | source | why |
|---|---|---|
| fab_mh_base | Fab MetaHuman base body (from parts-factory refit.blend) | reference body; all items are authored on it |
| mhc_base_male | MetaHuman Creator base male | second clean MetaHuman, different face |
| meshy_hellion_biker | Meshy Hellion | open jacket, collar, clothed AI mesh |
| meshy_hellion_lt | Meshy Hellion Lieutenant | thinner build (stand-in for "thin") |
| hunyuan_fingers | local Hunyuan3D body with finger bones | local generator output, sculpted chest emblem |
| meshy_captain_valor | hero-foundation reference | muscular suited hero |
| meshy_iron_vanguard | hero-foundation reference | bulky armoured hero (stand-in for "heavy") |
| meshy_astro | hero-foundation reference | suited hero, different proportions |
| coh_male / coh_female / coh_huge | original CoH glb | **failed import: no skeleton** (must be auto-rigged first) |
| tripo_hellion_conform | Tripo FBX | **failed import: no skeleton** |

Items, all imported as unrigged static meshes:
- Greystone (parts factory): chest, legs, boots and gloves are skinned. Shoulder pads, knee pads and wrist guards are rigid.
- Test items authored for this run:
  - flat domino face mask
  - cookie-cutter 5-point star insignia
  - belt (closed loop) with a rigid buckle
  - shoulder strap running from the left shoulder to the right hip

Missing from the library: a very heavy or belly body, a rigged female body, and a truly thin body.

## What looks right (checked in close-up renders)

- **Face mask:** smooth, follows brow, nose bridge and cheeks. Contact gap median is 3 mm on every head, and bind penetration is 0-5 mm. Good on fab, biker, lt, Valor, Hunyuan and Iron Vanguard (one side lifts slightly on Iron Vanguard). On Astro it wraps a helmet, so it stretches wide and sits too high.
- **Star on fab, mhc and Valor:** the outline stays crisp and the star sits flat on the pecs.
- **Belt and buckle:** even spacing all round on fab, Valor and Iron Vanguard. The buckle stays rigid and upright.
- **Strap:** good on fab, mhc and Valor in bind, arms-up and twist.
- **Head swap, MetaHuman to MetaHuman:** gap is 4.6-5.6 mm mean, normals differ by 10-12°, and weights are continuous (jump about 0.05). The seam is jagged because nothing stitches the vertices yet.
- **Weight transfer onto unrigged items:** at most 4 influences, 3-3.8 on average. Weights are smooth (mean edge jump 0.03-0.07). Rigid parts get 100% on one bone.

## What looks wrong

1. **Poses.** These are the biggest failure.
   - Rigid shoulder pads on one bone (upper arm) go 58-143 mm into the body in arms_up, because the deltoid rises into them.
   - The belt sinks 12-19 mm in squat and twist.
   - The Greystone chest and legs go 30-104 mm into the body, and gloves tear at the fingers.
   - The body-hide mask leaves holes at the armpit with the arms up.
   - The body uses plain linear skinning. Gear gets the same weights, but the item sits off the surface, so it doesn't follow bulges.
2. **Clothed bodies.**
   - The cage fits the outer clothing. On the biker, the star is squashed between the lapels and the strap twists into the collar.
   - On Hunyuan, the star crumples into the sculpted eagle emblem.
   - On Iron Vanguard, the star sinks into the pec groove. On the Lieutenant, the belt runs under the open jacket, so only the front shows. On Astro, the star creases along the suit's centre ridge and the belt floats over hoses.
   - 3-19% of cage verts end more than 3 cm off these bodies, and 19-44 cage triangles flip.
3. **Head cages** fail validation on all Meshy and Hunyuan bodies (51-129 flips). Mask eye holes only line up approximately, because there are no face landmarks (eye corners, nose tip). The MetaHuman Creator head crumples slightly around the eye holes.
4. **Head swap with Meshy or Hunyuan donors** fails: 9-32 cm gaps. Their "head" cut includes collars and hair spikes, and there is no clean neck.
5. **Greystone knee pads** were authored 39 mm inside the reference leg, so they fail everywhere. That is an asset problem, not the fitter.
6. **The fold/flip metric** is noisy on thin sheets: the mask shows 150-300 "folds" but looks smooth. Use the renders, not that column.
7. **Stretch** reaches 15-40x on garments at the crotch, armpit and fingers, and 89x on lt legs.

## Shrinkwrap baseline

The baseline uses nearest-surface, project and target-normal modes with offset and smoothing, after placing each item by skeleton only.
- Belts end 22-94% inside the body.
- Straps end 10-97% inside, and they twist into ribbons.
- Chest pieces end 5-58% inside.
- The mask's penetration numbers are fine, but the mask is oversized and floats, because Shrinkwrap only moves vertices along a direction and never re-shapes the item.

Keep it only as a quick preview on MetaHuman-like bodies.

## Unreal porting notes

The steps that run at fit time can all be written in C++ or Geometry Script:
- cage NR-ICP (one sparse solve per round)
- SDF grid build and lookup
- barycentric rebuild
- press solve
- weight transfer

These steps are Blender-only and happen offline:
- the reference cage remesh and decimate
- authoring the test items with bmesh/Solidify
- the importers
- the Shrinkwrap baseline

## Next steps, in priority order

1. **Pose handling.**
   - Split rigid parts across two bones, or attach shoulder pads to the clavicle with a blend.
   - Add corrective (pose-space) skinning, or re-run the press per pose for rigid gear.
   - Fix the hide mask at the armpit.
2. **A clean cage source for clothed bodies.** Fit the cage to a nude or base body under the clothes, or require bodies built from the whole-arm and whole-leg parts on a MetaHuman base, which matches Robert's plan.
3. **Face landmarks for the head cage.** Use eye corners, nose tip and mouth corners as hard ICP constraints, so mask eye holes line up.
4. **Head swap:** require clean necks on donors, then stitch the seam vertices across the ring.
5. **Metric cleanup.** Replace the fold metric with a dihedral change that is aware of curvature.
6. **Re-author the Greystone knee pads.**
