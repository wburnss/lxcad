#!/usr/bin/env python3
"""Makes GDTF files for Robert Juliat's tungsten profiles and Fresnels from the
3D models in Robert Juliat's own CAD kit, for your Rig Plan library.

    tools/import-robert-juliat.py RJ_CAD_Files.zip [library folder]

The kit is free to download from robertjuliat.fr (Téléchargements, "Fichiers
CAO 2D & 3D"); its files are Robert Juliat's, so they are not shipped with Rig
Plan: this turns your copy into fixtures in your library, by default
~/.local/share/rigplan/library.

Its .3ds models are read with assimp (the assimp command); the models only
there as .STEP (the 700SX2 profiles, the 329H) need OpenCASCADE's Python
bindings: pip install cadquery-ocp.

Each fixture hangs from its yoke with its body tipped 45 degrees toward the
front, as the generic ones made by make-conventionals.py do, and carries the
weight, power and angles of its datasheet.
"""
import importlib.util
import json
import math
import os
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


def build(entry, parts):
    name, _, front, yoke_dir, watts, kg, (lo_angle, hi_angle), is_field, lens_r, long_name = entry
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
    zlo = min(b[0][2] for b in bounds)
    zhi = max(b[1][2] for b in bounds)
    # It is the piece reaching the top, and what sits wholly up there with it (the clamp).
    yoke_ids = [i for i in range(len(parts)) if bounds[i][1][2] > zhi - 0.02 or bounds[i][0][2] > zhi - 0.1]
    body_ids = [i for i in range(len(parts)) if i not in yoke_ids]
    if not yoke_ids:
        raise RuntimeError(name + ": no yoke found")
    yoke = conv.Mesh()
    body = conv.Mesh()
    for i in yoke_ids:
        yoke.tris += parts[i]
    for i in body_ids:
        body.tris += parts[i]
    ylo, yhi = yoke.bounds()
    blo, bhi = body.bounds()
    # The clamp: the middle of the yoke's top. The pivots: a little above the
    # ends of the yoke's arms, where its bolts go through.
    arm = [p for t in yoke.tris for p in t if p[2] < ylo[2] + 0.06]
    pivot = ((ylo[0] + yhi[0]) / 2, sum(p[1] for p in arm) / len(arm), ylo[2] + 0.03)
    topmost = [p for t in yoke.tris for p in t if p[2] > yhi[2] - 0.02]
    clamp = (sum(p[0] for p in topmost) / len(topmost), sum(p[1] for p in topmost) / len(topmost), yhi[2])
    # Where the light leaves: the middle of the body's front.
    front_pts = [p for t in body.tris for p in t if p[1] < blo[1] + 0.03]
    lens = ((min(p[0] for p in front_pts) + max(p[0] for p in front_pts)) / 2, blo[1],
            (min(p[2] for p in front_pts) + max(p[2] for p in front_pts)) / 2)

    yoke = yoke.moved(-clamp[0], -clamp[1], -clamp[2])
    body = body.moved(-pivot[0], -pivot[1], -pivot[2])
    yoke_mesh, yc, ys = conv.centred(yoke)
    body_mesh, bc, bs = conv.centred(body)
    yoke_at = conv.T(*yc)
    piv = (pivot[0] - clamp[0], pivot[1] - clamp[1], pivot[2] - clamp[2])
    body_at = conv.mul(conv.mul(conv.mul(conv.T(-yc[0], -yc[1], -yc[2]), conv.T(*piv)), conv.Rx(TIP)), conv.T(*bc))
    lens_local = (lens[0] - pivot[0] - bc[0], lens[1] - pivot[1] - bc[1], lens[2] - pivot[2] - bc[2])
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
                   model("Yoke", "yoke", ys), model("Body", "body", bs), yoke_at, body_at, beam_at)
    placed = [(yoke_mesh, yoke_at), (body_mesh, conv.mul(yoke_at, body_at))]
    return xml, files, placed


def conv_xml(name, long_name, type_id, watts, kg, beam, field, beam_type, lens_r, yoke_model, body_model, yoke_at, body_at, beam_at):
    t = conv.text
    return f"""<?xml version="1.0" encoding="UTF-8"?>
<GDTF DataVersion="1.2">
  <FixtureType Name="{name}" ShortName="{name}" LongName="{long_name}" Manufacturer="Robert Juliat" Description="{long_name}. Made by Rig Plan from Robert Juliat's CAD model." FixtureTypeID="{type_id}" Thumbnail="thumbnail" RefFT="" CanHaveChildren="Yes">
    <AttributeDefinitions>
      <ActivationGroups/>
      <FeatureGroups>
        <FeatureGroup Name="Dimmer" Pretty="Dimmer"><Feature Name="Dimmer"/></FeatureGroup>
      </FeatureGroups>
      <Attributes>
        <Attribute Name="Dimmer" Pretty="Dim" Feature="Dimmer.Dimmer" PhysicalUnit="LuminousIntensity"/>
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
        <Geometry Name="Body" Model="Body" Position="{t(body_at)}">
          <Beam Name="Beam" Model="" Position="{t(beam_at)}" LampType="Tungsten" PowerConsumption="{watts}" LuminousFlux="{watts * 20}" ColorTemperature="3200" BeamAngle="{beam}" FieldAngle="{field}" BeamRadius="{lens_r}" BeamType="{beam_type}" ColorRenderingIndex="100"/>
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
          </DMXChannel>
        </DMXChannels>
        <Relations/>
        <FTMacros/>
      </DMXMode>
    </DMXModes>
    <Revisions><Revision Text="Made by Rig Plan from Robert Juliat's CAD kit" Date="2026-12-11T12:00:00" UserID="0"/></Revisions>
    <FTPresets/>
    <Protocols/>
  </FixtureType>
</GDTF>
"""


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    kit = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.expanduser("~/.local/share/rigplan/library")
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
            xml, files, placed = build(entry, parts)
            target = os.path.join(out, "Robert_Juliat@" + entry[0].replace(" ", "_") + "@Rig_Plan_1.gdtf")
            with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED) as g:
                g.writestr("description.xml", xml)
                g.writestr("thumbnail.png", conv.thumbnail(placed))
                for n, data in files.items():
                    g.writestr(f"models/gltf/{n}.glb", data)
            print(target)
    return 0


if __name__ == "__main__":
    sys.exit(main())
