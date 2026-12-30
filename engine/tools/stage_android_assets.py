#!/usr/bin/env python3
"""Stage cooked Warlok Chess XR assets into engine/android/app/src/main/assets/
with hardware ASTC 6x6 KTX2 compression for Adreno 740 (Galaxy XR & PICO 4 Ultra).

Preserves full 3D mesh & animation fidelity (all 105 rigged monsters + 525 animations +
all 11 Tiles3D + Hall3D + Briefcase + 7 Opus tracks + 18 SFX + 13 OFL fonts).
"""

import concurrent.futures
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
COOKED = REPO_ROOT / "engine" / "assets_cooked"
ANDROID_ASSETS = REPO_ROOT / "engine" / "android" / "app" / "src" / "main" / "assets"

sys.path.insert(0, str(REPO_ROOT / "engine" / "tools"))
from cook_assets import encode_astc_ktx2, check_forbidden


def copy_tree_filtered(src_dir: Path, dst_dir: Path, suffixes: tuple[str, ...]) -> int:
    count = 0
    if not src_dir.exists():
        return 0
    for p in sorted(src_dir.rglob("*")):
        if not p.is_file() or p.suffix.lower() not in suffixes:
            continue
        rel = p.relative_to(src_dir)
        check_forbidden(rel.as_posix())
        dst = dst_dir / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        if not dst.exists() or dst.stat().st_mtime < p.stat().st_mtime:
            shutil.copy2(p, dst)
        count += 1
    return count


def optimize_card_portrait(src: Path, dst: Path, max_px: int = 512) -> bool:
    if dst.exists() and dst.stat().st_mtime >= src.stat().st_mtime:
        return True
    dst.parent.mkdir(parents=True, exist_ok=True)
    # Card portrait displays inside 304x250 slot on W1 card; 512px PNG keeps razor crispness at 1/8 size. The card art
    # (2026-12-04) fills the W1 face's 554 px window: 768 px keeps every pixel the face shows.
    subprocess.run(
        ["ffmpeg", "-y", "-hide_banner", "-loglevel", "error",
         "-i", str(src), "-vf", f"scale='min({max_px},iw)':'min({max_px},ih)':force_original_aspect_ratio=decrease:flags=lanczos",
         "-compression_level", "9", str(dst)],
        check=True,
    )
    return True


