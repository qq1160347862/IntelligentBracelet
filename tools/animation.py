"""Bake the supplied, unsectioned Source 48 checkbracelet sequence to C++.
No GMod, VManip or runtime mdl loader is needed by the plugin.
"""
from pathlib import Path
import struct
from math import cos, sin, sqrt
import numpy as np


def matrix(euler):
    x, y, z = euler
    a, b, c, d, e, f = cos(x), sin(x), cos(y), sin(y), cos(z), sin(z)
    return np.array([[c*e, b*d*e-a*f, a*d*e+b*f],
                     [c*f, b*d*f+a*e, a*d*f-b*e], [-d, b*c, a*c]])


def quat(q):
    x, y, z, w = q
    return np.array([[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)],
                     [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)],
                     [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]])


def read_sequence(path):
    data = path.read_bytes()
    def unpack(offset, fmt):
        return struct.unpack_from('<'+fmt, data, offset)
    def integer(offset):
        return unpack(offset, 'i')[0]
    def label(offset):
        p = offset+integer(offset)
        return data[p:data.index(b'\0',p)].decode('ascii')
    assert data[:4] == b'IDST' and integer(4) == 48 and integer(180) == 1
    bone_base, desc = integer(160), integer(184)
    assert data[desc+integer(desc+4):].startswith(b'@checkbracelet\0') and integer(desc+52) == 0
    assert unpack(desc+8, 'f')[0] == 30 and integer(desc+16) == 39
    tracks = {}
    p = desc+integer(desc+56)
    while True:
        index, flags, step = unpack(p, 'BBH')
        tracks[index] = (flags,p+4)
        if not step:
            break
        p += step

    def sample(p, frame):
        # Source mstudioanimvalue_t: literal values followed by repetitions.
        while True:
            valid, total = unpack(p, 'BB')
            assert total > 0 and 0 < valid <= total
            if frame < total:
                return unpack(p+2*min(frame+1,valid),'h')[0]
            frame -= total
            p += 2*(valid+1)

    def delta(p, frame, scale):
        return [sample(p+off, frame)*s if off else 0
                for off, s in zip(unpack(p, '3H'), scale)]

    names = [label(bone_base+216*i) for i in range(21)]
    frames = []
    for frame in range(39):
        bones = []
        for i in range(len(names)):
            b = bone_base+216*i
            parent = integer(b+4)
            pos = np.array(unpack(b+32,'3f'))
            axes = quat(unpack(b+44,'4f'))
            flags, p = tracks.get(i, (0,0))
            assert flags in (0,1,8,12,33)
            if flags & 32:
                q = unpack(p,'Q')[0]
                xyz = [(((q >> j) & 2097151)-1048576)/1048576.5 for j in (0,21,42)]
                axes = quat(xyz+[(1-2*(q >> 63))*sqrt(max(0,1-np.dot(xyz,xyz)))])
                p += 8
            if flags & 8:
                angles = np.array(unpack(b+60,'3f')) + delta(p,frame,unpack(b+84,'3f'))
                axes = matrix(angles)
                p += 6
            if flags & 1:
                pos = np.array(unpack(p,'3e'))
            if flags & 4:
                pos += delta(p,frame,unpack(b+72,'3f'))
            transform = np.eye(4)
            transform[:3,:3] = axes
            transform[:3,3] = pos
            bones.append(bones[parent] @ transform if parent >= 0 else transform)
        frames.append(bones)
    return names, np.array(frames)


def bake(folder, output):
    names, frames = read_sequence(folder/'models/weapons/bracelet/c_bracelet.mdl')
    assert names[4].endswith('L_Forearm') and names[5].endswith('L_Hand')
    assert [n.split('_L_')[1] for n in names[18:21]] == ['Finger0','Finger01','Finger02']
    # The stock L4D2 thumb's Y and Z axes face away from the GMod axes.
    # Roll all three links about their own X axes to keep the original curl
    # and fingertip directions. Convert to parent space *after* the roll.
    thumb = frames[:,18:21,:3,:3].copy()
    thumb[:,:,:,1:] *= -1
    parents = np.concatenate((frames[:,5:6,:3,:3], thumb[:,:2]), axis=1)
    frames[:,18:21,:3,:3] = parents.swapaxes(-1,-2) @ thumb
    frames[:,18:21,:3,3] = 0  # use each survivor's actual link lengths
    with output.open('w', encoding='ascii') as out:
        out.write('// checkbracelet, 30 fps. Viewmodel space except for parent-local thumb tracks.\n')
        out.write('static constexpr int thumbTrack = 15;\n')
        out.write('static constexpr const char* trackNames[] = {')
        out.write(','.join('"'+n.split('_L_')[1]+'"' for n in names[3:])+'};\n')
        out.write('static constexpr Mat34 sequence[39][18] = {\n')
        for frame in frames:
            out.write('{\n')
            for bone in frame[3:]:
                out.write('{{'+','.join(f'{x:.7f}f' for x in bone[:3].flatten())+'}},\n')
            out.write('},\n')
        out.write('};\n')


if __name__ == '__main__':
    root = Path(__file__).resolve().parents[1]
    n, a = read_sequence(next((root/'素材').rglob('c_bracelet.mdl')))
    for k in (0,5,10,15,19,23,30,38):
        print(k, 'elbow', a[k,4,:3,3].round(2), 'wrist', a[k,5,:3,3].round(2),
              'up', a[k,4,:3,2].round(2), 'fwd', a[k,4,:3,0].round(2))
