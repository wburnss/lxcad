#!/usr/bin/env python3
"""Writes the generic conventional fixtures LXPlot ships with: PAR 64s,
profiles of the 614 and 714 kind, and PCs, as GDTF 1.2 files in
resources/conventional/.

Each has 3D models built here from cylinders and boxes (the can of a PAR,
the lamp house, shutters and zoom barrel of a profile, the lens of a PC, the
yoke of them all), as glTF binaries in the archive, so the 3D view,
the PDF's 3D page and the plan symbol show its real shape. It is one dimmer
channel with its weight, power and beam, hung from its yoke with its body
tipped 45 degrees toward the front (-Y), the way it is usually focused.

The origin is the pipe's axis, the yoke's strap against the underside of the
48 mm tube (no clamp: the simulation has no use for one). Between the yoke
and the body a "Pivot" geometry without a model sits on the knobs' axis, so
a fixture's tilt in LXPlot turns the body there, the yoke still hanging.

Run it again after changing it; the files are committed.
"""
import io
import json
import math
import os
import struct
import sys
import uuid
import zipfile

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "resources", "conventional")
NAMESPACE = uuid.UUID("6f1d6c0e-2a3b-4f61-9d2e-7c1b5a4e8d10")
TIP = 45      # degrees the body is tipped toward the front
SIDES = 28    # round things are this many flat sides

# ---------------------------------------------------------------- meshes
# In GDTF's axes (metres): X across, Y front (-) to back (+), Z up.


class Mesh:
    def __init__(self):
        self.tris = []  # each three (x, y, z) points, counter-clockwise from outside

    def add(self, other):
        self.tris += other.tris
        return self

    def quad(self, a, b, c, d):
        self.tris += [(a, b, c), (a, c, d)]

    def moved(self, dx, dy, dz):
        m = Mesh()
        m.tris = [tuple((p[0] + dx, p[1] + dy, p[2] + dz) for p in t) for t in self.tris]
        return m

    def scaled(self, s):
        m = Mesh()
        m.tris = [tuple((p[0] * s, p[1] * s, p[2] * s) for p in t) for t in self.tris]
        return m

    def bounds(self):
        pts = [p for t in self.tris for p in t]
        lo = tuple(min(p[i] for p in pts) for i in range(3))
        hi = tuple(max(p[i] for p in pts) for i in range(3))
        return lo, hi


def box(cx, cy, cz, sx, sy, sz):
    x0, x1, y0, y1, z0, z1 = cx - sx / 2, cx + sx / 2, cy - sy / 2, cy + sy / 2, cz - sz / 2, cz + sz / 2
    m = Mesh()
    p = lambda i, j, k: (x1 if i else x0, y1 if j else y0, z1 if k else z0)
    m.quad(p(0, 0, 0), p(1, 0, 0), p(1, 0, 1), p(0, 0, 1))  # front (-y)
    m.quad(p(1, 1, 0), p(0, 1, 0), p(0, 1, 1), p(1, 1, 1))  # back
    m.quad(p(0, 1, 0), p(0, 0, 0), p(0, 0, 1), p(0, 1, 1))  # left
    m.quad(p(1, 0, 0), p(1, 1, 0), p(1, 1, 1), p(1, 0, 1))  # right
    m.quad(p(0, 0, 1), p(1, 0, 1), p(1, 1, 1), p(0, 1, 1))  # top
    m.quad(p(0, 1, 0), p(1, 1, 0), p(1, 0, 0), p(0, 0, 0))  # bottom
    return m


def frustum(axis, a0, a1, r0, r1, cu=0.0, cv=0.0, caps=True, sides=SIDES):
    """Round along `axis` ('x', 'y' or 'z') from a0 (radius r0) to a1 (radius r1)."""
    def at(a, r, k):
        t = 2 * math.pi * k / sides
        u, v = cu + r * math.cos(t), cv + r * math.sin(t)
        return {"x": (a, u, v), "y": (u, a, v), "z": (u, v, a)}[axis]
    m = Mesh()
    for k in range(sides):
        a, b = at(a0, r0, k), at(a0, r0, k + 1)
        c, d = at(a1, r1, k + 1), at(a1, r1, k)
        m.quad(a, b, c, d)
        if caps:
            m.tris.append((at(a0, 0, 0), b, a))
            m.tris.append((at(a1, 0, 0), d, c))
    # The winding above faces out for axes x and z; y is mirrored.
    if axis == "y":
        m.tris = [(t[0], t[2], t[1]) for t in m.tris]
    return m


