"""Small mesh and URDF helpers for the model scripts (apps/models/*/make_model.py). Plain Python, no dependencies.

Meshes are lists of triangles ((x, y, z), (x, y, z), (x, y, z)), counter-clockwise seen from outside, in metres.
The renderer sorts whole triangles by depth, so large flat faces are split into smaller ones (rings, slices).
"""
import math, struct

# ---------------------------------------------------------------- output

def write_stl(path, tris, title="BBRemotes model"):
    with open(path, "wb") as f:
        f.write(title.encode()[:80].ljust(80, b" "))
        f.write(struct.pack("<I", len(tris)))
        for a, b, c in tris:
            u = [b[i] - a[i] for i in range(3)]; v = [c[i] - a[i] for i in range(3)]
            n = [u[1]*v[2] - u[2]*v[1], u[2]*v[0] - u[0]*v[2], u[0]*v[1] - u[1]*v[0]]
            l = math.sqrt(sum(x*x for x in n)) or 1
            f.write(struct.pack("<3f", *[x / l for x in n]))
            for p in (a, b, c): f.write(struct.pack("<3f", *p))
            f.write(b"\0\0")

# ---------------------------------------------------------------- transforms

def move(tris, dx=0.0, dy=0.0, dz=0.0):
    return [tuple((p[0] + dx, p[1] + dy, p[2] + dz) for p in t) for t in tris]

def rot_y(tris, a):
    c, s = math.cos(a), math.sin(a)
    return [tuple((c * p[0] + s * p[2], p[1], -s * p[0] + c * p[2]) for p in t) for t in tris]

def rot_z(tris, a):
    c, s = math.cos(a), math.sin(a)
    return [tuple((c * p[0] - s * p[1], s * p[0] + c * p[1], p[2]) for p in t) for t in tris]

def mirror_y(tris):
    """Mirrored at the plane y = 0 (winding reversed, so the faces still point outwards)."""
    return [((a[0], -a[1], a[2]), (c[0], -c[1], c[2]), (b[0], -b[1], b[2])) for a, b, c in tris]

def flip(tris):
    return [(a, c, b) for a, b, c in tris]

# ---------------------------------------------------------------- shapes

def box(x0, x1, y0, y1, z0, z1, splits=1):
    """Axis-aligned box; `splits` cuts every face into splits x splits quads."""
    tris = []
    def face(o, u, v):
        for i in range(splits):
            for j in range(splits):
                p = lambda a, b: tuple(o[k] + u[k] * a / splits + v[k] * b / splits for k in range(3))
                tris.extend([(p(i, j), p(i + 1, j), p(i + 1, j + 1)), (p(i, j), p(i + 1, j + 1), p(i, j + 1))])
    dx, dy, dz = x1 - x0, y1 - y0, z1 - z0
    face((x0, y0, z0), (0, dy, 0), (dx, 0, 0))     # bottom
    face((x0, y0, z1), (dx, 0, 0), (0, dy, 0))     # top
    face((x0, y0, z0), (dx, 0, 0), (0, 0, dz))     # -y
    face((x0, y1, z0), (0, 0, dz), (dx, 0, 0))     # +y
    face((x0, y0, z0), (0, 0, dz), (0, dy, 0))     # -x
    face((x1, y0, z0), (0, dy, 0), (0, 0, dz))     # +x
    return tris

def lathe_z(profile, n=48, a0=0.0, a1=2 * math.pi):
    """Surface of revolution about z from a profile [(r, z), ...] (bottom to top for an outward surface)."""
    tris = []
    for i in range(n):
        a, b = a0 + (a1 - a0) * i / n, a0 + (a1 - a0) * (i + 1) / n
        for (r0, z0), (r1, z1) in zip(profile, profile[1:]):
            p = lambda r, z, t: (r * math.cos(t), r * math.sin(t), z)
            if r0 > 0: tris.append((p(r0, z0, a), p(r0, z0, b), p(r1, z1, b)))
            if r1 > 0: tris.append((p(r0, z0, a), p(r1, z1, b), p(r1, z1, a)))
    return tris

