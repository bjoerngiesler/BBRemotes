#!/usr/bin/env python3
"""Converts a droid model from the browser simulations (window.DO_MODEL = {index: {...}, data: "<base64>"}) into
an OBJ file with a .mtl next to it, for the transmitter's model picker. Each part becomes an object with the
simulation's colour; D-O's tyres (cylinders the simulation generates) are added.

  python3 tools/export_obj.py <model.js> <out.obj>
  e.g. python3 tools/export_obj.py ../../../Code/Arduino/DODroid/sim/do-model.js ~/do.obj
"""
import base64, json, math, os, re, struct, sys

src, out = sys.argv[1], sys.argv[2]
text = open(src, encoding="utf-8").read()
start = text.index("index:") + len("index:")
while text[start] in " \t": start += 1
depth = 0
for end, ch in enumerate(text[start:], start):
    if ch == "{": depth += 1
    elif ch == "}":
        depth -= 1
        if depth == 0: break
index = json.loads(text[start:end + 1])
data = base64.b64decode(re.search(r'data:\s*"([A-Za-z0-9+/=]+)"', text[end:]).group(1))
pivot = index.get("headPivot", [0, 0, 0])

COLORS = {"wheelL": (0.80, 0.82, 0.85), "wheelR": (0.80, 0.82, 0.85), "chassis": (0.34, 0.44, 0.55),
          "neck": (0.42, 0.46, 0.52), "head": (0.86, 0.88, 0.90), "tyreL": (0.19, 0.21, 0.23), "tyreR": (0.19, 0.21, 0.23)}

parts = []
for name, v in index.items():
    if not (isinstance(v, dict) and "vOff" in v): continue
    verts = struct.unpack_from(f"<{v['nV'] * 3}f", data, v["vOff"])
    verts = [verts[i:i + 3] for i in range(0, len(verts), 3)]
    if name == "head":  # stored relative to the head pivot
        verts = [(x + pivot[0], y + pivot[1], z + pivot[2]) for x, y, z in verts]
    idx = struct.unpack_from(f"<{v['nI']}{'I' if v['i32'] else 'H'}", data, v["iOff"])
    parts.append((name, verts, idx))
for zc, name in ((-0.05, "tyreL"), (0.05, "tyreR")):
    N, R, hw = 48, 0.126, 0.017
    verts = [(R * math.cos(i * 2 * math.pi / N), R * math.sin(i * 2 * math.pi / N), zc + dz) for i in range(N) for dz in (-hw, hw)]
    idx = []
    for i in range(N):
        a0, a1, b0 = 2 * i, 2 * i + 1, 2 * ((i + 1) % N)
        idx += [a0, b0, a1, a1, b0, b0 + 1]
    parts.append((name, verts, idx))

mtl = os.path.splitext(out)[0] + ".mtl"
with open(mtl, "w") as f:
    for name, _, _ in parts:
        r, g, b = COLORS.get(name, (0.7, 0.7, 0.7))
        f.write(f"newmtl {name}\nKd {r:.3f} {g:.3f} {b:.3f}\n\n")
with open(out, "w") as f:
    f.write(f"# Converted by tools/export_obj.py from {os.path.basename(src)}; y up, x forward, meters\n")
    f.write(f"mtllib {os.path.basename(mtl)}\n")
    base = 1
    for name, verts, idx in parts:
        f.write(f"o {name}\nusemtl {name}\n")
        for x, y, z in verts: f.write(f"v {x:.5f} {y:.5f} {z:.5f}\n")
        for i in range(0, len(idx) - 2, 3): f.write(f"f {idx[i] + base} {idx[i + 1] + base} {idx[i + 2] + base}\n")
        base += len(verts)
print(f"{out}: {len(parts)} parts, {sum(len(p[2]) // 3 for p in parts)} triangles")
