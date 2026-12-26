#!/usr/bin/env python3
"""Makes GDTF files for Robert Juliat's tungsten profiles and Fresnels from the
3D models in Robert Juliat's own CAD kit, for your LXPlot library.

    tools/import-robert-juliat.py RJ_CAD_Files.zip [library folder] [names...]
    tools/import-robert-juliat.py --refit [library folder] [names...]

The second form re-shapes the fixtures it made earlier, from the files alone
(no kit needed), after a change here.

The kit is free to download from robertjuliat.fr (Téléchargements, "Fichiers
CAO 2D & 3D"); its files are Robert Juliat's, so they are not shipped with Rig
Plan: this turns your copy into fixtures in your library, by default
~/.local/share/lxplot/library.

Its .3ds models are read with assimp (the assimp command); the models only
there as .STEP (the 700SX2 profiles, the 329H) need OpenCASCADE's Python
bindings: pip install cadquery-ocp.

Each fixture hangs from its yoke with its body tipped 45 degrees toward the
front, as the generic ones made by make-conventionals.py do, and carries the
weight, power and angles of its datasheet. As theirs, its origin is the pipe's
axis: the top of the yoke against the underside of the 48 mm tube, the pivots
right under it, and between the yoke and the body a "Pivot" geometry without
a model on the pivots' axis, which LXPlot tilts the body about. Where the CAD
draws the yoke leaning (the 713SX2's, the 714SX2's) or bent (the 710SX2's,
the 711SX2's), it is straightened along its arms so that it hangs plumb.
"""
import importlib.util
import json
import math
import os
import random
import re
import struct
import subprocess
import sys
import tempfile
import uuid
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("conventionals", os.path.join(HERE, "make-conventionals.py"))
conv = importlib.util.module_from_spec(spec)
spec.loader.exec_module(conv)

NAMESPACE = uuid.UUID("2c8e51a4-7d0b-4b8e-9f3a-5e6d1c2b7a90")
TIP = 45
STRAP = conv.STRAP  # the top of the yoke, under the 48 mm tube whose axis is the origin

# In each model's own axes: where its front is (the light leaves) and where its yoke is.
FRONT_3DS, YOKE_3DS = (0, -1, 0), (0, 0, -1)   # once assimp has turned the .3ds Y up
FRONT_STEP_PROFILE, YOKE_STEP = (0, 0, -1), (0, 1, 0)
FRONT_STEP_FRESNEL = (0, 0, 1)    # and the 710SX2's, drawn the other way round

# The 611SX's and 613SX's .3ds are in centimetres, drawn along X with the yoke
# up (their datasheets' lengths, 785 and 565 mm, match them).
FRONT_CM, YOKE_CM = (1, 0, 0), (0, 1, 0)
SCALE = {"611SX": 10, "613SX": 10}  # to millimetres