def frame(cy, size, bar, thick):
    """A colour frame holder: a square of four bars across the front."""
    h = size / 2
    return (box(0, cy, h - bar / 2, size, thick, bar).add(box(0, cy, -h + bar / 2, size, thick, bar))
            .add(box(-h + bar / 2, cy, 0, bar, thick, size)).add(box(h - bar / 2, cy, 0, bar, thick, size)))


STRAP = -0.024  # the top of the yoke's strap: under the 48 mm tube whose axis is the origin


def yoke(half_width, drop):
    """The yoke under the pipe (the origin), down to the pivots, `drop` under its strap."""
    w = half_width
    m = Mesh()
    m.add(box(0, 0, STRAP - 0.006, 2 * w + 0.012, 0.035, 0.012))   # the strap across
    for s in (-1, 1):
        m.add(box(s * w, 0, STRAP - drop / 2, 0.012, 0.035, drop + 0.012))  # its arms
        m.add(frustum("x", s * (w + 0.006), s * (w + 0.04), 0.028, 0.028, 0.0, STRAP - drop))  # the locking knobs
    return m


def par64():
    r = 0.118
    body = frustum("y", -0.19, 0.13, r, r, caps=False)
    body.add(frustum("y", 0.13, 0.20, r, 0.055, caps=False))        # its back, to the lamp base
    body.add(frustum("y", 0.20, 0.245, 0.04, 0.035))                # the ceramic socket
    body.add(frustum("y", -0.205, -0.19, r + 0.012, r + 0.012))     # the front ring
    body.add(frame(-0.215, 0.26, 0.025, 0.008))
    body.add(box(0, -0.205, r + 0.02, 0.05, 0.02, 0.025))           # the frame's latch
    lens = frustum("y", -0.2, -0.194, r - 0.008, r - 0.008)         # the lamp's face
    return body, lens, r + 0.016, -0.2


def profile(s):
    """A 614 kind of profile at s = 1; a 714 kind is bigger."""
    body = box(0, 0.21, 0.0, 0.26, 0.32, 0.30)                      # the lamp house
    body.add(box(0, 0.21, 0.165, 0.20, 0.26, 0.03))                 # its cooling top
    body.add(frustum("y", 0.37, 0.41, 0.035, 0.03))                 # the lamp's knob, behind
    body.add(box(0, 0.42, 0.0, 0.14, 0.02, 0.10))                   # the back handle's grip
    body.add(box(0, 0.40, 0.06, 0.14, 0.04, 0.015)).add(box(0, 0.40, -0.06, 0.14, 0.04, 0.015))
    body.add(box(0, 0.01, 0.0, 0.20, 0.08, 0.20))                   # the gate
    for dx, dz, sx, sz in ((0, 0.125, 0.07, 0.05), (0, -0.125, 0.07, 0.05), (0.125, 0, 0.05, 0.07), (-0.125, 0, 0.05, 0.07)):
        body.add(box(dx, -0.005 + 0.012 * (abs(dz) > 0), dz, sx, 0.012, sz))  # the four shutters' handles
    body.add(box(0, 0.04, 0.11, 0.13, 0.006, 0.03))                 # the gobo slot's plate
    lens = frustum("y", -0.24, -0.03, 0.085, 0.085, caps=False)     # the zoom barrel
    lens.add(frustum("y", -0.43, -0.22, 0.092, 0.092, caps=False))  # its front tube
    lens.add(frustum("y", -0.45, -0.43, 0.105, 0.105))              # the lens ring
    for y in (-0.12, -0.33):                                        # the zoom knobs, underneath
        lens.add(frustum("z", -0.10, -0.135, 0.016, 0.016, 0.0, y))
        lens.add(frustum("z", -0.135, -0.15, 0.022, 0.022, 0.0, y))
    lens.add(frame(-0.465, 0.23, 0.022, 0.008))
    # Held on the lamp house, clear of the shutters: the pivots 15 cm behind the gate.
    back = 0.15
    return body.moved(0, -back, 0).scaled(s), lens.moved(0, -back, 0).scaled(s), 0.13 * s + 0.016, (-0.45 - back) * s


