"""Extract local HUD portrait test inputs. Never ship these files.

Usage: python -B tools/portrait_fixture.py "<Left 4 Dead 2>" [--addon "<Nick mod.vpk>" | --all-addons]
Requires the Python vpk package. Only reads archives and writes into build/.
"""

import argparse
from pathlib import Path
from struct import unpack_from
from zlib import crc32

import vpk


ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / "build" / "portrait-fixtures"
SLOTS = ("gambler", "producer", "coach", "mechanic",
         "namvet", "teenangst", "biker", "manager")
GAMBLER = "materials/vgui/s_panel_gambler.vtf"


def archive(path):
    # All requested keys are ASCII. Other entries can use non-UTF8 filenames.
    return vpk.open(str(path), path_enc="latin1")


def read(pack, key):
    with pack[key] as entry:
        data = entry.read()
        if crc32(data) != entry.crc32:
            raise ValueError(f"Bad VPK CRC for {key}")
    return data


def nick_texture(addons, explicit):
    if explicit:
        return read(archive(explicit), GAMBLER)
    for path in sorted(addons.glob("*nick*.vpk")):
        pack = archive(path)
        if GAMBLER in pack:
            return read(pack, GAMBLER)
    raise FileNotFoundError("Specify --addon with a VPK overriding " + GAMBLER)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("game", type=Path)
    mods = cli.add_mutually_exclusive_group()
    mods.add_argument("--addon", type=Path)
    mods.add_argument("--all-addons", action="store_true",
                      help="Collect a local ordinary replacement for every survivor")
    args = cli.parse_args()
    base = args.game / "left4dead2"
    stock = archive(base / "pak01_dir.vpk")
    patch = args.game / "update" / "pak01_dir.vpk"
    update = archive(patch) if patch.exists() else {}
    converted = archive(ROOT / "素材" / "[l4ns] ots14.vpk")
    files = {}
    for ext in ("vmt", "vtf"):
        for slot in SLOTS:
            key = f"materials/vgui/s_panel_{slot}.{ext}"
            files[key] = read(update if key in update else stock, key)
        key = f"materials/vgui/l4n_s/2286093636.{ext}"
        files[key] = read(converted, key)
    if args.all_addons:
        missing = set(SLOTS)
        for path in sorted((base / "addons").glob("*.vpk")):
            pack = archive(path)
            for slot in sorted(missing):
                key = f"materials/vgui/s_panel_{slot}.vtf"
                if key in pack and f"models/survivors/survivor_{slot}.mdl" in pack:
                    data = read(pack, key)
                    if data != files[key]:
                        files["override/" + key] = data
                        missing.remove(slot)
                        print(f"{slot} <- {path.name}")
            if not missing:
                break
        if missing:
            raise FileNotFoundError(f"Missing local survivor mods for {sorted(missing)}")
    else:
        files["override/" + GAMBLER] = nick_texture(base / "addons", args.addon)
    if files[GAMBLER] == files["override/" + GAMBLER]:
        raise ValueError("Nick override matches stock portrait")
    for key, data in files.items():
        dest = OUTPUT / key
        if key.endswith(".vtf"):
            if data[:4] != b"VTF\0":
                raise ValueError(f"Invalid VTF for {key}")
            major, minor, _, w, h = unpack_from("<IIIHH", data, 4)
            fmt, levels = unpack_from("<IB", data, 52)
            print(f"{key}: VTF {major}.{minor} {w}x{h} format={fmt} levels={levels}")
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(data)


if __name__ == "__main__":
    main()
