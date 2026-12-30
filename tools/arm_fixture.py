"""Build local offline fixtures from L4D2's stock survivor arms. Never ship these.

Usage: python tools/arm_fixture.py <Left 4 Dead 2> <build/fixtures>

Each little-endian .dat contains the complete .mdl (length at byte 76),
numbones (at byte 156) row-major float[3][4] bind-pose bone-to-world
matrices, uint32 triangle count, then float[3][3] XYZ triangles for the left
forearm and hand. The model-to-world transform is identity. The final block
contains one original VVD bone-weight record per triangle corner in the same
order (float weights[3], uint8 indices[3], uint8 count).
"""

import argparse
import math
from pathlib import Path
from struct import pack, unpack_from
from zlib import crc32


ARMS = ("bill", "francis", "louis", "zoey", "producer_new", "mechanic_new",
        "gambler_new", "coach_new")


def require(condition, error):
    if not condition:
        raise ValueError(error)


def read_arms(game):
    """Read only the eight stock sets. Ignore workshop overrides and loose files."""
    base = game / "update"
    tree = (base / "pak01_dir.vpk").read_bytes()
    magic, version, size = unpack_from("<3I", tree)
    require(magic == 0x55AA1234 and version in (1, 2), "Unsupported VPK header")
    pos = 12 if version == 1 else 28
    end = pos + size

    def strings():
        nonlocal pos
        while tree[pos]:
            stop = tree.index(b"\0", pos, end)
            value = tree[pos:stop]
            pos = stop + 1
            yield value
        pos += 1

    wanted = {f"v_arms_{name}.{ext}".encode() for name in ARMS
              for ext in ("mdl", "vvd", "dx90.vtx")}
    files = {}
    for ext in strings():
        for folder in strings():
            for name in strings():
                crc, preload, part, start, length, terminator = unpack_from("<IHHIIH", tree, pos)
                pos += 18 + preload
                require(terminator == 0xffff and pos <= end, "Invalid VPK directory")
                if folder != b"models/weapons/arms":
                    continue
                key = name + b"." + ext
                if key not in wanted:
                    continue
                data = tree[pos-preload:pos]
                if part == 0x7fff:
                    data += tree[end+start:end+start+length]
                else:
                    with (base / f"pak01_{part:03d}.vpk").open("rb") as archive:
                        archive.seek(start)
                        data += archive.read(length)
                require(crc32(data) == crc, f"Bad CRC for {key!r}")
                files[key.decode()] = data
    require(len(files) == len(wanted), "Incomplete stock arm models in update/pak01_dir.vpk")
    return files


def inverse_bind(matrix):
    # mstudiobone_t::poseToBone is an orthonormal world-to-bone transform.
    result = []
    for i in range(3):
        axis = matrix[i::4]
        result.extend(axis)
        result.append(-sum(a * b for a, b in zip(axis, matrix[3::4])))
    return result


def bind_pose(mdl):
    count, base = unpack_from("<2I", mdl, 156)
    require(0 < count <= 256 and base + count * 216 <= len(mdl), "Bad bone table")
    ids, matrices, left = {}, [], set()
    for i in range(count):
        bone = base + 216 * i
        offset, parent = unpack_from("<Ii", mdl, bone)
        name = mdl[bone+offset:mdl.index(b"\0", bone+offset)].decode()
        ids[name] = i
        if name == "ValveBiped.Bip01_L_Forearm" or parent in left:
            left.add(i)
        matrices.append(inverse_bind(unpack_from("<12f", mdl, bone + 96)))
    forearm, ulna, hand = (ids["ValveBiped.Bip01_L_" + n]
                           for n in ("Forearm", "Driven_ulna", "Hand"))
    for i, expected in ((ulna, 6.868), (hand, 10.424)):
        distance = math.dist(matrices[forearm][3::4], matrices[i][3::4])
        require(abs(distance - expected) < 0.02, f"Unexpected arm length {distance}")
    print(f"bones={count} forearm={forearm} ulna={ulna} hand={hand}", end=" ")
    return b"".join(pack("<12f", *m) for m in matrices), left


def triangles(vvd, vtx, checksum, left):
    # The eight L4D2 DX90 meshes each have one body, model, LOD, mesh, group
    # and triangle list. Reject different layouts instead of guessing offsets.
    magic, version, crc, lods, nverts = unpack_from("<4s4I", vvd)
    fixups, _, vertices = unpack_from("<III", vvd, 48)
    require((magic, version, crc, lods, fixups) == (b"IDSV", 4, checksum, 1, 0),
            "Unexpected stock VVD layout")
    require(unpack_from("<I", vtx)[0] == 7 and unpack_from("<I", vtx, 16)[0] == checksum,
            "Mismatched VTX")
    bodies, group = unpack_from("<II", vtx, 28)
    require(bodies == 1, "Unexpected VTX body count")
    for table in ("model", "LOD", "mesh", "strip group"):
        count, offset = unpack_from("<II", vtx, group)
        require(count == 1, f"Unexpected VTX {table} count")
        group += offset
    count, vo, indices, io, strips, so = unpack_from("<6I", vtx, group)
    require(strips == 1 and vtx[group+so+18] == 1 and indices % 3 == 0,
            "Expected one VTX triangle list")
    xyz, weights, selected = [], [], set()
    for i in range(count):
        original = unpack_from("<H", vtx, group + vo + i * 9 + 4)[0]
        require(original < nverts, "VTX vertex outside VVD")
        p = vertices + 48 * original
        require(1 <= vvd[p+15] <= 3, "Unexpected bone weight count")
        if left.intersection(vvd[p+12:p+12+vvd[p+15]]):
            selected.add(i)
        xyz.append(vvd[p+16:p+28])
        weights.append(vvd[p:p+16])
    faces, skin = bytearray(), bytearray()
    for i in range(0, indices, 3):
        tri = unpack_from("<3H", vtx, group + io + i * 2)
        if selected.intersection(tri):
            for index in tri:
                faces.extend(xyz[index])
                skin.extend(weights[index])
    require(faces and len(faces) % 36 == 0, "Empty or incomplete left arm")
    print(f"triangles={len(faces) // 36}")
    return pack("<I", len(faces) // 36) + faces + skin


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    files = read_arms(args.game)
    args.output.mkdir(parents=True, exist_ok=True)
    for name in ARMS:
        stem = "v_arms_" + name
        print(stem, end=" ")
        mdl = files[stem + ".mdl"]
        magic, version, checksum = unpack_from("<4sII", mdl)
        require(magic == b"IDST" and version == 49 and unpack_from("<I", mdl, 76)[0] == len(mdl),
                "Unexpected stock MDL layout")
        pose, left = bind_pose(mdl)
        mesh = triangles(files[stem + ".vvd"], files[stem + ".dx90.vtx"], checksum, left)
        (args.output / (stem + ".dat")).write_bytes(mdl + pose + mesh)


if __name__ == "__main__":
    main()