def pc(s):
    body = box(0, 0.02, 0.0, 0.25, 0.30, 0.27)                      # the housing
    for k in range(4):                                              # its vents on top
        body.add(box(0, -0.08 + 0.06 * k, 0.145, 0.19, 0.02, 0.02))
    body.add(box(0, 0.19, 0.0, 0.12, 0.02, 0.09))                   # the back handle
    body.add(box(0, 0.18, 0.05, 0.12, 0.03, 0.012)).add(box(0, 0.18, -0.05, 0.12, 0.03, 0.012))
    body.add(box(0, 0.0, -0.145, 0.03, 0.18, 0.02))                 # the focus slot
    body.add(frustum("z", -0.155, -0.19, 0.02, 0.02, 0.0, -0.03))   # its knob
    lens = frustum("y", -0.19, -0.13, 0.115, 0.115, caps=False)     # the lens's barrel
    lens.add(frustum("y", -0.18, -0.175, 0.105, 0.105))             # the pebbled lens
    lens.add(frame(-0.2, 0.25, 0.024, 0.008))
    return body.scaled(s), lens.scaled(s), 0.125 * s + 0.016, -0.18 * s


def blinder(across, up):
    """A molefay: PAR36 DWE lamps in square cells, `across` by `up`, facing the front."""
    pitch, border, depth = 0.17, 0.016, 0.16
    w, h = across * pitch + 2 * border, up * pitch + 2 * border
    front = -depth / 2
    cell = 0.075                                                    # how deep the cells are
    body = box(0, (front + cell + depth / 2) / 2, 0, w, depth / 2 - front - cell, h)  # the housing, behind them
    bar = 0.012
    for k in range(across + 1):                                     # the cells' walls, a square grid
        x = -w / 2 + border + k * pitch if 0 < k < across else (-w / 2 + bar / 2 if k == 0 else w / 2 - bar / 2)
        body.add(box(x, front + cell / 2, 0, bar if 0 < k < across else bar, cell, h))
    for k in range(up + 1):
        z = -h / 2 + border + k * pitch if 0 < k < up else (-h / 2 + bar / 2 if k == 0 else h / 2 - bar / 2)
        body.add(box(0, front + cell / 2, z, w, cell, bar))
    cells = []
    lens = Mesh()
    for i in range(across):
        for j in range(up):
            cx, cz = -w / 2 + border + pitch * (i + 0.5), -h / 2 + border + pitch * (j + 0.5)
            cells.append((cx, cz))
            body.add(frustum("y", front + 0.004, front + 0.07, 0.076, 0.04, cx, cz, caps=False))  # the reflector
            lens.add(frustum("y", front + 0.03, front + 0.038, 0.061, 0.061, cx, cz))            # the lamp's face
            lens.add(frustum("y", front + 0.024, front + 0.03, 0.045, 0.061, cx, cz, caps=False))  # its dome
            lens.add(frustum("y", front + 0.038, front + 0.07, 0.061, 0.04, cx, cz, caps=False))   # its back
    for k in range(int(w / 0.03)):                                  # the cooling ribs behind
        body.add(box(-w / 2 + 0.03 * (k + 0.5), depth / 2 + 0.01, 0, 0.005, 0.02, h - 0.03))
    body.add(frustum("y", depth / 2, depth / 2 + 0.035, 0.014, 0.012, w / 2 - 0.04, -h / 2 + 0.04))  # the cable gland
    for sgn in (-1, 1):                                             # the plates the yoke holds
        body.add(box(sgn * (w / 2 + 0.004), 0, 0, 0.008, 0.09, 0.09))
    return body, lens, w / 2 + 0.014, front, {"tip": 0, "cells": cells, "radius": 0.061}


# name, long name, watts, kg, beam, field, beam type, shape
FIXTURES = [
    ("PAR 64 CP60", "PAR 64, 1 kW CP60 (very narrow spot)", 1000, 3.2, 10, 14, "Wash", par64),
    ("PAR 64 CP61", "PAR 64, 1 kW CP61 (narrow spot)", 1000, 3.2, 13, 18, "Wash", par64),
    ("PAR 64 CP62", "PAR 64, 1 kW CP62 (medium flood)", 1000, 3.2, 24, 34, "Wash", par64),
    ("Profile 614", "Profile 1 kW, zoom 16-35 degrees (614 kind)", 1000, 11.5, 25, 35, "Spot", lambda: profile(1.0)),
    ("Profile 714", "Profile 2 kW, zoom 15-40 degrees (714 kind)", 2000, 22.0, 27, 40, "Spot", lambda: profile(1.25)),
    ("PC 1 kW", "Pebble convex 1 kW, 8-60 degrees", 1000, 6.5, 30, 45, "PC", lambda: pc(1.0)),
    ("PC 2 kW", "Pebble convex 2 kW, 7-55 degrees", 2000, 11.0, 30, 45, "PC", lambda: pc(1.2)),
    ("Blinder 2-lite DWE", "2-lite blinder (molefay), 2 x 650 W PAR36 DWE", 1300, 4.0, 45, 65, "Wash", lambda: blinder(2, 1)),
    ("Blinder 4-lite DWE", "4-lite blinder (molefay), 4 x 650 W PAR36 DWE", 2600, 6.5, 45, 65, "Wash", lambda: blinder(2, 2)),
]

