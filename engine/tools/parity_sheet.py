"""Side-by-side parity sheets: an Unreal XR desk-preview still | the engine's capture of the same screen | their difference.

    python3 engine/tools/parity_sheet.py --unreal DIR --engine DIR --out DIR [--pair ENGINE_NAME=UNREAL_NAME ...]

Pairs come from --pair (file stems; the first match by prefix wins) or from DEFAULT_PAIRS. Each sheet is
2 x 1 at 1280x720 per still with the absolute difference below, scaled x3 so small shifts show.
"""
import argparse, glob, os
from PIL import Image, ImageChops, ImageDraw, ImageOps

DEFAULT_PAIRS = {
    "01_title": "0001_Title_case_shut",
    "02_deck_pick": "0007_Title_case_deckpick",
    "03_map": "0012_Map_case_nexttable",
    "04_vs_splash": "0020_Duel_",
    "05_duel": "0021_Duel",
    "07_cashier": "0022_Shop_case_cashier",
    "08_settings": "0004_Title_case_settings",
}


def find(folder, stem):
    hits = sorted(p for p in glob.glob(os.path.join(folder, "*.png")) if stem in os.path.basename(p))
    return hits[0] if hits else None


def label(img, text):
    d = ImageDraw.Draw(img)
    d.rectangle([0, 0, 8 + 8 * len(text), 22], fill=(0, 0, 0))
    d.text((6, 5), text, fill=(255, 255, 255))
    return img


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--unreal", required=True)
    ap.add_argument("--engine", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--pair", action="append", default=[])
    a = ap.parse_args()
    pairs = dict(DEFAULT_PAIRS)
    for p in a.pair:
        k, v = p.split("=", 1)
        pairs[k] = v
    os.makedirs(a.out, exist_ok=True)
    size = (1280, 720)
    for eng_stem, ue_stem in pairs.items():
        e, u = find(a.engine, eng_stem), find(a.unreal, ue_stem)
        if not e or not u:
            print("skip", eng_stem, "(engine)" if not e else "(unreal)")
            continue
        ui = Image.open(u).convert("RGB").resize(size, Image.LANCZOS)
        ei = Image.open(e).convert("RGB").resize(size, Image.LANCZOS)
        diff = ImageOps.autocontrast(ImageChops.difference(ui, ei).convert("L")).convert("RGB")
        sheet = Image.new("RGB", (size[0] * 2, size[1] * 2), (20, 20, 20))
        sheet.paste(label(ui, "UNREAL  " + os.path.basename(u)), (0, 0))
        sheet.paste(label(ei, "ENGINE  " + os.path.basename(e)), (size[0], 0))
        sheet.paste(label(diff, "DIFFERENCE"), (size[0] // 2, size[1]))
        out = os.path.join(a.out, "sheet_%s.jpg" % eng_stem)
        sheet.save(out, quality=85)
        print("wrote", out)


if __name__ == "__main__":
    main()