# name, file in the kit, front, yoke, watts, kg, (narrowest, widest) degrees, angle is field, lens radius m, long name
FIXTURES = [
    ("611SX", "02 - Profile spots/600SX/611SX/611SX.3DS", FRONT_CM, YOKE_CM, 1000, 13, (11, 26), True, 0.075,
     "611SX profile 1 kW, zoom 11-26 degrees"),
    ("613SX", "02 - Profile spots/600SX/613SX/613SX.3DS", FRONT_CM, YOKE_CM, 1000, 11, (28, 54), True, 0.075,
     "613SX profile 1 kW, zoom 28-54 degrees"),
    ("614SX", "02 - Profile spots/600SX/614SX/614 SX.3ds", FRONT_3DS, YOKE_3DS, 1000, 13, (16, 35), True, 0.075,
     "614SX profile 1 kW, zoom 16-35 degrees"),
    ("710SX2", "02 - Profile spots/700SX2/710SX2/710SX2.STEP", FRONT_STEP_FRESNEL, YOKE_STEP, 2000, 23, (10, 25), True, 0.09,
     "710SX2 profile 2 kW, zoom 10-25 degrees"),
    ("711SX2", "02 - Profile spots/700SX2/711SX2/711SX2.STEP", FRONT_STEP_PROFILE, YOKE_STEP, 2000, 24, (8, 16), True, 0.09,
     "711SX2 profile 2 kW, zoom 8-16 degrees"),
    ("713SX2", "02 - Profile spots/700SX2/713SX2/713SX2.STEP", FRONT_STEP_PROFILE, YOKE_STEP, 2000, 18, (29, 50), True, 0.09,
     "713SX2 profile 2 kW, zoom 29-50 degrees"),
    ("714SX2", "02 - Profile spots/700SX2/714SX2/714SX2.STEP", FRONT_STEP_PROFILE, YOKE_STEP, 2000, 20, (15, 40), True, 0.09,
     "714SX2 profile 2 kW, zoom 15-40 degrees"),
    ("306LF Lutin", "01 - Single lens/306L - Lutin/306 L - Lutin.3ds", FRONT_3DS, YOKE_3DS, 1000, 7.2, (6, 45), False, 0.075,
     "306LF Lutin Fresnel 1 kW, 150 mm, 6-45 degrees"),
    ("310HF", "01 - Single lens/310H/310H.3ds", FRONT_3DS, YOKE_3DS, 1000, 7.7, (6, 46), False, 0.1,
     "310HF Fresnel 1 kW, 200 mm, 6-46 degrees"),
    ("329HF", "01 - Single lens/329H/329H.STEP", FRONT_STEP_FRESNEL, YOKE_STEP, 2000, 14, (7, 49), False, 0.1,
     "329HF Fresnel 2 kW, 200 mm, 7-49 degrees"),
]

# ---------------------------------------------------------------- reading