# Zoomed by hand, narrowest to widest, degrees (their long names say so too).
ZOOM = {"Profile 614": (16, 35), "Profile 714": (15, 40), "PC 1 kW": (8, 60), "PC 2 kW": (7, 55)}


def manual_zoom(reach, geometry):
    """A zoom turned by hand, as GDTF tells one: its feature group, its
    attribute and a virtual channel (no DMX address) holding its reach in
    degrees, for the legend. Empty without one."""
    if not reach:
        return "", "", ""
    lo, hi = reach
    return ('\n        <FeatureGroup Name="Focus" Pretty="Focus"><Feature Name="Focus"/></FeatureGroup>',
            '\n        <Attribute Name="Zoom" Pretty="Zoom" Feature="Focus.Focus" PhysicalUnit="Angle"/>',
            f"""
          <DMXChannel DMXBreak="1" Offset="" Highlight="None" Geometry="{geometry}">
            <LogicalChannel Attribute="Zoom" Snap="No" Master="None" MibFade="0" DMXChangeTimeLimit="0">
              <ChannelFunction Name="Zoom" Attribute="Zoom" OriginalAttribute="" DMXFrom="0/1" Default="128/1" PhysicalFrom="{lo}" PhysicalTo="{hi}" RealFade="0" RealAcceleration="0"/>
            </LogicalChannel>
          </DMXChannel>""")


# ---------------------------------------------------------------- glTF


def glb(mesh, color):
    """A glTF binary of one mesh: GDTF's axes turned to glTF's (Y up), flat normals."""
    positions, normals = bytearray(), bytearray()
    lo, hi = [1e9] * 3, [-1e9] * 3
    for t in mesh.tris:
        g = [(p[0], p[2], -p[1]) for p in t]
        u = [g[1][i] - g[0][i] for i in range(3)]
        v = [g[2][i] - g[0][i] for i in range(3)]
        n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        length = math.sqrt(sum(c * c for c in n)) or 1
        n = tuple(c / length for c in n)
        for p in g:
            positions += struct.pack("<3f", *p)
            normals += struct.pack("<3f", *n)
            lo = [min(lo[i], p[i]) for i in range(3)]
            hi = [max(hi[i], p[i]) for i in range(3)]
    count = len(mesh.tris) * 3
    indices = struct.pack(f"<{count}I", *range(count))
    blob = bytes(positions) + bytes(normals) + indices
    doc = {
        "asset": {"version": "2.0", "generator": "LXCAD"},
        "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1}, "indices": 2, "material": 0, "mode": 4}]}],
        "materials": [{"pbrMetallicRoughness": {"baseColorFactor": list(color) + [1], "metallicFactor": 0.4, "roughnessFactor": 0.5}}],
        "buffers": [{"byteLength": len(blob)}],
        "bufferViews": [
            {"buffer": 0, "byteOffset": 0, "byteLength": len(positions), "target": 34962},
            {"buffer": 0, "byteOffset": len(positions), "byteLength": len(normals), "target": 34962},
            {"buffer": 0, "byteOffset": len(positions) + len(normals), "byteLength": len(indices), "target": 34963},
        ],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": count, "type": "VEC3", "min": lo, "max": hi},
            {"bufferView": 1, "componentType": 5126, "count": count, "type": "VEC3"},
            {"bufferView": 2, "componentType": 5125, "count": count, "type": "SCALAR"},
        ],
    }
    text = json.dumps(doc, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    blob += b"\0" * (-len(blob) % 4)
    out = struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(text) + 8 + len(blob))
    out += struct.pack("<II", len(text), 0x4E4F534A) + text
    out += struct.pack("<II", len(blob), 0x004E4942) + blob
    return out

