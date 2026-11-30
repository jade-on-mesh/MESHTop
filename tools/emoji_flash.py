"""Put the colour emoji pack (data/emoji.bin) in the FULL install and in `pio run -t upload`.

Runs after the platform's builder (a post extra_script), adding the pack to FLASH_EXTRA_IMAGES at the offset of
the "emoji" partition in this env's partition table, so firmware.factory.bin carries it. The UPDATE file
(firmware.bin at 0x10000) never touches it, so updates keep the emoji already on the panel.
"""
import csv, os

Import("env")  # noqa: F821

proj = env.subst("$PROJECT_DIR")  # noqa: F821
pack = os.path.join(proj, "data", "emoji.bin")
table = (env.GetProjectOption("board_build.arduino.partitions", "")  # noqa: F821
         or env.GetProjectOption("board_build.partitions", "") or "partitions.csv")  # noqa: F821
offset = size = None
with open(os.path.join(proj, table), encoding="utf-8") as f:
    for row in csv.reader(l for l in f if l.strip() and not l.lstrip().startswith("#")):
        row = [c.strip() for c in row]
        if row and row[0] == "emoji":
            offset, size = int(row[3], 0), int(row[4], 0)

if offset is None:
    print("emoji: no emoji partition in " + table + ", leaving the pack out")
elif not os.path.isfile(pack):
    print("emoji: data/emoji.bin missing (tools/emoji/make_emoji_pack.py makes it), leaving it out")
elif os.path.getsize(pack) > size:
    raise SystemExit(f"emoji: data/emoji.bin ({os.path.getsize(pack)} bytes) is bigger than the emoji partition ({size})")
else:
    env.Append(FLASH_EXTRA_IMAGES=[(hex(offset), pack)])  # noqa: F821
