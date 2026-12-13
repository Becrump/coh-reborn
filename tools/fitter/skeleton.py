"""Canonical skeleton: the landmarks every body must provide (spec 5.1).

A body's rig is mapped onto these joints by bone NAME CONVENTION (MetaHuman /
UE4 / Mixamo-style), never by per-body tables. The spine is found from the
hierarchy, so conventions that number their spine bones in opposite orders
(Meshy's Spine02 is the lowest, Mixamo's Spine is) both work.
"""
import numpy as np

SIDES = ("l", "r")

# canonical joint -> accepted bone names (lower case, any prefix like
# 'mixamorig:' stripped). {s}=l/r, {S}=Left/Right.
JOINT_ALIASES = {
    "pelvis": ["pelvis", "hips"],
    "neck": ["neck_01", "neck"],
    "head": ["head"],
    "clavicle_{s}": ["clavicle_{s}", "{S}shoulder"],
    "upperarm_{s}": ["upperarm_{s}", "{S}arm"],
    "lowerarm_{s}": ["lowerarm_{s}", "{S}forearm"],
    "hand_{s}": ["hand_{s}", "{S}hand"],
    "thigh_{s}": ["thigh_{s}", "{S}upleg"],
    "calf_{s}": ["calf_{s}", "{S}leg"],
    "foot_{s}": ["foot_{s}", "{S}foot"],
    "ball_{s}": ["ball_{s}", "{S}toebase"],
}

# canonical bones: (name, start joint, end joint, parent bone)
BONES = [
    ("pelvis", "pelvis", "spine_base", None),
    ("spine", "spine_base", "neck", "pelvis"),
    ("neck", "neck", "head", "spine"),
    ("head", "head", "head_top", "neck"),
]
for _s in SIDES:
    BONES += [
        (f"clav_{_s}", f"clavicle_{_s}", f"upperarm_{_s}", "spine"),
        (f"uparm_{_s}", f"upperarm_{_s}", f"lowerarm_{_s}", f"clav_{_s}"),
        (f"loarm_{_s}", f"lowerarm_{_s}", f"hand_{_s}", f"uparm_{_s}"),
        (f"hand_{_s}", f"hand_{_s}", f"hand_tip_{_s}", f"loarm_{_s}"),
        (f"thigh_{_s}", f"thigh_{_s}", f"calf_{_s}", "pelvis"),
        (f"calf_{_s}", f"calf_{_s}", f"foot_{_s}", f"thigh_{_s}"),
        (f"foot_{_s}", f"foot_{_s}", f"ball_{_s}", f"calf_{_s}"),
    ]
BONE_NAMES = [b[0] for b in BONES]
BONE_INDEX = {n: i for i, n in enumerate(BONE_NAMES)}
# the bone that "owns" each rig joint: rig bones below that joint map to it
JOINT_TO_BONE = {b[1]: b[0] for b in BONES}
JOINT_TO_BONE["ball_l"] = "foot_l"
JOINT_TO_BONE["ball_r"] = "foot_r"


def _norm(name):
    n = name.lower()
    if ":" in n:
        n = n.split(":")[-1]
    return n


def expand_aliases():
    out = {}
    for j, names in JOINT_ALIASES.items():
        if "{s}" in j:
            for s, S in (("l", "left"), ("r", "right")):
                out[j.format(s=s)] = [a.format(s=s, S=S) for a in names]
        else:
            out[j] = names
    return out


def map_rig(bone_parent):
    """bone_parent: {bone_name: parent_name or None} in rig order.
    Returns ({canonical_joint: rig_bone}, [missing joints])."""
    norm = {_norm(b): b for b in bone_parent}
    found, missing = {}, []
    for j, names in expand_aliases().items():
        hit = next((norm[a] for a in names if a in norm), None)
        if hit is None:
            missing.append(j)
        else:
            found[j] = hit
    # spine_base: the child of the pelvis that leads to the neck
    if "pelvis" in found and "neck" in found:
        chain = []
        b = found["neck"]
        while b is not None and b != found["pelvis"]:
            chain.append(b)
            b = bone_parent.get(b)
        if b == found["pelvis"] and len(chain) >= 2:
            found["spine_base"] = chain[-1]
        else:
            missing.append("spine_base")
    else:
        missing.append("spine_base")
    return found, missing


def rig_bone_to_canonical(bone_parent, joint_map):
    """Every rig bone -> canonical bone index, by walking up to the nearest
    ancestor that is a mapped joint bone. Unmapped roots go to the pelvis."""
    owner = {}
    for j, rb in joint_map.items():
        if j in JOINT_TO_BONE:
            owner[rb] = BONE_INDEX[JOINT_TO_BONE[j]]
    out = {}
    for b in bone_parent:
        x = b
        while x is not None and x not in owner:
            x = bone_parent.get(x)
        out[b] = owner[x] if x is not None else BONE_INDEX["pelvis"]
    return out


def rot_between(a, b):
    """Minimal rotation matrix taking direction a to direction b."""
    a = a / np.linalg.norm(a)
    b = b / np.linalg.norm(b)
    v = np.cross(a, b)
    c = float(np.dot(a, b))
    if c < -0.999999:
        axis = np.cross(a, [1, 0, 0])
        if np.linalg.norm(axis) < 1e-6:
            axis = np.cross(a, [0, 1, 0])
        axis /= np.linalg.norm(axis)
        return axis_angle(axis, np.pi)
    vx = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]])
    return np.eye(3) + vx + vx @ vx * (1.0 / (1.0 + c))


def axis_angle(axis, ang):
    axis = np.asarray(axis, float)
    axis = axis / np.linalg.norm(axis)
    x, y, z = axis
    c, s, C = np.cos(ang), np.sin(ang), 1 - np.cos(ang)
    return np.array([[c + x * x * C, x * y * C - z * s, x * z * C + y * s],
                     [y * x * C + z * s, c + y * y * C, y * z * C - x * s],
                     [z * x * C - y * s, z * y * C + x * s, c + z * z * C]])


def lbs(V, W, mats):
    """Linear blend skinning. V (n,3), W (n,B), mats (B,4,4)."""
    Vh = np.c_[V, np.ones(len(V))]
    out = np.zeros_like(V)
    for b in range(W.shape[1]):
        w = W[:, b]
        nz = w > 0
        if not nz.any():
            continue
        out[nz] += w[nz, None] * (Vh[nz] @ mats[b].T)[:, :3]
    return out


def T(p):
    m = np.eye(4)
    m[:3, 3] = p
    return m


def R4(r):
    m = np.eye(4)
    m[:3, :3] = r
    return m