def disc_z(r0, r1, z, n=48, rings=3, up=True):
    """Flat ring (r0..r1) in the plane z, facing +z (up) or -z."""
    prof = [(r1 + (r0 - r1) * k / rings, z) for k in range(rings + 1)]   # from outside in: faces up
    t = lathe_z(prof, n)
    return t if up else flip(t)

def cylinder_z(r, z0, z1, n=48, caps=True, slices=1, rings=3):
    prof = [(r, z0 + (z1 - z0) * k / slices) for k in range(slices + 1)]
    t = lathe_z(prof, n)
    if caps: t += disc_z(0, r, z1, n, rings) + disc_z(0, r, z0, n, rings, up=False)
    return t

def to_y(tris):
    """Turned 90 degrees about x, so a shape about the z axis lies about the y axis (the wheel axis), +z -> +y:
    (x, y, z) -> (x, z, -y)."""
    return [tuple((p[0], p[2], -p[1]) for p in t) for t in tris]

def to_x(tris):
    """z axis -> x axis: (x, y, z) -> (z, x, y)."""
    return [tuple((p[2], p[0], p[1]) for p in t) for t in tris]

def sphere_cap(r, e0=-math.pi / 2, e1=math.pi / 2, n=48, m=16):
    """Part of a sphere about z between elevations e0 and e1 (a hemisphere: 0..pi/2)."""
    prof = [(r * math.cos(e0 + (e1 - e0) * k / m), r * math.sin(e0 + (e1 - e0) * k / m)) for k in range(m + 1)]
    return lathe_z(prof, n)

def band_on_sphere(r, axis, alpha, width, n=64):
    """A band on a sphere of radius r: the circle at angular distance `alpha` from the direction `axis`, `width`
    (radians) wide, lifted a little off the surface so it draws over it."""
    la = math.sqrt(sum(c * c for c in axis)); ax = [c / la for c in axis]
    u = [0, 0, 1] if abs(ax[2]) < 0.9 else [1, 0, 0]
    e1 = [ax[1]*u[2] - ax[2]*u[1], ax[2]*u[0] - ax[0]*u[2], ax[0]*u[1] - ax[1]*u[0]]
    l = math.sqrt(sum(x * x for x in e1)); e1 = [x / l for x in e1]
    e2 = [ax[1]*e1[2] - ax[2]*e1[1], ax[2]*e1[0] - ax[0]*e1[2], ax[0]*e1[1] - ax[1]*e1[0]]
    rr = r * 1.004
    def p(t, a):
        d = [math.cos(a) * ax[k] + math.sin(a) * (math.cos(t) * e1[k] + math.sin(t) * e2[k]) for k in range(3)]
        return tuple(rr * x for x in d)
    tris = []
    lo, hi = alpha - width / 2, alpha + width / 2
    for i in range(n):
        t0, t1 = 2 * math.pi * i / n, 2 * math.pi * (i + 1) / n
        tris += [(p(t0, lo), p(t0, hi), p(t1, hi)), (p(t0, lo), p(t1, hi), p(t1, lo))]
    return tris

