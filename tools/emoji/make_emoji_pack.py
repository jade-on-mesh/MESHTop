#!/usr/bin/env python3
"""Build data/emoji.bin, the panel's colour emoji pack, from Twemoji's 72x72 PNGs.

    git clone --depth 1 https://github.com/jdecked/twemoji.git            (only assets/72x72 is used)
    git clone --depth 1 https://github.com/iamcal/emoji-data.git          (only emoji.json is used)
    python3 tools/emoji/make_emoji_pack.py --twemoji twemoji/assets/72x72 --emoji-json emoji-data/emoji.json

Twemoji graphics: Copyright Twitter / X and other contributors, CC-BY 4.0 (see CREDITS.md).
emoji-data (categories and order for the picker): Cal Henderson, MIT.

The pack goes in the panel's "emoji" flash partition (partitions.csv / partitions_lora.csv). The FULL install
file includes it; tools/emoji_merge.py puts it there after every build.

Format, little-endian:
  "MTEMOJI1", u32 version (1), u32 count, u32 px, u32 seqOff, u32 seqLen, u32 pickOff, u32 pickLen,
  u32 idxOff, u32 dataOff
  seq   per emoji, in index order: u8 n, n x u32 code points, fully qualified (with U+FE0F where Unicode
        puts it; the panel ignores U+FE0F when matching, and sends this form)
  pick  u8 categories; each: u8 name length, name (UTF-8), u16 n, n x u16 emoji index (no skin tone variants)
  idx   per emoji: u32 offset (from dataOff), u32 length
  data  PNGs, px x px, 64-colour palette with transparency
"""
import argparse, io, json, os, struct, sys

from PIL import Image

CATEGORIES = ["Smileys & Emotion", "People & Body", "Animals & Nature", "Food & Drink", "Travel & Places",
              "Activities", "Objects", "Symbols", "Flags"]
SHORT = {"Smileys & Emotion": "Smileys", "People & Body": "People", "Animals & Nature": "Nature",
         "Food & Drink": "Food", "Travel & Places": "Travel"}


def cps(hexseq, keep_fe0f=False):
    return [int(h, 16) for h in hexseq.replace("_", "-").split("-") if h and (keep_fe0f or int(h, 16) != 0xFE0F)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--twemoji", required=True, help="Twemoji assets/72x72 folder")
    ap.add_argument("--emoji-json", required=True, help="iamcal/emoji-data emoji.json")
    ap.add_argument("--px", type=int, default=32)
    ap.add_argument("--colours", type=int, default=64)
    ap.add_argument("--out", default="data/emoji.bin")
    a = ap.parse_args()

    files = {}  # FE0F-less sequence -> file
    for f in sorted(os.listdir(a.twemoji)):
        if f.endswith(".png"):
            files.setdefault(tuple(cps(f[:-4])), f)
    seqs = sorted(files, key=lambda s: (len(s), s))
    index = {s: i for i, s in enumerate(seqs)}

    meta = json.load(open(a.emoji_json, encoding="utf-8"))
    meta.sort(key=lambda e: e["sort_order"])
    full = {}  # stripped sequence -> fully qualified code points
    for e in meta:
        for u in [e["unified"]] + [v["unified"] for v in (e.get("skin_variations") or {}).values()]:
            full.setdefault(tuple(cps(u)), cps(u, True))
    picks = {c: [] for c in CATEGORIES}
    for e in meta:
        s = tuple(cps(e["unified"]))
        if e["category"] in picks and s in index:
            picks[e["category"]].append(index[s])

    seq_b = b""
    for s in seqs:
        q = full.get(s, list(s))
        seq_b += struct.pack("<B", len(q)) + struct.pack(f"<{len(q)}I", *q)
    pick_b = struct.pack("<B", len(CATEGORIES))
    for c in CATEGORIES:
        name = SHORT.get(c, c).encode()
        pick_b += struct.pack("<B", len(name)) + name + struct.pack("<H", len(picks[c]))
        pick_b += struct.pack(f"<{len(picks[c])}H", *picks[c])

    pngs = []
    for s in seqs:
        im = Image.open(os.path.join(a.twemoji, files[s])).convert("RGBA").resize((a.px, a.px), Image.LANCZOS)
        im = im.quantize(a.colours, method=Image.FASTOCTREE)
        b = io.BytesIO()
        im.save(b, "PNG", optimize=True)
        pngs.append(b.getvalue())

    head = 8 + 4 * 9
    seq_off = head
    pick_off = seq_off + len(seq_b)
    idx_off = pick_off + len(pick_b)
    data_off = idx_off + 8 * len(seqs)
    out = bytearray(b"MTEMOJI1")
    out += struct.pack("<9I", 1, len(seqs), a.px, seq_off, len(seq_b), pick_off, len(pick_b), idx_off, data_off)
    out += seq_b + pick_b
    off = 0
    for p in pngs:
        out += struct.pack("<II", off, len(p))
        off += len(p)
    for p in pngs:
        out += p
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    open(a.out, "wb").write(out)
    print(f"{a.out}: {len(seqs)} emoji, {a.px} px, {len(out) / 1e6:.2f} MB; picker: " +
          ", ".join(f"{SHORT.get(c, c)} {len(picks[c])}" for c in CATEGORIES))


if __name__ == "__main__":
    sys.exit(main())
