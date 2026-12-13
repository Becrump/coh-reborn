# Body-Conforming Asset Fitting — CohReborn

**Project:** CohReborn (Unreal Engine) · character creator / hero builder

Design spec for fitting wearable assets (armor, clothing, accessories) onto **any** body mesh, including bodies that players import, with no clipping and no twisting. Assets should conform where they touch the body, like a marshmallow pressed onto a shaped surface, while their outer surface stays as authored.

---

## 1. Problem

The current approaches (custom runtime fitting, and Unreal's Mutable) work on the mesh they were developed against, then break on other bodies:

- **Twisting:** fitting looks up the nearest surface point on the body again for every vertex. In concave areas (armpits, crotch, shoulders, between fingers) neighboring vertices snap to different faces or to the far side of a fold, and the mesh twists.
- **Clipping:** the item and the body deform differently (different skin weights or bind poses), and the body triangles under the item are still drawn.
- **Breaks on new bodies:** each body is a separate mesh with its own topology. Mutable's reshape and any direct vertex mapping assume one shared base mesh, so a second base (for example a female body) warps badly.
- **Overfitting:** development has been tested against one body, so fixes get tuned to that body and break others.

Player-imported bodies make this worse. The meshes are unknown in advance, and bodies generated with Tripo 3D or ComfyUI, or auto-rigged, often have messy topology, holes and inconsistent rigs.

## 2. Goals and non-goals

**Goals**
- One fitting system that works on every body: our base meshes and player imports.
- No visible clipping in the bind pose or during animation.
- No twisting, folding or flipped faces on fitted items.
- An item's contact side conforms to the body; its outer surface stays as authored.
- All heavy work runs **once at import or fit time** and the result is saved. Zero per-frame cost beyond normal skinning (the project is already performance-constrained).

**Non-goals**
- Real-time cloth simulation.
- Per-frame collision between items and the body.
- Supporting bodies that fail the import requirements (we reject or warn instead).

## 3. Core idea: the fitting cage

Items never bind directly to a body. They bind to a **fitting cage**:

- A single low-poly, body-shaped proxy mesh (roughly 500–3,000 vertices, no fingers or fine detail).
- **Every body gets its own copy of the cage with identical topology** (same vertex count and order); only the shape differs.
- Because every cage shares topology, mapping an item from one body to another is a direct one-to-one rebuild, whatever the underlying body mesh looks like.

Authored base meshes get their cages wrapped offline (by hand or with a tool, then checked). Player imports get their cage wrapped automatically at import (section 5).

## 4. Pipeline overview

```
IMPORT (once per body)                    FIT (once per body + item)
-----------------------                   ---------------------------
1. Validate body & rig                    1. Rebuild item from cage binding
2. Coarse cage fit via skeleton           2. Press: push-out using SDF
3. Refine cage onto surface               3. Smooth contact region
4. Bake body SDF                          4. Enforce minimum thickness
5. Validate cage; save body data          5. Transfer skin weights
                                          6. Build body hide mask
                                          7. Save fitted skeletal mesh

AUTHORING (once per item, offline)
-----------------------------------
- Model item on the reference body
- Paint "contact" weight map (inner side = 1, outer shell = 0)
- Paint body-hide region on the reference cage
- Bind item to reference cage; save binding
```

## 5. Import stage (per body)

### 5.1 Import requirements (enforce and validate)
- Rigged to **our skeleton**, or successfully auto-rigged to it. The skeleton gives us known landmarks on an unknown mesh, and the rest of the pipeline depends on it.
- A standard bind pose (A-pose or T-pose; choose one and enforce it).
- A standard scale and up-axis.
- A triangle count under a set limit.
- Mostly closed and manifold. Small holes are allowed, but the SDF step must handle them (see 5.4).

On failure, reject with a clear message or offer an auto-repair step (fill holes, re-rig). Never pass a bad body into fitting silently.

### 5.2 Coarse cage fit (skeleton-driven)
- The reference cage is skinned to the same skeleton.
- Retarget the cage to the imported rig: match bone lengths and joint positions, so the cage lands roughly in the right place (arms in arms, head on head).

### 5.3 Refine the cage onto the body (non-rigid registration)
Repeat N times (start with 10–30):
1. Move each cage vertex part of the way (a fraction `alpha`) toward its nearest point on the body surface. Use the surface's outward side only.
2. Apply Laplacian smoothing to the cage, weighted to keep its original shape. This stops folding and bunching in concave regions.
3. Lower the smoothing weight slightly each round, so the fit tightens gradually.

The research term for this is non-rigid registration (non-rigid ICP), which is useful for finding papers and reference code.

### 5.4 Bake the body SDF
- Bake a signed distance field (a voxel grid of the signed distance to the body surface) in the bind pose.
- The resolution should resolve thin areas (fingers can be ignored; wrists, ankles and neck should not).
- Holes: compute inside/outside with a winding-number or ray-parity method that tolerates small holes. Don't assume the mesh is watertight.

### 5.5 Validate the cage
Fail, warn or fall back if any of these hold:
- Any cage triangle is flipped, or nearly collapsed, compared with the reference cage.
- Any cage vertex is more than a threshold distance from the body surface.
- The cage self-intersects.

Save the body's cage, SDF and validation result alongside the body asset.

## 6. Item authoring (offline, per item)

- Model the item on the **reference body**, with a small gap from the skin (don't model it sitting exactly on the surface).
- Paint a **contact weight map** on the item: 1 on the inner, body-facing side, falling to 0 on the outer shell. Only weighted vertices may move during the press.
- Paint the **body-hide region** on the reference cage: which part of the body this item covers.
- **Bind the item to the reference cage** and save the binding. For each item vertex, store:
  - the K nearest cage triangles (K = 3–6), with blend weights based on distance;
  - for each one: triangle ID, barycentric coordinates, offset along the normal, and the local tangent frame.
  Binding to several triangles stops one bad triangle from flipping a vertex.

## 7. Fit stage (per body + item)

1. **Rebuild:** for each item vertex, rebuild its position on the target body's cage from its saved binding, blending the K triangle results. No nearest-point searches happen at this step; that's what removes the twisting.
2. **Press:** sample the target body's SDF at each item vertex. If a vertex is inside or within the gap `epsilon`, push it out along the SDF gradient to `epsilon`, scaled by its contact weight.
3. **Smooth the contact region:** apply Laplacian smoothing to the press displacement across the item surface, masked by contact weight. The dent then spreads naturally (the marshmallow look) instead of kinking.
4. **Keep minimum thickness:** where the inner layer is pushed within `min_thickness` of the outer shell, move the shell out just enough to keep the gap. That stops the item from collapsing or turning inside out.
5. **Transfer skin weights:** copy weights from the target body to the item (from the nearest body surface, smoothed). The item has to deform with the same weights as the body underneath it, or it pokes through at joints during animation.
6. **Build the body hide mask:** carry the item's hide region from the cage onto the target body through the binding. Hide those body triangles, with a per-vertex mask or an opacity-mask material, whenever the item is equipped.
7. **Save** the fitted skeletal mesh. Nothing in this stage runs per frame.

## 8. Implementation rules (for anyone working on this, Claude Code included)

- **The fitter must work on every body in the test set.** A change that improves one body and breaks another is a regression, not a fix.
- **No mesh-specific code:** no hard-coded vertex indices, per-body offsets, magic numbers tuned to one body, or `if body == X` branches. All per-body data comes from that body's cage and SDF.
- **Never use nearest-point lookups at fit time.** Item vertices are placed only through the saved cage binding. Nearest-point lookups are allowed only during cage refinement (5.3) and skin weight transfer (7.5).
- **Never fit per frame.** Fitting is an import or equip step whose result is saved.
- **Expose all thresholds** (`epsilon`, `min_thickness`, K, iteration counts, validation limits) as named config values, not literals.
- **Fail loudly:** if validation fails, report what failed and why.

## 9. Test suite (required)

Keep a `TestBodies/` set and run every item against every body:

| Body | Why |
|---|---|
| Reference male base | Baseline |
| Female base | Different proportions and topology |
| Very heavy body | Large concave folds, belly overhang |
| Very thin body | Thin limbs, SDF resolution |
| Exaggerated proportions (hero build, long limbs) | Rig retargeting |
| Low-poly import | Coarse surface |
| Tripo or ComfyUI import with holes or bad topology | Real-world player imports |
| Auto-rigged import with imperfect weights | Weight transfer robustness |

For each body + item pair, report:
- **Max penetration depth** and **count of item vertices inside the body**, in the bind pose and in 3–5 extreme animation poses (arms up, deep squat, twist).
- **Flipped or degenerate triangle count** on the fitted item.
- **Cage validation result** for the body.

**Done means every pair passes**, not the one currently being looked at. Generate a side-by-side test level showing all bodies wearing the same item, for visual review.

## 10. Open questions

- Which pose to standardize on (A or T), and auto-rigging tool and quality checks for imports.
  - **[Claude]** Pick whichever pose our auto-rigger and Tripo/Meshy exports produce most reliably (likely A-pose); verify on 3 real imports before locking it in. Earlier Meshy tests needed T-pose with clenched fists for clean rigs, so check for a conflict.
- SDF resolution versus memory budget, especially with many imported bodies.
  - **[Claude]** The SDF is only needed at fit time, not at runtime, so don't ship it: bake, fit, discard. About 128^3 with a finer sub-grid around wrists, ankles and neck is probably enough. Memory then only matters during the fit.
- Whether the contact weight map can be generated automatically (for example, from the distance to the reference body at authoring time) instead of painted by hand.
  - **[Claude]** Yes. Auto-generate from distance to the reference body (1 within a band, smooth falloff), then allow hand overrides. Painting every item won't scale.
- Fallback behavior when an imported body fails validation: reject, auto-repair, or fit with only the base body hidden.
  - **[Claude]** Decide now; imports will fail often. Suggested order: auto-repair (fill holes, re-rig), then reject with a specific reason. Avoid a silent partial fit. Add a "fit with warnings" tier only if a human reviews the result.
- Whether to build this inside Mutable (custom nodes) or as a standalone fitting tool that outputs standard skeletal meshes.
  - **[Claude]** Standalone. Mutable assumes one shared base, which is the root of the current problem, and a standalone tool can be tested headless against the section 9 body set. The output stays standard skeletal meshes, which Mutable or plain attachment can still consume.

## 11. Reviewer perspectives (Claude, 2026-12-13)

Overall: the design is sound and I would build it. Binding items to a shared-topology cage and never doing nearest-point lookups at fit time is the right fix for twisting, and doing all the work once at import/equip time suits the performance limits. Points to add or change:

1. **The cage auto-wrap on imports (5.2 to 5.3) is the riskiest step.** Messy Tripo/Meshy bodies (holes, fused limbs, odd rigs) will often fail cage validation. Treat "fails with a clear reason" as a normal outcome and budget time for repair tooling.
2. **Rigid parts need their own path.** Buckles, helmets, shoulder plates and weapons should not be pressed or smoothed. Add a per-item (or per-vertex-group) "rigid" flag: attach to a bone or cage region, apply only a rigid transform, and let only the contact-weighted skin deform.
3. **Layering is missing.** Boots under pants, gloves under sleeves, a cape over armor. Define a layer order and thickness budget, and fit inner layers first so outer layers press against them as well as the body.
4. **Hands, head and face.** The cage excludes fingers and fine detail, but gloves, helmets and masks are central to heroes. Decide whether they get a second, higher-detail cage with the same shared-topology rule.
5. **Smoother binding.** Consider mean-value or harmonic coordinates on the cage instead of plain barycentrics; they interpolate more smoothly across triangle seams. Keep the K-triangle blend as a fallback.
6. **Skin weight transfer (7.5) is a second weak point.** Auto-rigged imports have imperfect weights, which transfer to the item. Smooth after transfer and clamp influences per vertex.
7. **Body hide mask (7.6).** Hard per-triangle hiding can leave visible seams at the region edge. Feather it or leave a small overlap, and check in close-up.
8. **Body sliders.** The cage could also drive body-shape morphs, so one system covers both fitting and the creator.
9. **Test metrics.** Add a visual close-up check per pair (face, hands, seams, gear contact) next to the numeric penetration and flip counts. Passing scripts alone has misled us before.
10. **Run constraints.** Run the fit as a headless script with a log, and never while the Unreal editor is open (shared 8 GB GPU and RAM). Prototype in Blender/Python first, with Unreal export last.

**Suggested first milestone:** a prototype on 3 bodies (reference male, a heavy body, one messy import) and 2 items (one skinned garment, one with rigid parts), reporting max penetration, inside-vertex count, flipped triangles and cage validation in the bind pose and 3 extreme poses. If those pass, scale to the full section 9 set.