def sphere_regions(r, classify, e0=-math.pi / 2, e1=math.pi / 2, n=96, m=48, depth=3):
    """A sphere (part) about z, split into meshes by region: classify(unit direction) gives the mesh's name.
    Colour on the surface itself instead of decals on top -- the renderer's depth sort can't keep a decal above
    the surface it lies on. Triangles across a region boundary are subdivided (up to `depth` times, the new
    corners on the sphere), so the boundaries come out smooth. Returns {name: triangles}."""
    out = {}
    unit = lambda p: (lambda l: tuple(x / l for x in p))(math.sqrt(sum(x * x for x in p)) or 1)
    on = lambda d: tuple(r * x for x in d)
    def add(t, level):   # t: three unit directions
        names = {classify(d) for d in t}
        centre = unit(tuple(sum(d[k] for d in t) for k in range(3)))
        names.add(classify(centre))
        if len(names) == 1 or level >= depth:
            out.setdefault(classify(centre), []).append(tuple(on(d) for d in t))
            return
        a, b, c = t
        ab, bc, ca = (unit(tuple((x[k] + y[k]) / 2 for k in range(3))) for x, y in ((a, b), (b, c), (c, a)))
        for q in ((a, ab, ca), (ab, b, bc), (ca, bc, c), (ab, bc, ca)): add(q, level + 1)
    P = lambda e, a: (math.cos(e) * math.cos(a), math.cos(e) * math.sin(a), math.sin(e))
    for j in range(m):
        ea, eb = e0 + (e1 - e0) * j / m, e0 + (e1 - e0) * (j + 1) / m
        for i in range(n):
            a, b = 2 * math.pi * i / n, 2 * math.pi * (i + 1) / n
            for t in ((P(ea, a), P(ea, b), P(eb, b)), (P(ea, a), P(eb, b), P(eb, a))):
                if max(abs(t[0][k] - t[1][k]) + abs(t[1][k] - t[2][k]) + abs(t[0][k] - t[2][k]) for k in range(3)) < 1e-9: continue
                if t[0] == t[1] or t[1] == t[2] or t[0] == t[2]: continue   # at the poles
                add(t, 0)
    return out

def torus_z(R, r, z=0.0, n=48, m=12):
    tris = []
    def p(a, b): return ((R + r * math.cos(b)) * math.cos(a), (R + r * math.cos(b)) * math.sin(a), z + r * math.sin(b))
    for i in range(n):
        a0, a1 = 2 * math.pi * i / n, 2 * math.pi * (i + 1) / n
        for j in range(m):
            b0, b1 = 2 * math.pi * j / m, 2 * math.pi * (j + 1) / m
            tris += [(p(a0, b0), p(a1, b0), p(a1, b1)), (p(a0, b0), p(a1, b1), p(a0, b1))]
    return tris

def rod(p0, p1, w=0.003):
    """A thin square rod from p0 to p1 (antennas)."""
    d = [p1[i] - p0[i] for i in range(3)]
    l = math.sqrt(sum(x * x for x in d)) or 1
    d = [x / l for x in d]
    u = [0, 1, 0] if abs(d[1]) < 0.9 else [1, 0, 0]
    a = [d[1]*u[2] - d[2]*u[1], d[2]*u[0] - d[0]*u[2], d[0]*u[1] - d[1]*u[0]]
    la = math.sqrt(sum(x * x for x in a)); a = [x / la * w for x in a]
    b = [d[1]*a[2] - d[2]*a[1], d[2]*a[0] - d[0]*a[2], d[0]*a[1] - d[1]*a[0]]
    lb = math.sqrt(sum(x * x for x in b)) or 1; b = [x / lb * w for x in b]
    corner = lambda p, i: tuple(p[k] + (a[k] if i & 1 else -a[k]) + (b[k] if i & 2 else -b[k]) for k in range(3))
    c0 = [corner(p0, i) for i in range(4)]; c1 = [corner(p1, i) for i in range(4)]
    tris = []
    for i, j in ((0, 1), (1, 3), (3, 2), (2, 0)):
        tris += [(c0[i], c0[j], c1[j]), (c0[i], c1[j], c1[i])]
    tris += [(c0[0], c0[2], c0[3]), (c0[0], c0[3], c0[1]), (c1[0], c1[1], c1[3]), (c1[0], c1[3], c1[2])]
    return tris

# ---------------------------------------------------------------- URDF

DEG = math.pi / 180