def read_glb_parts(data):
    """Each mesh of a glTF binary, with its nodes' transforms: lists of triangles."""
    jl = struct.unpack_from("<I", data, 12)[0]
    doc = json.loads(data[20:20 + jl])
    bin0 = 20 + jl + 8

    def matmul(a, b):
        return [[sum(a[i][k] * b[k][j] for k in range(4)) for j in range(4)] for i in range(4)]

    def node_matrix(n):
        if "matrix" in n:
            m = n["matrix"]
            return [[m[c * 4 + r] for c in range(4)] for r in range(4)]
        t, s, q = n.get("translation", [0, 0, 0]), n.get("scale", [1, 1, 1]), n.get("rotation", [0, 0, 0, 1])
        x, y, z, w = q
        r = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
             [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
             [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
        return [[r[i][0] * s[0], r[i][1] * s[1], r[i][2] * s[2], t[i]] for i in range(3)] + [[0, 0, 0, 1]]

    def accessor(i):
        a = doc["accessors"][i]
        bv = doc["bufferViews"][a["bufferView"]]
        off = bin0 + bv.get("byteOffset", 0) + a.get("byteOffset", 0)
        n = {"SCALAR": 1, "VEC3": 3}[a["type"]]
        fmt = {5126: "f", 5125: "I", 5123: "H", 5121: "B"}[a["componentType"]]
        stride = bv.get("byteStride", struct.calcsize(fmt) * n)
        return [struct.unpack_from("<" + fmt * n, data, off + k * stride) for k in range(a["count"])]

    parts = []

    def walk(index, m):
        node = doc["nodes"][index]
        m = matmul(m, node_matrix(node))
        if "mesh" in node:
            for p in doc["meshes"][node["mesh"]]["primitives"]:
                if p.get("mode", 4) != 4:
                    continue
                pos = accessor(p["attributes"]["POSITION"])
                idx = [i[0] for i in accessor(p["indices"])] if "indices" in p else list(range(len(pos)))
                pts = [tuple(sum(m[r][c] * v[c] for c in range(3)) + m[r][3] for r in range(3)) for v in pos]
                parts.append([(pts[idx[k]], pts[idx[k + 1]], pts[idx[k + 2]]) for k in range(0, len(idx) - 2, 3)])
        for c in node.get("children", []):
            walk(c, m)

    for r in doc["scenes"][doc.get("scene", 0)]["nodes"]:
        walk(r, [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0], [0, 0, 0, 1]])
    return parts


def read_3ds(path):
    with tempfile.TemporaryDirectory() as tmp:
        out = os.path.join(tmp, "model.glb")
        subprocess.run(["assimp", "export", path, out, "-fglb2"], check=True, stdout=subprocess.DEVNULL)
        with open(out, "rb") as f:
            return read_glb_parts(f.read())


def read_step(path):
    """Each solid of a STEP file, meshed by OpenCASCADE."""
    from OCP.BRep import BRep_Tool
    from OCP.BRepMesh import BRepMesh_IncrementalMesh
    from OCP.STEPControl import STEPControl_Reader
    from OCP.TopAbs import TopAbs_FACE, TopAbs_REVERSED, TopAbs_SOLID
    from OCP.TopExp import TopExp_Explorer
    from OCP.TopLoc import TopLoc_Location
    from OCP.TopoDS import TopoDS

    reader = STEPControl_Reader()
    if reader.ReadFile(path) != 1:
        raise RuntimeError("cannot read " + path)
    reader.TransferRoots()
    shape = reader.OneShape()
    BRepMesh_IncrementalMesh(shape, 1.0, False, 0.5, True)

    def faces(of):
        tris = []
        e = TopExp_Explorer(of, TopAbs_FACE)
        while e.More():
            face = TopoDS.Face(e.Current())
            loc = TopLoc_Location()
            t = BRep_Tool.Triangulation_s(face, loc)
            if t is not None:
                trsf = loc.Transformation()
                nodes = [t.Node(i).Transformed(trsf) for i in range(1, t.NbNodes() + 1)]
                nodes = [(p.X(), p.Y(), p.Z()) for p in nodes]
                flip = face.Orientation() == TopAbs_REVERSED
                for i in range(1, t.NbTriangles() + 1):
                    a, b, c = t.Triangle(i).Get()
                    tris.append((nodes[a - 1], nodes[c - 1], nodes[b - 1]) if flip else (nodes[a - 1], nodes[b - 1], nodes[c - 1]))
            e.Next()
        return tris

    parts = []
    e = TopExp_Explorer(shape, TopAbs_SOLID)
    while e.More():
        tris = faces(e.Current())
        if tris:
            parts.append(tris)
        e.Next()
    return parts or [faces(shape)]

# ---------------------------------------------------------------- shaping


def pieces(part):
    """A mesh's separate pieces: its triangles joined where they share corners."""
    parent = list(range(len(part)))

    def find(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i

    seen = {}
    for i, t in enumerate(part):
        for p in t:
            key = (round(p[0], 3), round(p[1], 3), round(p[2], 3))
            j = seen.setdefault(key, i)
            a, b = find(i), find(j)
            if a != b:
                parent[a] = b
    groups = {}
    for i, t in enumerate(part):
        groups.setdefault(find(i), []).append(t)
    return list(groups.values())


def turn(front, yoke):
    """The rotation taking the model's front to -Y and its yoke to +Z (GDTF's)."""
    f = [-c for c in front]          # becomes +Y
    u = list(yoke)                   # becomes +Z
    x = [f[1] * u[2] - f[2] * u[1], f[2] * u[0] - f[0] * u[2], f[0] * u[1] - f[1] * u[0]]  # Y x Z = X
    return [x, f, u]                 # rows: new = R . old


def samples(tris, step=0.004):
    """Points over the triangles, about `step` apart, the same each run."""
    rnd = random.Random(1)
    out = []
    for a, b, c in tris:
        u = [b[i] - a[i] for i in range(3)]
        v = [c[i] - a[i] for i in range(3)]
        n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        area = math.sqrt(sum(x * x for x in n)) / 2
        out += [a, b, c]
        for _ in range(min(int(area / (step * step)), 20000)):
            s, t = rnd.random(), rnd.random()
            if s + t > 1:
                s, t = 1 - s, 1 - t
            out.append(tuple(a[i] + s * u[i] + t * v[i] for i in range(3)))
    return out


def held(pieces, gap=0.008):
    """The pieces held with the biggest, touching it or one that does, and the
    others: what sits as high as the yoke without being part of it (a body's
    handle, when the CAD draws the yoke leaning)."""
    pts = [samples(p) for p in pieces]
    first = max(range(len(pieces)), key=lambda i: len(pts[i]))
    key = lambda p: (math.floor(p[0] / gap), math.floor(p[1] / gap), math.floor(p[2] / gap))
    grid = {}

    def take(i):
        for p in pts[i]:
            grid.setdefault(key(p), []).append(p)

    def near(i):
        for p in pts[i]:
            k = key(p)
            for dx in (-1, 0, 1):
                for dy in (-1, 0, 1):
                    for dz in (-1, 0, 1):
                        for q in grid.get((k[0] + dx, k[1] + dy, k[2] + dz), ()):
                            if (p[0] - q[0]) ** 2 + (p[1] - q[1]) ** 2 + (p[2] - q[2]) ** 2 <= gap * gap:
                                return True
        return False

    take(first)
    joined, rest = [first], [i for i in range(len(pieces)) if i != first]
    grown = True
    while grown:
        grown = False
        for i in list(rest):
            if near(i):
                take(i)
                joined.append(i)
                rest.remove(i)
                grown = True
    return [pieces[i] for i in joined], [pieces[i] for i in rest]


def find_pivot(yoke):
    """The pivots: in the middle across, a little above the ends of the yoke's
    arms, where its bolts go through."""
    ylo, yhi = yoke.bounds()
    arm = [p for t in yoke.tris for p in t if p[2] < ylo[2] + 0.06]
    return ((ylo[0] + yhi[0]) / 2, sum(p[1] for p in arm) / len(arm), ylo[2] + 0.03)


def plumb(yoke, pivot):
    """The yoke straightened along its arms, its top right above the pivots,
    and how far it leaned (degrees). Its arms' line from the side, from the
    pivots up, is the middle of what of it lies at each distance from them."""
    py, pz = pivot[1], pivot[2]
    rel = [(p[1] - py, p[2] - pz) for p in samples(yoke.tris)]
    median = lambda v: sorted(v)[len(v) // 2]

    def arms(upto):
        step = 0.01
        rings = {}
        for q in rel:
            r = math.hypot(q[0], q[1])
            if 0.05 <= r < upto:
                rings.setdefault(int(r / step), []).append(q)
        return [(0.0, 0.0)] + [(median([q[0] for q in rings[k]]), median([q[1] for q in rings[k]]))
                               for k in sorted(rings) if len(rings[k]) >= 10]

    def smooth(line):
        for _ in range(2):
            line = [line[0]] + [tuple((line[i - 1][j] + 2 * line[i][j] + line[i + 1][j]) / 4 for j in range(2))
                                for i in range(1, len(line) - 1)] + [line[-1]]
        return line

    line = smooth(arms(math.inf))
    top = line[-1]
    length = math.hypot(top[0], top[1])
    lean = math.degrees(math.atan2(top[0], top[1]))
    # How far its middle strays from straight: a straight arm's by a centimetre
    # or so (what the pivots' ends hold), the 710SX2's bent one by 6.
    bend = max(abs(q[0] * top[1] - q[1] * top[0]) / length for q in line)
    if bend < 0.03:
        if abs(lean) < 1:
            return yoke, lean
        c, s = math.cos(math.radians(lean)), math.sin(math.radians(lean))
        place = lambda y, z: (c * y - s * z, s * y + c * z)
    else:
        # Bent: each point goes where it lies along the line, as far to its
        # side, the line ending in the middle of the strap's top, which is
        # level. The strap and the pivots' ends stay as they are; the arms in
        # between are as long as from the pivots straight up to the strap.
        high = max(q[1] for q in rel)
        strap = [q[0] for q in rel if q[1] > high - 0.02]
        top = ((min(strap) + max(strap)) / 2, high)
        length = math.hypot(top[0], top[1])
        lean = math.degrees(math.atan2(top[0], top[1]))
        line = smooth(arms(length - 0.04) + [top])
        runs = [0.0]
        for i in range(1, len(line)):
            runs.append(runs[-1] + math.hypot(line[i][0] - line[i - 1][0], line[i][1] - line[i - 1][1]))
        low, high = 0.05, 0.06  # the pivots' end, the strap's, kept whole
        span = runs[-1] - low - high

        def fit(run):
            if run <= low:
                return run
            if run >= runs[-1] - high:
                return run - runs[-1] + length
            return low + (run - low) * (length - low - high) / span

        def place(y, z):
            best = None
            for i in range(len(line) - 1):
                a, b = line[i], line[i + 1]
                d = (b[0] - a[0], b[1] - a[1])
                n = math.hypot(*d)
                if n < 1e-9:
                    continue
                t = ((y - a[0]) * d[0] + (z - a[1]) * d[1]) / (n * n)
                t = max(t, 0.0) if i == len(line) - 2 else min(t, 1.0) if i == 0 else min(max(t, 0.0), 1.0)
                cy, cz = a[0] + t * d[0], a[1] + t * d[1]
                gone = (y - cy) ** 2 + (z - cz) ** 2
                if best is None or gone < best[0]:
                    side = ((y - cy) * d[1] - (z - cz) * d[0]) / n
                    best = (gone, side, runs[i] + t * n)
            return best[1], fit(best[2])

    m = conv.Mesh()
    for t in yoke.tris:
        moved = []
        for p in t:
            y, z = place(p[1] - py, p[2] - pz)
            moved.append((p[0], py + y, pz + z))
        m.tris.append(tuple(moved))
    return m, lean


def build(entry, parts):
    name, _, front, yoke_dir, *_ = entry
    r = turn(front, yoke_dir)
    r = [[c * SCALE.get(name, 1) for c in row] for row in r]
    parts = [piece for part in parts for piece in pieces(part)]
    # Metres, GDTF's axes.
    parts = [[tuple(tuple(sum(r[i][k] * p[k] for k in range(3)) / 1000 for i in range(3)) for p in t) for t in part] for part in parts]
    bounds = []
    for part in parts:
        pts = [p for t in part for p in t]
        bounds.append(([min(p[i] for p in pts) for i in range(3)], [max(p[i] for p in pts) for i in range(3)]))
    # The yoke is what reaches well above the body, up to the clamp.
    zhi = max(b[1][2] for b in bounds)
    # It is the piece reaching the top, and what sits wholly up there with it
    # (the clamp) and holds to it.
    yoke_ids = [i for i in range(len(parts)) if bounds[i][1][2] > zhi - 0.02 or bounds[i][0][2] > zhi - 0.1]
    if not yoke_ids:
        raise RuntimeError(name + ": no yoke found")
    kept, apart = held([parts[i] for i in yoke_ids])
    yoke = conv.Mesh()
    body = conv.Mesh()
    for part in kept:
        yoke.tris += part
    for part in [parts[i] for i in range(len(parts)) if i not in yoke_ids] + apart:
        body.tris += part
    blo, bhi = body.bounds()
    # Where the light leaves: the middle of the body's front.
    front_pts = [p for t in body.tris for p in t if p[1] < blo[1] + 0.03]
    lens = ((min(p[0] for p in front_pts) + max(p[0] for p in front_pts)) / 2, blo[1],
            (min(p[2] for p in front_pts) + max(p[2] for p in front_pts)) / 2)
    return place(entry, yoke, body, lens, find_pivot(yoke))


def place(entry, yoke, body, lens, pivot, plumbed=False):
    """The fixture of a yoke and a body set level, as the CAD draws them, the
    middle of its lens and its pivots (GDTF's axes, metres): its description,
    models and their places, and how far its yoke leaned. A yoke `plumbed`
    already is left as it is."""
    name, _, _, _, watts, kg, (lo_angle, hi_angle), is_field, lens_r, long_name = entry
    yoke, lean = (yoke, 0.0) if plumbed else plumb(yoke, pivot)
    top = yoke.bounds()[1][2]
    # Hung from the pipe, its axis the origin: the yoke's top against the
    # tube's underside, the pivots right under it.
    yoke = yoke.moved(-pivot[0], -pivot[1], STRAP - top)
    piv = (0.0, 0.0, STRAP - top + pivot[2])
    body = body.moved(-pivot[0], -pivot[1], -pivot[2])
    yoke_mesh, yc, ys = conv.centred(yoke)
    body_mesh, bc, bs = conv.centred(body)
    yoke_at = conv.T(*yc)
    pivot_at = conv.mul(conv.mul(conv.T(-yc[0], -yc[1], -yc[2]), conv.T(*piv)), conv.Rx(TIP))
    body_at = conv.T(*bc)
    lens_local = tuple(lens[i] - pivot[i] - bc[i] for i in range(3))
    beam_at = conv.mul(conv.T(*lens_local), conv.BEAM_OUT)

    if is_field:
        field = (lo_angle + hi_angle) / 2
        beam = round(field * 0.7, 1)
        beam_type = "Spot"
    else:
        beam = (lo_angle + hi_angle) / 2
        field = round(beam * 1.4, 1)
        beam_type = "Fresnel"
    files = {"yoke": conv.glb(yoke_mesh, (0.12, 0.12, 0.13)), "body": conv.glb(body_mesh, (0.1, 0.1, 0.11))}
    type_id = uuid.uuid5(NAMESPACE, name)
    model = lambda n, f, s: f'<Model Name="{n}" Length="{s[0]:.4f}" Width="{s[1]:.4f}" Height="{s[2]:.4f}" PrimitiveType="Undefined" File="{f}"/>'
    xml = conv_xml(name, long_name, type_id, watts, kg, beam, field, beam_type, lens_r,
                   model("Yoke", "yoke", ys), model("Body", "body", bs), yoke_at, pivot_at, body_at, beam_at,
                   (lo_angle, hi_angle))
    placed = [(yoke_mesh, yoke_at), (body_mesh, conv.mul(conv.mul(yoke_at, pivot_at), body_at))]
    return xml, files, placed, lean


def refit(path):
    """A fixture this made earlier, again from its file alone: its yoke and its
    body set back level about its pivots, as the CAD drew them. None for a file
    it did not make."""
    with zipfile.ZipFile(path) as z:
        xml = z.read("description.xml").decode()
        name = re.search(r'<FixtureType Name="([^"]+)"', xml).group(1)
        entry = next((e for e in FIXTURES if e[0] == name), None)
        if entry is None or "from Robert Juliat's CAD model" not in xml:
            return None

        columns = re.search(r'<Beam [^>]*?Position="\{[^}]*\}\{[^,}]*,[^,}]*,1,', xml) is not None

        def at(geometry):
            found = re.search(r'<(?:Geometry|Beam) Name="' + geometry + r'"[^>]*?Position="([^"]+)"', xml)
            if not found:
                return None
            m = [[float(v) for v in row.split(",")] for row in re.findall(r"\{([^}]*)\}", found.group(1))]
            if columns:
                return m  # made up to LXCAD 6.0.2: the axes down the columns
            return [[m[j][i] if i < 3 and j < 3 else m[i][j] for j in range(4)] for i in range(4)]

        def world(model, m):
            mesh = conv.Mesh()
            for part in read_glb_parts(z.read(f"models/gltf/{model}.glb")):
                for t in part:
                    mesh.tris.append(tuple(tuple(m[i][0] * p[0] - m[i][1] * p[2] + m[i][2] * p[1] + m[i][3] for i in range(3)) for p in t))
            return mesh

        yoke_at, pivot_at = at("Yoke"), at("Pivot")
        body_w = conv.mul(conv.mul(yoke_at, pivot_at), at("Body")) if pivot_at else conv.mul(yoke_at, at("Body"))
        yoke, body = world("yoke", yoke_at), world("body", body_w)
        beam_w = conv.mul(body_w, at("Beam"))
    kept, apart = held(pieces(yoke.tris))
    yoke = conv.Mesh()
    for part in kept:
        yoke.tris += part
    pivot = tuple(conv.mul(yoke_at, pivot_at)[i][3] for i in range(3)) if pivot_at else find_pivot(yoke)
    # Back level: the body's turn (its tip) undone about the pivots.
    turn_ = [row[:3] for row in body_w[:3]]
    tip = conv.Rx(TIP)
    if any(abs(turn_[i][j] - tip[i][j]) > 1e-4 for i in range(3) for j in range(3)):
        raise RuntimeError(name + ": its body is not tipped as this tips it")
    level = lambda p: tuple(pivot[i] + sum(turn_[k][i] * (p[k] - pivot[k]) for k in range(3)) for i in range(3))
    flat = conv.Mesh()
    flat.tris = [tuple(level(p) for p in t) for t in body.tris]
    for part in apart:
        flat.tris += part
    lens = level(tuple(beam_w[i][3] for i in range(3)))
    # Pivots of their own: made by this as it is now, its yoke plumb already.
    return place(entry, yoke, flat, lens, pivot, plumbed=pivot_at is not None)


def write(target, xml, files, placed):
    with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED) as g:
        g.writestr("description.xml", xml)
        g.writestr("thumbnail.png", conv.thumbnail(placed))
        for n, data in files.items():
            g.writestr(f"models/gltf/{n}.glb", data)


def conv_xml(name, long_name, type_id, watts, kg, beam, field, beam_type, lens_r, yoke_model, body_model, yoke_at, pivot_at, body_at, beam_at, reach):
    t = conv.text
    # Its zoom (a Fresnel's spot to flood) is turned by hand.
    zoom_group, zoom_attribute, zoom_channel = conv.manual_zoom(reach, "Beam")
    return f"""<?xml version="1.0" encoding="UTF-8"?>
<GDTF DataVersion="1.2">
  <FixtureType Name="{name}" ShortName="{name}" LongName="{long_name}" Manufacturer="Robert Juliat" Description="{long_name}. Made by LXCAD from Robert Juliat's CAD model." FixtureTypeID="{type_id}" Thumbnail="thumbnail" RefFT="" CanHaveChildren="Yes">
    <AttributeDefinitions>
      <ActivationGroups/>
      <FeatureGroups>
        <FeatureGroup Name="Dimmer" Pretty="Dimmer"><Feature Name="Dimmer"/></FeatureGroup>{zoom_group}
      </FeatureGroups>
      <Attributes>
        <Attribute Name="Dimmer" Pretty="Dim" Feature="Dimmer.Dimmer" PhysicalUnit="LuminousIntensity"/>{zoom_attribute}
      </Attributes>
    </AttributeDefinitions>
    <Wheels/>
    <PhysicalDescriptions>
      <Emitters/><Filters/><ColorSpace Mode="sRGB"/><DMXProfiles/><CRIs/>
      <Connectors><Connector Name="Power" Type="Schuko"/></Connectors>
      <Properties>
        <OperatingTemperature Low="0" High="40"/>
        <Weight Value="{kg}"/>
        <PowerConsumption Value="{watts}"/>
        <LegHeight Value="0"/>
      </Properties>
    </PhysicalDescriptions>
    <Models>
      {yoke_model}
      {body_model}
    </Models>
    <Geometries>
      <Geometry Name="Yoke" Model="Yoke" Position="{t(yoke_at)}">
        <Geometry Name="Pivot" Position="{t(pivot_at)}">
          <Geometry Name="Body" Model="Body" Position="{t(body_at)}">
            <Beam Name="Beam" Model="" Position="{t(beam_at)}" LampType="Tungsten" PowerConsumption="{watts}" LuminousFlux="{watts * 20}" ColorTemperature="3200" BeamAngle="{beam}" FieldAngle="{field}" BeamRadius="{lens_r}" BeamType="{beam_type}" ColorRenderingIndex="100"/>
          </Geometry>
        </Geometry>
      </Geometry>
    </Geometries>
    <DMXModes>
      <DMXMode Name="Dimmer" Geometry="Yoke">
        <DMXChannels>
          <DMXChannel DMXBreak="1" Offset="1" Highlight="255/1" Geometry="Beam">
            <LogicalChannel Attribute="Dimmer" Snap="No" Master="Grand" MibFade="0" DMXChangeTimeLimit="0">
              <ChannelFunction Name="Dimmer" Attribute="Dimmer" OriginalAttribute="" DMXFrom="0/1" Default="0/1" PhysicalFrom="0" PhysicalTo="1" RealFade="0" RealAcceleration="0">
                <ChannelSet Name="Closed" DMXFrom="0/1" WheelSlotIndex="0"/>
                <ChannelSet Name="" DMXFrom="1/1" WheelSlotIndex="0"/>
                <ChannelSet Name="Open" DMXFrom="255/1" WheelSlotIndex="0"/>
              </ChannelFunction>
            </LogicalChannel>
          </DMXChannel>{zoom_channel}
        </DMXChannels>
        <Relations/>
        <FTMacros/>
      </DMXMode>
    </DMXModes>
    <Revisions><Revision Text="Made by LXCAD from Robert Juliat's CAD kit" Date="2026-12-11T12:00:00" UserID="0"/></Revisions>
    <FTPresets/>
    <Protocols/>
  </FixtureType>
</GDTF>
"""


def target_of(out, name):
    return os.path.join(out, "Robert_Juliat@" + name.replace(" ", "_") + "@Rig_Plan_1.gdtf")


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    if sys.argv[1] == "--refit":
        out = sys.argv[2] if len(sys.argv) > 2 else os.path.expanduser("~/.local/share/lxplot/library")
        only = set(sys.argv[3:])
        for entry in FIXTURES:
            target = target_of(out, entry[0])
            if (only and entry[0] not in only) or not os.path.exists(target):
                continue
            made = refit(target)
            if made is None:
                print(f"{target}: not made by this, left as it is", file=sys.stderr)
                continue
            xml, files, placed, lean = made
            write(target, xml, files, placed)
            print(f"{target} (its yoke leaned {lean:.1f} degrees)")
        return 0
    kit = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.expanduser("~/.local/share/lxplot/library")
    only = set(sys.argv[3:])
    os.makedirs(out, exist_ok=True)
    with zipfile.ZipFile(kit) as z, tempfile.TemporaryDirectory() as tmp:
        names = {n.split("/", 1)[1]: n for n in z.namelist() if "/" in n and "__MACOSX" not in n}
        for entry in FIXTURES:
            if only and entry[0] not in only:
                continue
            member = names.get(entry[1])
            if not member:
                print(f"{entry[0]}: {entry[1]} is not in the kit", file=sys.stderr)
                continue
            path = os.path.join(tmp, os.path.basename(member))
            with open(path, "wb") as f:
                f.write(z.read(member))
            parts = read_step(path) if path.lower().endswith(".step") else read_3ds(path)
            xml, files, placed, lean = build(entry, parts)
            target = target_of(out, entry[0])
            write(target, xml, files, placed)
            print(f"{target} (its yoke leaned {lean:.1f} degrees)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
