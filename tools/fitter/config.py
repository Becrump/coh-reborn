"""Every threshold the fitter uses, as named values (spec section 8).

Nothing in the fitter may use a literal tuned to one body. If a number
matters, it lives here, with a note on what it controls.
Distances are metres; angles are degrees.
"""

# ---------------------------------------------------------------- import
IMPORT = dict(
    min_height_m=1.2,            # reject bodies shorter than this after unit fix
    max_height_m=2.6,            # reject bodies taller than this
    max_triangles=400_000,       # import limit on triangle count
    weld_m=1e-5,                 # merge vertices closer than this at import (seam repair)
)

# ---------------------------------------------------------------- cages
CAGE = dict(
    body_voxel_m=0.03,           # voxel size used to build the reference body cage
    body_target_verts=2200,      # reference body cage size after decimation
    head_target_verts=1000,      # reference head cage size (face-level detail)
    head_taubin_iters=15,        # smoothing that turns the head cage into a smooth proxy
    head_cut_frac=0.5,           # head cage starts this fraction of the way from neck to head joint
    weight_smooth_iters=6,       # smoothing of cage skin weights after transfer
)

REFINE = dict(
    iterations=20,               # non-rigid ICP rounds (5.3)
    stiffness_start=60.0,        # Laplacian stiffness at round 0 (rigid-ish)
    stiffness_end=1.5,           # ... at the last round (tight fit)
    max_snap_m=0.12,             # ignore surface points further than this
    min_normal_dot=0.3,          # accept a surface point only if normals agree this much
    outlier_factor=3.0,          # reject matches further than this x median distance
    outlier_floor_m=0.01,        # ... but never reject below this distance
    head_iterations=20,          # same for the head cage
    head_stiffness_end=6.0,      # head cage stays stiffer (small concave features)
    head_max_snap_m=0.05,
)

CAGE_VALIDATION = dict(
    max_flipped_tris=0,          # cage tris whose normal reversed vs the coarse fit
    min_area_ratio=0.05,         # area / coarse area below this = collapsed
    max_collapsed_tris=4,
    max_surface_dist_m=0.03,     # cage vertex further than this from the body = bad
    max_far_verts_frac=0.02,     # fraction of cage verts allowed beyond that
    max_self_intersections=0,    # intersecting non-adjacent cage tri pairs
)

# ---------------------------------------------------------------- SDF
SDF = dict(
    body_res=128,                # coarse grid cells along the longest axis
    fine_res=112,                # fine sub-grids (head, wrists, ankles, neck)
    fine_head_box_m=0.36,        # edge length of the fine head box
    fine_joint_box_m=0.22,       # edge length of fine boxes at wrists/ankles/neck
    pad_m=0.08,                  # grid padding around the body
    surface_sample_m=0.002,      # spacing of surface samples used for distances
    exact_band_m=0.02,           # exact (BVH) distances within this band of the surface
    grad_step_m=0.002,           # central-difference step for the SDF gradient
    winding_inside=0.5,          # signed ray crossing count above this = inside
)

# ---------------------------------------------------------------- binding / fit
BIND = dict(
    k_tris=4,                    # K nearest cage triangles per item vertex (6)
    weight_power=2.0,            # blend weight = 1 / (d + eps)^p
    weight_eps_m=0.004,
)

FIT = dict(
    epsilon_m=0.003,             # gap kept between item contact side and skin
    rebuild_smooth=40.0,         # stiffness of the smoothing applied to the rebuilt displacement
    contact_band_m=0.025,        # authored distance <= this -> contact weight 1
    contact_falloff_m=0.03,      # ... falling to 0 over this extra distance
    press_rounds=6,              # press/solve rounds
    press_newton_steps=2,        # SDF projection steps per round
    press_stiffness_start=20.0,  # Laplacian stiffness of the press displacement, round 0
    press_stiffness_end=0.8,     # ... last round
    press_anchor_weight=0.02,    # how strongly non-contact verts stay where the binding put them
    min_thickness_m=0.0015,      # inner/outer layers never closer than this
    conform_max_m=0.08,          # 'conform' items snap from at most this far away
    rigid_allow_scale=True,      # rigid parts may scale uniformly with the cage
    rigid_scale_clamp=(0.8, 1.35),
    rigid_press_steps=12,
    weight_smooth_iters=3,       # smoothing of transferred skin weights
    max_influences=4,            # per-vertex bone influences after transfer
    hide_erode_rings=1,          # shrink the body hide mask by this many rings
)

# ---------------------------------------------------------------- tests
TEST = dict(
    inside_tolerance_m=0.001,    # an item vertex counts as inside past this depth
    degenerate_area_ratio=0.02,  # fitted / authored area below this = degenerate
    pass_max_penetration_m=0.004,
    pass_max_inside_frac=0.002,
)
