"""Cook Unreal's materials, mesh slots and the XR set level for the native engine (2026-12-04).

    python3 engine/tools/cook_materials.py

Reads  engine/assets_raw/materials_export.json   (Tools/export_engine_materials.py, run in the Unreal editor)
Writes engine/assets_cooked/materials.json:
  materials   by Unreal path: the base material's name (the engine's shader family), blend mode, shading model,
              two-sided, mask clip, and every parameter. Texture parameters become cooked paths ("textures/...png",
              or "" for white) with their sampling (srgb / normal / linear).
  mesh_sockets / mesh_bounds_ue  by cooked mesh path: Unreal sockets (cm, quaternion, scale) and local bounds (cm), in
              Unreal's mesh space, for parts the engine composes like Unreal does (the briefcase).
  mesh_slot_names  by cooked mesh path: each slot's Unreal name (Top, Trim, Body, Feature...), as mesh_slots orders them.
  mesh_slots  by cooked mesh path ("meshes/...glb"): the material of each glTF primitive. Unreal's glTF exporter
              writes one primitive per material slot, in slot order (all 334 exported meshes have as many
              primitives as slots), so primitive i uses slot i.
  level       the XR_Tabletop actors already placed in engine space: each static mesh component's 4x4 model matrix
              (column-major), its materials after overrides, and the lights, sky light and post-process volume.

Engine space: metres, Y up, right-handed, the tracking floor at y = 0, the board centre at x = z = 0, the player on +z
looking down -z. Unreal's level is in uu (Z up, left-handed) at WorldToMeters uu a metre, which the XR game mode sets
from the board's width (WarlokXRGameMode; the desk preview's log: "XR pawn placed: origin X=0 Y=-1522.5 Z=-1530.3,
world-to-meters 2030 (board 40 cm wide at 76 cm table height)"). So for a point in uu:

    engine = R * (p - (0, 0, FLOOR_Z_UU)) / WORLD_TO_METERS,   R (x, y, z) = (-x, z, -y)

and a glTF mesh vertex is (x, z, y) / 100 of the Unreal vertex (the exporter's axes, cm to m).
"""

import json
import math
import os
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
RAW = REPO / "engine" / "assets_raw"
COOKED = REPO / "engine" / "assets_cooked"

WORLD_TO_METERS = 2030.0   # uu per metre at warlok.XR.BoardWidthCm 40 (7 tiles x 116 uu = 0.40 m)
FLOOR_Z_UU = -1530.3       # the tracking floor under the seat (board top 12.5 uu - 0.76 m x 2030)

WHITE_TEXTURES = {"/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture", ""}
NORMAL_DEFAULTS = {"/Engine/EngineMaterials/DefaultNormal.DefaultNormal", "/Engine/EngineMaterials/FlatNormal.FlatNormal"}


def strip_obj(path):
    """'/Game/A/B/T_X.T_X' -> 'A/B/T_X'"""
    p = path.split(".")[0]
    return p[len("/Game/"):] if p.startswith("/Game/") else p


def cooked_texture(path, info):
    if path in WHITE_TEXTURES:
        return {"path": "", "kind": "white"}
    if path in NORMAL_DEFAULTS:
        return {"path": "", "kind": "flat_normal"}
    if not path.startswith("/Game/"):
        return {"path": "", "kind": "white", "missing": path}
    rel = strip_obj(path)
    kind = "srgb"
    comp = (info or {}).get("compression", "")
    if comp == "TC_NORMALMAP":
        kind = "normal"
    elif not (info or {}).get("srgb", True) or comp in ("TC_MASKS", "TC_GRAYSCALE", "TC_HDR_COMPRESSED", "TC_HDR"):
        kind = "linear"
    for ext in (".png", ".hdr", ".tga"):
        f = COOKED / "textures" / (rel + ext)
        if f.exists():
            out = {"path": "textures/" + rel + ext, "kind": kind}
            ax = (info or {}).get("address_x", "")
            if ax and ax != "TA_WRAP":
                out["address"] = ax
            return out
    return {"path": "", "kind": "white", "missing": path}


def cook_material(m, textures):
    base = m["base"].split(".")[-1] if m["base"] else ""
    out = {
        "family": base,
        "blend": m["blend_mode"].replace("BLEND_", "").lower(),
        "shading": m["shading_model"].replace("MSM_", "").lower(),
        "two_sided": m["two_sided"],
        "mask_clip": round(m.get("opacity_mask_clip", 0.3333), 4),
        "scalars": m["scalars"],
        "vectors": m["vectors"],
        "statics": m.get("statics", {}),
        "textures": {},
    }
    for k, v in m["textures"].items():
        out["textures"][k] = cooked_texture(v, textures.get(v))
    return out


# ------------------------------------------------------------------------------------------------- transforms

def mat_mul(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(4)) for j in range(4)] for i in range(4)]


def ue_world_matrix(t):
    """Unreal FTransform (loc uu, quat xyzw, scale) as a row-major 4x4 acting on column vectors."""
    x, y, z, w = t["quat"]
    sx, sy, sz = t["scale"]
    r = [
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
    ]
    tx, ty, tz = t["loc"]
    return [
        [r[0][0] * sx, r[0][1] * sy, r[0][2] * sz, tx],
        [r[1][0] * sx, r[1][1] * sy, r[1][2] * sz, ty],
        [r[2][0] * sx, r[2][1] * sy, r[2][2] * sz, tz],
        [0, 0, 0, 1],
    ]