def main() -> None:
    ANDROID_ASSETS.mkdir(parents=True, exist_ok=True)
    stats = {"audio": 0, "fonts": 0, "loc": 0, "meshes": 0, "ktx2": 0, "portraits": 0}

    # 1. Audio (7 Opus tracks + 18 SFX WAVs), Fonts (13 OFL), Loc (zh-Hans.po)
    stats["audio"] = copy_tree_filtered(COOKED / "audio", ANDROID_ASSETS / "audio", (".wav", ".opus"))
    stats["fonts"] = copy_tree_filtered(COOKED / "fonts", ANDROID_ASSETS / "fonts", (".ttf",))
    stats["loc"]   = copy_tree_filtered(COOKED / "loc",   ANDROID_ASSETS / "loc",   (".po",))
    # 1b. The pages' art (2026-12-04): the lid, the tablet's pages and the W1 card faces paint it on the CPU (UiCanvas,
    #     FontBank::load_cpu_image), so it ships as the PNG / JPG it is, not as GPU textures.
    stats["ui_art"] = copy_tree_filtered(COOKED / "ui_art", ANDROID_ASSETS / "ui_art", (".png", ".jpg"))

    # 2. All runtime 3D .glb meshes & skeletal animations (Hall3D, Table, Briefcase, Props, Tiles3D, all 105 Monsters)
    mesh_subtrees = [
        "WarlokChessXR/Environment",
        "WarlokChess/Menu/Briefcase",
        "WarlokChess/Props",
        "WarlokChess/Terrain",          # Tiles3D and the terrain props on them (2026-12-04)
        "WarlokChess/Monsters",
        "WarlokChess/Figures",          # the statues of pieces with no rig (2026-12-04)
    ]
    for sub in mesh_subtrees:
        stats["meshes"] += copy_tree_filtered(COOKED / "meshes" / sub, ANDROID_ASSETS / "meshes" / sub, (".glb",))

    # 2b. Unreal's materials, mesh slots and the XR set level (cook_materials.py) and the sky light's HDR map.
    #     The material table says how each texture is sampled (srgb / linear / normal), which decides its KTX2 format.
    tex_kind = {}
    mat_json = COOKED / "materials.json"
    if mat_json.exists():
        shutil.copy2(mat_json, ANDROID_ASSETS / "materials.json")
        mats = json.loads(mat_json.read_text(encoding="utf-8"))
        for m in mats.get("materials", {}).values():
            for t in m.get("textures", {}).values():
                if t.get("path"):
                    tex_kind[t["path"]] = t.get("kind", "srgb")
        for lt in mats.get("level", {}).get("lights", []):
            if lt.get("cubemap"):
                src = COOKED / lt["cubemap"]
                if src.exists():
                    dst = ANDROID_ASSETS / lt["cubemap"]
                    dst.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copy2(src, dst)
                    stats["hdr"] = stats.get("hdr", 0) + 1
    stats["materials_json"] = 1 if mat_json.exists() else 0

    # 3. Runtime PBR textures -> hardware ASTC 6x6 KTX2 (mipmap chain) + crisp card portraits
    astc_jobs = []
    portrait_jobs = []

    tex_roots = [
        ("WarlokChessXR/Environment", 1024),
        ("WarlokChess/Menu", 1024),
        ("WarlokChess/Props", 1024),
        ("WarlokChess/Monsters", 1024),
        # 2026-12-04 (the visual-parity port): the statues', the board's and the highlights' materials, and the card art.
        ("WarlokChess/Figures", 1024),
        ("WarlokChess/Terrain", 1024),
        ("WarlokChess/FX", 1024),
        ("WarlokChess/CardArt", 1024),
    ]
    for sub, max_dim in tex_roots:
        src_root = COOKED / "textures" / sub
        if not src_root.exists():
            continue
        for p in sorted(src_root.rglob("*.png")):
            rel = p.relative_to(COOKED / "textures")
            check_forbidden(rel.as_posix())
            low = p.stem.lower()
            # Keep card portraits & card back as PNG for CPU UiCanvas blit
            if low.startswith("t_card_") or low == "t_brief_cardback":
                dst = ANDROID_ASSETS / "textures" / rel
                portrait_jobs.append((p, dst))
                continue
            # sRGB or linear as Unreal samples it (materials.json); the old name rule only for textures no material uses.
            kind = tex_kind.get("textures/" + rel.as_posix())
            if kind is None:
                if low.endswith("_n") or low.endswith("_normal"):
                    continue  # a normal map no material uses
                kind = "linear" if (low.endswith("_rm") or low.endswith("_r")) else "srgb"
            # Normal maps go in as plain linear RGB: astcenc's -normal mode stores X in RGB and Y in alpha, and
            # lib_scene.frag reads the normal from RG.
            is_srgb = kind == "srgb"
            dst = (ANDROID_ASSETS / "textures" / rel).with_suffix(".ktx2")
            dim = 2048 if low.startswith("lm_") else max_dim
            astc_jobs.append((p, dst, False, is_srgb, "6x6", dim))

    # The card art the W1 faces composite (WarlokArt::CardTexturePath: Art/CardsMJ, Art/Creatures, ...) and CardArt, as PNG for
    # the CPU, at most 768 px.
    art_jobs = []
    for sub in ("WarlokChess/Art", "WarlokChess/CardArt"):
        src_root = COOKED / "textures" / sub
        if not src_root.exists():
            continue
        for p in sorted(src_root.rglob("*.png")):
            rel = p.relative_to(COOKED / "textures")
            check_forbidden(rel.as_posix())
            art_jobs.append((p, ANDROID_ASSETS / "textures" / rel))

    print(f"Staging Android assets: {len(astc_jobs)} ASTC 6x6 KTX2 textures + {len(portrait_jobs)} card portraits + {len(art_jobs)} card art...")
    with concurrent.futures.ThreadPoolExecutor(max_workers=os.cpu_count() or 8) as ex:
        futs_k = [ex.submit(encode_astc_ktx2, *j) for j in astc_jobs]
        futs_p = [ex.submit(optimize_card_portrait, a, b) for a, b in portrait_jobs]
        futs_a = [ex.submit(optimize_card_portrait, a, b, 768) for a, b in art_jobs]
        for f in concurrent.futures.as_completed(futs_k):
            if f.result():
                stats["ktx2"] += 1
        for f in concurrent.futures.as_completed(futs_p):
            if f.result():
                stats["portraits"] += 1
        stats["card_art"] = 0
        for f in concurrent.futures.as_completed(futs_a):
            if f.result():
                stats["card_art"] += 1

    # Final license audit
    for p in ANDROID_ASSETS.rglob("*"):
        if p.is_file():
            check_forbidden(str(p.relative_to(ANDROID_ASSETS)))

    (ANDROID_ASSETS / "android_manifest_audit.json").write_text(
        json.dumps({"license_audit": "CLEAN_ZERO_FAB_ZERO_UE_EULA", "stats": stats}, indent=2),
        encoding="utf-8",
    )
    print("WARLOK_ANDROID_ASSETS_READY", json.dumps(stats))


if __name__ == "__main__":
    main()