# ---------------------------------------------------------------- placing


def mul(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(4)) for j in range(4)] for i in range(4)]


def T(x, y, z):
    return [[1, 0, 0, x], [0, 1, 0, y], [0, 0, 1, z], [0, 0, 0, 1]]


def Rx(degrees):
    a = math.radians(degrees)
    c, s = math.cos(a), math.sin(a)
    return [[1, 0, 0, 0], [0, c, -s, 0], [0, s, c, 0], [0, 0, 0, 1]]


# The beam leaves a geometry along its -Z; turned so it leaves along -Y, out of the lens.
BEAM_OUT = [[1, 0, 0, 0], [0, 0, 1, 0], [0, -1, 0, 0], [0, 0, 0, 1]]


def text(m):
    """A Position: GDTF has the axes in rows, the translation in the last column."""
    m = [[m[j][i] if i < 3 and j < 3 else m[i][j] for j in range(4)] for i in range(4)]
    return "".join("{" + ",".join(f"{v:.6g}" for v in row) + "}" for row in m)


def centred(mesh):
    """The mesh about the middle of its box, that middle, and its size."""
    lo, hi = mesh.bounds()
    c = tuple((lo[i] + hi[i]) / 2 for i in range(3))
    return mesh.moved(-c[0], -c[1], -c[2]), c, tuple(hi[i] - lo[i] for i in range(3))


def build(f):
    name, long_name, watts, kg, beam, field, beam_type, shape = f
    body, lens, half_width, front, *more = shape()
    more = more[0] if more else {}
    tip = more.get("tip", TIP)
    # The pivots hold the body on its sides, low enough that tipped it clears the strap.
    a = math.radians(tip)
    drop = max(p[1] * math.sin(a) + p[2] * math.cos(a) for t in body.tris + lens.tris for p in t) + 0.04
    yoke_mesh, yc, ys = centred(yoke(half_width, drop))
    body_mesh, bc, bs = centred(body)
    lens_mesh, lc, ls = centred(lens)
    # The pipe's axis at the origin; the body turns about the pivots (a
    # geometry of their own, on the knobs' axis), under it.
    yoke_at = T(*yc)
    pivot_at = mul(mul(T(-yc[0], -yc[1], -yc[2]), T(0, 0, STRAP - drop)), Rx(tip))
    body_at = T(*bc)
    lens_at = mul(T(-bc[0], -bc[1], -bc[2]), T(*lc))
    # A beam out of each lamp: one, or one a cell.
    cells = more.get("cells", [(0, 0)])
    beams_at = [mul(mul(T(-lc[0], -lc[1], -lc[2]), T(cx, front, cz)), BEAM_OUT) for cx, cz in cells]
    radius = more.get("radius", 0.1 if "PAR" in name else 0.085)
    each = watts // len(cells)
    beam_xml = "\n".join(
        f'              <Beam Name="Beam{"" if len(cells) == 1 else " " + str(k + 1)}" Model="" Position="{text(m)}" LampType="Tungsten" PowerConsumption="{each}" LuminousFlux="{each * 20}" ColorTemperature="3200" BeamAngle="{beam}" FieldAngle="{field}" BeamRadius="{radius}" BeamType="{beam_type}" ColorRenderingIndex="100"/>'
        for k, m in enumerate(beams_at))
    channel_geometry = "Beam" if len(cells) == 1 else "Lens"
    zoom_group, zoom_attribute, zoom_channel = manual_zoom(ZOOM.get(name), channel_geometry)
    files = {
        "yoke": glb(yoke_mesh, (0.12, 0.12, 0.13)),
        "body": glb(body_mesh, (0.1, 0.1, 0.11)),
        "lens": glb(lens_mesh, (0.1, 0.1, 0.11)),
    }
    type_id = uuid.uuid5(NAMESPACE, name)
    model = lambda n, f, s: f'<Model Name="{n}" Length="{s[0]:.4f}" Width="{s[1]:.4f}" Height="{s[2]:.4f}" PrimitiveType="Undefined" File="{f}"/>'
    xml = f"""<?xml version="1.0" encoding="UTF-8"?>
<GDTF DataVersion="1.2">
  <FixtureType Name="{name}" ShortName="{name}" LongName="{long_name}" Manufacturer="Generic" Description="{long_name}, made by LXCAD" FixtureTypeID="{type_id}" Thumbnail="thumbnail" RefFT="" CanHaveChildren="Yes">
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
      {model("Yoke", "yoke", ys)}
      {model("Body", "body", bs)}
      {model("Lens", "lens", ls)}
    </Models>
    <Geometries>
      <Geometry Name="Yoke" Model="Yoke" Position="{text(yoke_at)}">
        <Geometry Name="Pivot" Position="{text(pivot_at)}">
          <Geometry Name="Body" Model="Body" Position="{text(body_at)}">
            <Geometry Name="Lens" Model="Lens" Position="{text(lens_at)}">
{beam_xml}
            </Geometry>
          </Geometry>
        </Geometry>
      </Geometry>
    </Geometries>
    <DMXModes>
      <DMXMode Name="Dimmer" Geometry="Yoke">
        <DMXChannels>
          <DMXChannel DMXBreak="1" Offset="1" Highlight="255/1" Geometry="{channel_geometry}">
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
    <Revisions><Revision Text="Made by LXCAD" Date="2026-12-11T12:00:00" UserID="0"/></Revisions>
    <FTPresets/>
    <Protocols/>
  </FixtureType>
</GDTF>
"""
    # Where each mesh is in the fixture, for the thumbnail.
    yoke_w = yoke_at
    body_w = mul(mul(yoke_w, pivot_at), body_at)
    lens_w = mul(body_w, lens_at)
    placed = [(yoke_mesh, yoke_w), (body_mesh, body_w), (lens_mesh, lens_w)]
    return xml, files, placed