def urdf_header(name, comment):
    return f'''<?xml version="1.0"?>
<!-- {comment}
     bbr:source says where a joint's value comes from, tried in order until one has data:
       telemetry="<group>.<channel>"      an extended telemetry channel
       state="speed|pitch|roll|heading"   base telemetry (the state packet; degrees and m/s as sent)
       integrate="state.speed"            the integral of a source over time
       odometry="x|y"                     position from speed over ground and base_yaw
     scale and offset map the source's value to the joint (value * scale + offset).
     Colours: by material name; colors.txt in this folder, or <folder>-colors.txt in the app's model folder,
     overrides them ("name = r g b" or "name = #rrggbb"). -->
<robot name="{name}" xmlns:bbr="https://github.com/bjoerngiesler/BBRemotes">
'''

def materials(colours):
    """Top-level material definitions: {name: "r g b a"}."""
    return "".join(f'  <material name="{n}"><color rgba="{c}"/></material>\n' for n, c in colours.items())

def visual(mesh, material, xyz="0 0 0", rpy="0 0 0"):
    return (f'    <visual><origin xyz="{xyz}" rpy="{rpy}"/><geometry><mesh filename="{mesh}"/></geometry>'
            f'<material name="{material}"/></visual>\n')

def link(name, visuals="", inertial=None, cutaway=None):
    """cutaway: "shell" (cut open in side and front views) or "inside" (shown only there)"""
    s = f'  <link name="{name}">\n' + visuals
    if cutaway:
        s += f'    <bbr:cutaway role="{cutaway}"/>\n'
    if inertial:
        m, xyz, ixx, iyy, izz = inertial
        s += f'    <inertial><origin xyz="{xyz}"/><mass value="{m}"/><inertia ixx="{ixx}" iyy="{iyy}" izz="{izz}" ixy="0" ixz="0" iyz="0"/></inertial>\n'
    return s + "  </link>\n"

def joint(name, jtype, parent, child, sources=(), xyz=(0, 0, 0), axis="0 0 1", limit=None, mimic=None):
    s = f'  <joint name="{name}" type="{jtype}">\n    <parent link="{parent}"/><child link="{child}"/>\n'
    s += f'    <origin xyz="{xyz[0]:.5f} {xyz[1]:.5f} {xyz[2]:.5f}" rpy="0 0 0"/>'
    if jtype != "fixed": s += f'<axis xyz="{axis}"/>'
    if limit: s += f'<limit lower="{limit[0]}" upper="{limit[1]}" effort="10" velocity="10"/>'
    if mimic: s += f'<mimic joint="{mimic[0]}" multiplier="{mimic[1]}" offset="0"/>'
    s += "\n" + "".join(f"    <bbr:source {x}/>\n" for x in sources)
    return s + "  </joint>\n"

def base_joints(height=0.0, roll=True):
    """Position over ground, heading and (optionally) roll, as every model has them: base_footprint -> yaw_link
    (-> roll_link at `height`, if roll)."""
    s = link("base_footprint") + link("base_x_link") + link("base_y_link") + link("yaw_link")
    s += joint("base_x", "prismatic", "base_footprint", "base_x_link", ['telemetry="base.x"', 'odometry="x"'], axis="1 0 0", limit=(-1000, 1000))
    s += joint("base_y", "prismatic", "base_x_link", "base_y_link", ['telemetry="base.y"', 'odometry="y"'], axis="0 1 0", limit=(-1000, 1000))
    s += joint("base_yaw", "continuous", "base_y_link", "yaw_link", ['telemetry="base.yaw"', f'state="heading" scale="{-DEG:.8f}"'])
    if roll:
        s += link("roll_link")
        s += joint("base_roll", "revolute", "yaw_link", "roll_link", ['telemetry="base.roll"', f'state="roll" scale="{DEG:.8f}"'],
                   xyz=(0, 0, height), axis="1 0 0", limit=(-0.5, 0.5))
    return s
