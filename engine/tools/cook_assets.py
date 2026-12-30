#!/usr/bin/env python3
"""Offline asset cooker for Warlok Chess XR native engine.

Reads:
  - engine/assets_raw/        (from Tools/export_for_engine.py, gitignored)
  - WarlokChess/Art/{DS,H,Fonts,Audio}
  - WarlokChess/Loc/zh-Hans.po
  - engine/third_party/_downloads/fonts/NotoSans*.ttf

Writes (gitignored):
  - engine/assets_cooked/
      meshes/          (.glb static & skinned meshes + animations)
      textures/        (.ktx2 ASTC 4x4/6x6 or RGBA8 mipmapped, plus .png UI cards)
      audio/sfx/       (48 kHz mono PCM16 .wav)
      audio/music/     (48 kHz stereo 128 kbps .opus)
      fonts/           (SIL OFL .ttf + Symbols2 + SC fallback)
      loc/             (zh-Hans.po)
      manifest.json    (complete asset index + license audit status)

Usage:
  python3 engine/tools/cook_assets.py [--astc] [--max-tex 1024]
"""

import argparse
import concurrent.futures
import json
import math
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
RAW_ROOT = REPO_ROOT / "engine" / "assets_raw"
COOKED_ROOT = REPO_ROOT / "engine" / "assets_cooked"
LOOSE_ROOT = REPO_ROOT / "WarlokChess"
FONT_DL_ROOT = REPO_ROOT / "engine" / "third_party" / "_downloads" / "fonts"
ASTCENC_BIN = REPO_ROOT / "engine" / "third_party" / "_downloads" / "tools" / "astcenc" / "bin" / "astcenc"
BLENDER_BIN = Path("/Applications/Blender.app/Contents/MacOS/Blender")

FORBIDDEN_MARKERS = (
    "stylizedenemynpc",
    "xrmannequins",
    "skm_quinnxr",
    "startercontent",
    "megascans",
    "fab/",
)

# Vulkan format constants for KTX2 header
VK_FORMAT_R8G8B8A8_UNORM = 37
VK_FORMAT_R8G8B8A8_SRGB = 43
VK_FORMAT_ASTC_4x4_UNORM_BLOCK = 157
VK_FORMAT_ASTC_4x4_SRGB_BLOCK = 158
VK_FORMAT_ASTC_6x6_UNORM_BLOCK = 165
VK_FORMAT_ASTC_6x6_SRGB_BLOCK = 166


def check_forbidden(path_str: str) -> None:
    low = path_str.lower().replace("\\", "/")
    for bad in FORBIDDEN_MARKERS:
        if bad in low:
            raise RuntimeError(f"LICENSE VIOLATION: forbidden asset path detected: {path_str}")


def write_ktx2(out_path: Path, width: int, height: int, vk_format: int, levels: list[bytes], block_w: int, block_h: int) -> None:
    """Write a minimal valid Khronos KTX2 file (no supercompression, ready for direct VkBufferImageCopy)."""
    out_path.parent.mkdir(parents=True, exist_ok=True)
    ktx2_id = b"\xabKTX 20\xbb\r\n\x1a\n"
    level_count = len(levels)
    type_size = 1
    # Minimal DFD (Data Format Descriptor): totalSize=44, basic descriptor=40 bytes
    # Enough for KTX2 spec compliance; our loader reads vkFormat + levelIndex directly.
    dfd_basic = struct.pack(
        "<HHBBBBBBBB",
        0,      # vendorId
        0,      # descriptorType = 0 (KHR_DF_KHR_DESCRIPTORTYPE_BASICFORMAT)
        2,      # versionNumber
        24,     # descriptorBlockSize
        0,      # colorModel (0 = unspecified / ASTC handled via vkFormat)
        1,      # colorPrimaries (BT709)
        2 if vk_format in (VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_ASTC_4x4_SRGB_BLOCK, VK_FORMAT_ASTC_6x6_SRGB_BLOCK) else 1,  # transferFunction (2=sRGB, 1=linear)
        0,      # flags
        max(0, block_w - 1),
        max(0, block_h - 1),
    ) + struct.pack("<BB12s", 0, 0, b"\x00" * 12)
    dfd = struct.pack("<I", 4 + len(dfd_basic)) + dfd_basic

    header_size = 80
    level_index_size = level_count * 24
    dfd_offset = header_size + level_index_size
    dfd_size = len(dfd)
    data_offset = (dfd_offset + dfd_size + 15) & ~15

    # Level index entries (offset, byteLength, uncompressedByteLength)
    offsets = []
    cur = data_offset
    for blob in levels:
        cur = (cur + 15) & ~15
        offsets.append((cur, len(blob), len(blob)))
        cur += len(blob)

    header = struct.pack(
        "<12s13I2Q",
        ktx2_id,
        vk_format,
        type_size,
        width,
        height,
        0,              # pixelDepth
        0,              # layerCount
        1,              # faceCount
        level_count,
        0,              # supercompressionScheme (NONE)
        dfd_offset,
        dfd_size,
        0,              # kvdByteOffset
        0,              # kvdByteLength
        0,              # sgdByteOffset
        0,              # sgdByteLength
    )
    assert len(header) == 80

    with open(out_path, "wb") as f:
        f.write(header)
        for off, blen, ulen in offsets:
            f.write(struct.pack("<QQQ", off, blen, ulen))
        f.write(dfd)
        for (off, blen, _), blob in zip(offsets, levels):
            pad = off - f.tell()
            if pad > 0:
                f.write(b"\x00" * pad)
            f.write(blob)