# uu world -> engine metres: R (x, y, z) = (-x, z, -y), less the floor, over WorldToMeters
_K = 1.0 / WORLD_TO_METERS
TO_ENGINE = [
    [-_K, 0, 0, 0],
    [0, 0, _K, -FLOOR_Z_UU * _K],
    [0, -_K, 0, 0],
    [0, 0, 0, 1],
]
# glTF mesh metres -> Unreal mesh cm: (x, z, y) * 100 (the swap is its own inverse)
FROM_GLTF = [
    [100, 0, 0, 0],
    [0, 0, 100, 0],
    [0, 100, 0, 0],
    [0, 0, 0, 1],
]


def engine_model(t):
    m = mat_mul(mat_mul(TO_ENGINE, ue_world_matrix(t)), FROM_GLTF)
    return [round(m[r][c], 7) for c in range(4) for r in range(4)]  # column-major for glm


def engine_point(loc):
    x, y, z = loc
    return [round(-x * _K, 5), round((z - FLOOR_Z_UU) * _K, 5), round(-y * _K, 5)]


def engine_dir(t, axis=(1.0, 0.0, 0.0)):
    m = ue_world_matrix({"loc": [0, 0, 0], "quat": t["quat"], "scale": [1, 1, 1]})
    d = [sum(m[i][j] * axis[j] for j in range(3)) for i in range(3)]
    e = [-d[0], d[2], -d[1]]
    n = math.sqrt(sum(v * v for v in e)) or 1.0
    return [round(v / n, 6) for v in e]


def srgb_to_linear(c):
    c = c / 255.0
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def cook_light(c):
    col = c.get("color", [255, 255, 255, 255])
    lin = [round(srgb_to_linear(v), 5) for v in col[:3]]
    out = {"class": c["class"], "pos": engine_point(c["world"]["loc"]), "dir": engine_dir(c["world"]),
           "color": lin, "intensity": c.get("intensity", 0.0), "units": c.get("intensity_units", ""),
           "cast_shadows": c.get("cast_shadows", False), "visible": c["visible"] and not c["hidden_in_game"]}
    if "attenuation_radius" in c:
        out["radius_m"] = round(c["attenuation_radius"] * _K, 5)
        # Unreal measures falloff in uu as if 1 uu were 1 cm, so a candela source lights 1 engine metre away like a
        # source WorldToMeters/100 m away: the engine's I at 1 m.
        out["intensity_1m"] = round(c.get("intensity", 0.0) * (100.0 * _K) ** 2, 6)
    for k in ("inner_cone_angle", "outer_cone_angle", "source_radius", "use_inverse_squared_falloff",
              "light_falloff_exponent", "source_type", "cubemap", "lower_hemisphere_is_black"):
        if k in c:
            out[k] = c[k]
    if out.get("cubemap"):
        out["cubemap"] = cooked_texture(out["cubemap"], None)["path"]
    return out


def main():
    src = json.loads((RAW / "materials_export.json").read_text(encoding="utf-8"))
    textures = src.get("textures", {})
    mats = {p: cook_material(m, textures) for p, m in src["materials"].items()}

    mesh_slots = {}
    mesh_slot_names = {}
    mesh_sockets = {}
    mesh_bounds = {}
    warn = []
    for m in src["meshes"]:
        rel = "meshes/" + strip_obj(m["path"]) + ".glb"
        if not (COOKED / rel).exists():
            continue
        mesh_slots[rel] = [s["material"] for s in m["slots"]]
        mesh_slot_names[rel] = [s.get("name", "") for s in m["slots"]]
        # Sockets and bounds stay in Unreal's mesh space (cm, Z up): the case composes its parts there, as BriefcaseMenu does.
        if m.get("sockets"):
            mesh_sockets[rel] = m["sockets"]
        if m.get("bounds"):
            mesh_bounds[rel] = m["bounds"]
        for s in m["slots"]:
            if s["material"] and s["material"] not in mats:
                warn.append("no material record: %s (%s)" % (s["material"], rel))

    level = {"path": src["level_path"], "world_to_meters": WORLD_TO_METERS, "floor_z_uu": FLOOR_Z_UU,
             "meshes": [], "lights": [], "post_process": []}
    for a in src["level"]["actors"]:
        if "post_process" in a:
            level["post_process"].append(a["post_process"])
        for c in a["components"]:
            if "mesh" in c:
                rel = "meshes/" + strip_obj(c["mesh"]) + ".glb"
                level["meshes"].append({
                    "actor": a["label"], "mesh": rel, "model": engine_model(c["world"]),
                    "materials": c.get("materials", []), "cast_shadow": c.get("cast_shadow", True),
                    "visible": c["visible"] and not c["hidden_in_game"] and not a["hidden_in_game"]})
                for mp in c.get("materials", []):
                    if mp and mp not in mats:
                        warn.append("no material record: %s (level %s)" % (mp, a["label"]))
            elif "intensity" in c:
                lt = cook_light(c)
                lt["actor"] = a["label"]
                level["lights"].append(lt)

    missing_tex = sorted({t["missing"] for m in mats.values() for t in m["textures"].values() if "missing" in t})
    out = {"schema": 1, "materials": mats, "mesh_slots": mesh_slots, "mesh_slot_names": mesh_slot_names, "mesh_sockets": mesh_sockets,
           "mesh_bounds_ue": mesh_bounds, "level": level,
           "warnings": warn[:200], "missing_textures": missing_tex}
    (COOKED / "materials.json").write_text(json.dumps(out, indent=1), encoding="utf-8")
    print("materials.json: %d materials, %d meshes, %d level meshes, %d lights, %d warnings, %d missing textures" % (
        len(mats), len(mesh_slots), len(level["meshes"]), len(level["lights"]), len(warn), len(missing_tex)))
    for w in warn[:10]:
        print("  warn:", w)
    for t in missing_tex[:20]:
        print("  missing texture:", t)


if __name__ == "__main__":
    main()