# ---------------------------------------------------------------- thumbnail


def thumbnail(placed):
    """Its models seen from the front left and a little above, flat shaded."""
    size = 256
    yaw, pitch = math.radians(-35), math.radians(15)
    tris = []
    for mesh, m in placed:
        for t in mesh.tris:
            w = []
            for p in t:
                x = m[0][0] * p[0] + m[0][1] * p[1] + m[0][2] * p[2] + m[0][3]
                y = m[1][0] * p[0] + m[1][1] * p[1] + m[1][2] * p[2] + m[1][3]
                z = m[2][0] * p[0] + m[2][1] * p[1] + m[2][2] * p[2] + m[2][3]
                # Turned toward the viewer, who looks along +Y.
                x, y = x * math.cos(yaw) - y * math.sin(yaw), x * math.sin(yaw) + y * math.cos(yaw)
                y, z = y * math.cos(pitch) - z * math.sin(pitch), y * math.sin(pitch) + z * math.cos(pitch)
                w.append((x, y, z))
            tris.append(w)
    xs = [p[0] for t in tris for p in t]
    zs = [p[2] for t in tris for p in t]
    scale = size * 0.86 / max(max(xs) - min(xs), max(zs) - min(zs))
    cx, cz = (max(xs) + min(xs)) / 2, (max(zs) + min(zs)) / 2
    image = Image.new("RGBA", (size, size), (255, 255, 255, 0))
    draw = ImageDraw.Draw(image)
    light = (-0.4, -0.7, 0.6)
    for t in sorted(tris, key=lambda t: -sum(p[1] for p in t)):
        u = [t[1][i] - t[0][i] for i in range(3)]
        v = [t[2][i] - t[0][i] for i in range(3)]
        n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        length = math.sqrt(sum(c * c for c in n)) or 1
        n = [c / length for c in n]
        if n[1] > 0:
            n = [-c for c in n]
        shade = int(60 + 120 * max(0.0, sum(n[i] * light[i] for i in range(3))))
        pts = [(size / 2 + (p[0] - cx) * scale, size / 2 - (p[2] - cz) * scale) for p in t]
        draw.polygon(pts, fill=(shade, shade, shade + 4, 255))
    buffer = io.BytesIO()
    image.save(buffer, "PNG")
    return buffer.getvalue()


def main():
    os.makedirs(OUT, exist_ok=True)
    for f in FIXTURES:
        xml, files, placed = build(f)
        path = os.path.join(OUT, "Generic@" + f[0].replace(" ", "_") + "@Rig_Plan_1.gdtf")
        entries = [("description.xml", xml.encode()), ("thumbnail.png", thumbnail(placed))]
        entries += [(f"models/gltf/{n}.glb", data) for n, data in files.items()]
        with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
            # Fixed times, so the files only change when what is in them does.
            for entry, data in entries:
                info = zipfile.ZipInfo(entry, date_time=(2026, 12, 11, 12, 0, 0))
                info.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(info, data)
        print(path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