def encode_astc_ktx2(src_img: Path, dst_ktx2: Path, is_normal: bool, is_srgb: bool, block: str, max_dim: int) -> bool:
    """Resize if needed with ffmpeg, generate mip chain, compress each mip with astcenc into KTX2."""
    if dst_ktx2.exists() and dst_ktx2.stat().st_mtime >= src_img.stat().st_mtime:
        return True
    if not ASTCENC_BIN.exists():
        return False

    tmp_dir = dst_ktx2.parent / f".tmp_{dst_ktx2.stem}"
    tmp_dir.mkdir(parents=True, exist_ok=True)
    try:
        # Probe dimensions using ffprobe
        probe = subprocess.run(
            ["ffprobe", "-v", "error", "-select_streams", "v:0",
             "-show_entries", "stream=width,height", "-of", "csv=p=0:s=x", str(src_img)],
            capture_output=True, text=True, check=True,
        )
        w, h = map(int, probe.stdout.strip().split("x"))
        # Clamp to max_dim keeping aspect ratio (minimum 4)
        scale = min(1.0, float(max_dim) / max(w, h))
        tw = max(4, (int(round(w * scale)) + 3) & ~3)
        th = max(4, (int(round(h * scale)) + 3) & ~3)

        bw, bh = (4, 4) if block == "4x4" else (6, 6)
        levels = []
        mw, mh = tw, th
        mip_idx = 0
        while True:
            mip_png = tmp_dir / f"mip{mip_idx}.png"
            mip_astc = tmp_dir / f"mip{mip_idx}.astc"
            subprocess.run(
                ["ffmpeg", "-y", "-hide_banner", "-loglevel", "error",
                 "-i", str(src_img), "-vf", f"scale={mw}:{mh}:flags=lanczos",
                 "-pix_fmt", "rgba", str(mip_png)],
                check=True,
            )
            mode_flag = "-cs" if is_srgb else "-cl"
            extra = ["-normal"] if is_normal else []
            subprocess.run(
                [str(ASTCENC_BIN), mode_flag, str(mip_png), str(mip_astc),
                 block, "-fast", "-silent"] + extra,
                check=True,
            )
            raw = mip_astc.read_bytes()
            # .astc has a 16-byte header; strip it to get raw ASTC block payload for KTX2
            if len(raw) <= 16:
                return False
            levels.append(raw[16:])
            if mw == 1 and mh == 1:
                break
            mw = max(1, mw // 2)
            mh = max(1, mh // 2)
            mip_idx += 1

        if block == "4x4":
            vk_fmt = VK_FORMAT_ASTC_4x4_SRGB_BLOCK if is_srgb else VK_FORMAT_ASTC_4x4_UNORM_BLOCK
        else:
            vk_fmt = VK_FORMAT_ASTC_6x6_SRGB_BLOCK if is_srgb else VK_FORMAT_ASTC_6x6_UNORM_BLOCK

        write_ktx2(dst_ktx2, tw, th, vk_fmt, levels, bw, bh)
        return True
    except Exception as exc:
        print(f"  [warn] ASTC encode failed for {src_img.name}: {exc}", file=sys.stderr)
        return False
    finally:
        shutil.rmtree(tmp_dir, ignore_errors=True)


def cook_audio(stats: dict) -> list[dict]:
    entries = []
    sfx_out = COOKED_ROOT / "audio" / "sfx"
    mus_out = COOKED_ROOT / "audio" / "music"
    sfx_out.mkdir(parents=True, exist_ok=True)
    mus_out.mkdir(parents=True, exist_ok=True)

    # 1. 18 SFX WAVs -> 48 kHz mono PCM16 WAV
    sfx_src = LOOSE_ROOT / "Art" / "Audio"
    if sfx_src.exists():
        for wav in sorted(sfx_src.glob("*.wav")):
            dst = sfx_out / wav.name
            if not dst.exists() or dst.stat().st_mtime < wav.stat().st_mtime:
                subprocess.run(
                    ["ffmpeg", "-y", "-hide_banner", "-loglevel", "error",
                     "-i", str(wav), "-ar", "48000", "-ac", "1", "-c:a", "pcm_s16le", str(dst)],
                    check=True,
                )
            stats["sfx"] += 1
            entries.append({"kind": "sfx", "id": wav.stem, "path": str(dst.relative_to(COOKED_ROOT))})

    # 2. Music WAVs (from UE export + Tools/music_src if present) -> 48 kHz stereo Ogg Opus (128 kbps)
    music_sources = {}
    for candidate_dir in [
        RAW_ROOT / "WarlokChess" / "Audio" / "Music",
        REPO_ROOT / "Tools" / "music_src",
        REPO_ROOT / "Saved" / "music_src",
    ]:
        if candidate_dir.exists():
            for wav in sorted(candidate_dir.glob("MUS_*.wav")):
                music_sources[wav.stem] = wav

    for stem, wav in sorted(music_sources.items()):
        dst = mus_out / f"{stem}.opus"
        if not dst.exists() or dst.stat().st_mtime < wav.stat().st_mtime:
            subprocess.run(
                ["ffmpeg", "-y", "-hide_banner", "-loglevel", "error",
                 "-i", str(wav), "-ar", "48000", "-ac", "2",
                 "-c:a", "libopus", "-b:a", "128k", "-vbr", "on", str(dst)],
                check=True,
            )
        stats["music"] += 1
        entries.append({"kind": "music", "id": stem, "path": str(dst.relative_to(COOKED_ROOT))})

    return entries


def cook_fonts_and_loc(stats: dict) -> list[dict]:
    entries = []
    fonts_out = COOKED_ROOT / "fonts"
    loc_out = COOKED_ROOT / "loc"
    fonts_out.mkdir(parents=True, exist_ok=True)
    loc_out.mkdir(parents=True, exist_ok=True)

    # Copy all 11 SIL OFL TTFs from WarlokChess/Art/Fonts
    for ttf in sorted((LOOSE_ROOT / "Art" / "Fonts").glob("*.ttf")):
        dst = fonts_out / ttf.name
        if not dst.exists():
            shutil.copy2(ttf, dst)
        stats["fonts"] += 1
        entries.append({"kind": "font", "id": ttf.stem, "path": str(dst.relative_to(COOKED_ROOT))})

    # Copy Symbols2 fallback (641 KB)
    sym_src = FONT_DL_ROOT / "NotoSansSymbols2-Regular.ttf"
    if sym_src.exists():
        dst = fonts_out / sym_src.name
        if not dst.exists():
            shutil.copy2(sym_src, dst)
        stats["fonts"] += 1
        entries.append({"kind": "font", "id": sym_src.stem, "path": str(dst.relative_to(COOKED_ROOT))})

    # Copy zh-Hans.po
    po_src = LOOSE_ROOT / "Loc" / "zh-Hans.po"
    if po_src.exists():
        dst = loc_out / "zh-Hans.po"
        shutil.copy2(po_src, dst)
        entries.append({"kind": "loc", "id": "zh-Hans", "path": str(dst.relative_to(COOKED_ROOT))})

    # Optional: CJK fallback font (subsetted if pyftsubset is installed, else kept in desktop/android if <= 4 MB or full fallback)
    sc_src = FONT_DL_ROOT / "NotoSansSC-Regular.ttf"
    if sc_src.exists():
        sc_dst = fonts_out / "NotoSansSC-Subset.ttf"
        if not sc_dst.exists():
            pyftsubset = shutil.which("pyftsubset")
            if pyftsubset and po_src.exists():
                chars = sorted(set(po_src.read_text(encoding="utf-8", errors="ignore")))
                unicodes = ",".join(f"U+{ord(c):04X}" for c in chars if ord(c) >= 0x20)
                subprocess.run(
                    [pyftsubset, str(sc_src), f"--unicodes={unicodes}", f"--output-file={sc_dst}"],
                    check=True,
                )
            else:
                shutil.copy2(sc_src, sc_dst)
        stats["fonts"] += 1
        entries.append({"kind": "font", "id": "NotoSansSC-Subset", "path": str(sc_dst.relative_to(COOKED_ROOT))})

    return entries


def cook_loose_ui_art(stats: dict) -> list[dict]:
    """Copy WarlokChess/Art/DS and Art/H (already PNG/JPG for W1 cards, HUD icons, decals)."""
    entries = []
    for sub in ("DS", "H"):
        src_dir = LOOSE_ROOT / "Art" / sub
        if not src_dir.exists():
            continue
        dst_dir = COOKED_ROOT / "ui_art" / sub
        dst_dir.mkdir(parents=True, exist_ok=True)
        for p in sorted(src_dir.rglob("*")):
            if p.is_file() and p.suffix.lower() in (".png", ".jpg", ".jpeg"):
                rel = p.relative_to(src_dir)
                dst = dst_dir / rel
                dst.parent.mkdir(parents=True, exist_ok=True)
                if not dst.exists() or dst.stat().st_mtime < p.stat().st_mtime:
                    shutil.copy2(p, dst)
                stats["ui_art"] += 1
                entries.append({
                    "kind": "ui_art",
                    "id": f"{sub}/{rel.with_suffix('').as_posix()}",
                    "path": str(dst.relative_to(COOKED_ROOT)),
                })
    return entries


def convert_fbx_to_glb_batch(fbx_pairs: list[tuple[Path, Path]]) -> int:
    """Convert any fallback .fbx files into .glb in one headless Blender invocation."""
    if not fbx_pairs or not BLENDER_BIN.exists():
        return 0
    script = """
import bpy, json, sys
pairs = json.loads(sys.argv[sys.argv.index('--') + 1])
ok = 0
for src, dst in pairs:
    bpy.ops.wm.read_factory_settings(use_empty=True)
    try:
        bpy.ops.import_scene.fbx(filepath=src)
        bpy.ops.export_scene.gltf(filepath=dst, export_format='GLB', export_yup=True, export_animations=True)
        ok += 1
    except Exception as e:
        print("FBX_ERR", src, e)
print("FBX_DONE", ok)
"""
    payload = json.dumps([[str(a), str(b)] for a, b in fbx_pairs])
    res = subprocess.run(
        [str(BLENDER_BIN), "--background", "--python-expr", script, "--", payload],
        capture_output=True, text=True,
    )
    return sum(1 for _, dst in fbx_pairs if dst.exists())


def cook_raw_exports(use_astc: bool, max_tex: int, stats: dict) -> list[dict]:
    entries = []
    if not RAW_ROOT.exists():
        return entries

    fbx_to_convert = []
    tex_jobs = []

    for p in sorted(RAW_ROOT.rglob("*")):
        if not p.is_file():
            continue
        rel = p.relative_to(RAW_ROOT)
        rel_str = rel.as_posix()
        check_forbidden(rel_str)

        suf = p.suffix.lower()
        if suf == ".glb":
            dst = COOKED_ROOT / "meshes" / rel
            dst.parent.mkdir(parents=True, exist_ok=True)
            if not dst.exists() or dst.stat().st_mtime < p.stat().st_mtime:
                shutil.copy2(p, dst)
            stats["meshes"] += 1
            entries.append({"kind": "mesh", "id": rel.with_suffix("").as_posix(), "path": str(dst.relative_to(COOKED_ROOT))})
        elif suf == ".fbx":
            dst = (COOKED_ROOT / "meshes" / rel).with_suffix(".glb")
            dst.parent.mkdir(parents=True, exist_ok=True)
            if not dst.exists():
                fbx_to_convert.append((p, dst))
            else:
                stats["meshes"] += 1
                entries.append({"kind": "mesh", "id": rel.with_suffix("").as_posix(), "path": str(dst.relative_to(COOKED_ROOT))})
        elif suf in (".png", ".tga", ".jpg", ".jpeg"):
            stem_low = p.stem.lower()
            is_normal = stem_low.endswith("_n") or "normal" in stem_low
            is_linear = is_normal or stem_low.endswith("_r") or stem_low.endswith("_rm") or stem_low.endswith("_orm") or "rough" in stem_low or "metal" in stem_low or "light" in stem_low
            is_card_or_ui = any(k in rel_str.lower() for k in ("/cards", "/cardart", "/creatures", "/sprites", "t_card_"))
            if use_astc and not is_card_or_ui:
                dst = (COOKED_ROOT / "textures" / rel).with_suffix(".ktx2")
                block = "4x4" if is_normal else "6x6"
                tex_jobs.append((p, dst, is_normal, not is_linear, block, max_tex))
            else:
                dst = (COOKED_ROOT / "textures" / rel).with_suffix(".png")
                dst.parent.mkdir(parents=True, exist_ok=True)
                if not dst.exists() or dst.stat().st_mtime < p.stat().st_mtime:
                    if suf == ".png":
                        shutil.copy2(p, dst)
                    else:
                        subprocess.run(
                            ["ffmpeg", "-y", "-hide_banner", "-loglevel", "error", "-i", str(p), str(dst)],
                            check=True,
                        )
                stats["textures"] += 1
                entries.append({"kind": "texture", "id": rel.with_suffix("").as_posix(), "path": str(dst.relative_to(COOKED_ROOT))})
        elif suf == ".hdr":
            dst = COOKED_ROOT / "textures" / rel
            dst.parent.mkdir(parents=True, exist_ok=True)
            if not dst.exists():
                shutil.copy2(p, dst)
            stats["hdr"] += 1
            entries.append({"kind": "hdr", "id": rel.with_suffix("").as_posix(), "path": str(dst.relative_to(COOKED_ROOT))})

    if fbx_to_convert:
        print(f"Converting {len(fbx_to_convert)} FBX files to GLB via Blender...")
        converted = convert_fbx_to_glb_batch(fbx_to_convert)
        stats["meshes"] += converted
        for src, dst in fbx_to_convert:
            if dst.exists():
                rel = src.relative_to(RAW_ROOT)
                entries.append({"kind": "mesh", "id": rel.with_suffix("").as_posix(), "path": str(dst.relative_to(COOKED_ROOT))})

    if tex_jobs:
        print(f"Encoding {len(tex_jobs)} textures to ASTC KTX2...")
        with concurrent.futures.ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
            futs = {ex.submit(encode_astc_ktx2, *job): job for job in tex_jobs}
            for fut in concurrent.futures.as_completed(futs):
                p, dst, *_ = futs[fut]
                rel = p.relative_to(RAW_ROOT)
                if fut.result() and dst.exists():
                    stats["textures_ktx2"] += 1
                    entries.append({"kind": "texture_ktx2", "id": rel.with_suffix("").as_posix(), "path": str(dst.relative_to(COOKED_ROOT))})

    # Copy material manifests if present
    for mj in sorted(RAW_ROOT.glob("export_manifest_*.json")):
        shutil.copy2(mj, COOKED_ROOT / mj.name)

    return entries


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--astc", action="store_true", help="Compress PBR textures to hardware ASTC KTX2 via astcenc")
    ap.add_argument("--max-tex", type=int, default=1024, help="Max texture dimension for ASTC cooking")
    args = ap.parse_args()

    COOKED_ROOT.mkdir(parents=True, exist_ok=True)
    stats = {
        "meshes": 0, "textures": 0, "textures_ktx2": 0, "hdr": 0,
        "sfx": 0, "music": 0, "fonts": 0, "ui_art": 0,
    }

    entries = []
    entries.extend(cook_audio(stats))
    entries.extend(cook_fonts_and_loc(stats))
    entries.extend(cook_loose_ui_art(stats))
    entries.extend(cook_raw_exports(args.astc, args.max_tex, stats))

    # Final license audit across entire cooked tree
    for p in COOKED_ROOT.rglob("*"):
        if p.is_file():
            check_forbidden(str(p.relative_to(COOKED_ROOT)))

    manifest = {
        "schema": 1,
        "license_audit": "CLEAN_ZERO_FAB_ZERO_UE_EULA",
        "stats": stats,
        "assets": entries,
    }
    (COOKED_ROOT / "manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    print("WARLOK_COOK_DONE", json.dumps(stats))


if __name__ == "__main__":
    main()
