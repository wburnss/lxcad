#!/usr/bin/env python3
"""Oxo ColorZoom 180 W as GDTF 1.2: its shape from the Oxo dimension drawing
(ColorZoom180-2D, V1.0) and its DMX modes from the user manual (V1.6 11/2021).
Mesh, glTF and thumbnail helpers come from make-conventionals.py, beside it.

    tools/make-oxo-colorzoom180.py [out.gdtf]

Writes Oxo@ColorZoom_180_W@LXCAD_1.gdtf in the current folder unless told where."""
import importlib.util
import math
import os
import sys
import uuid
import zipfile
from xml.sax.saxutils import quoteattr

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("conv", os.path.join(HERE, "make-conventionals.py"))
conv = importlib.util.module_from_spec(spec)
spec.loader.exec_module(conv)
Mesh, box, frustum, glb, mul, T, Rx, BEAM_OUT, text, centred, thumbnail = (
    conv.Mesh, conv.box, conv.frustum, conv.glb, conv.mul, conv.T, conv.Rx, conv.BEAM_OUT, conv.text, conv.centred, conv.thumbnail)

OUT = sys.argv[1] if len(sys.argv) > 1 else "Oxo@ColorZoom_180_W@LXCAD_1.gdtf"
TIP = 45  # the body tipped toward the front, as LXPlot's conventionals hang

# ------------------------------------------------------------ shape (metres, GDTF axes: X across, -Y front, Z up)
# From the dimension drawing: the body 245 across, 239 deep and its handle 20
# more; the pivot on its axis, 124 behind the front; 333 over the knobs.
# Built about the pivot.
FRONT = -0.124                     # the front face
HEAD_BACK = -0.035                 # the smooth front head ends here (89 deep)
FINS_BACK = 0.050                  # the radial fins after it (85 deep)
BACK = 0.115                       # the back housing (65 deep), its panel
R_HEAD = 0.1225
R_LENS_OPENING = 0.101
R_LENS = 0.086
LENS_AT = -0.098                   # the lens, set back in the head
R_CORE, R_FINS = 0.100, 0.119
R_BACK = 0.101
SIDES_ROUND = 48


def rot_y(mesh, degrees):
    """Turned about the Y axis (the body's)."""
    a = math.radians(degrees)
    c, s_ = math.cos(a), math.sin(a)
    m = Mesh()
    m.tris = [tuple((p[0] * c + p[2] * s_, p[1], -p[0] * s_ + p[2] * c) for p in t) for t in mesh.tris]
    return m


def slab(x0, z0, x1, z1, thick, depth, cy=0.0):
    """A flat bar from (x0, z0) to (x1, z1), `thick` across its face, `depth` along Y."""
    dx, dz = x1 - x0, z1 - z0
    length = math.hypot(dx, dz)
    nx, nz = -dz / length * thick / 2, dx / length * thick / 2
    p = lambda x, z, y: (x, y + cy, z)
    a, b, c, d = (x0 - nx, z0 - nz), (x1 - nx, z1 - nz), (x1 + nx, z1 + nz), (x0 + nx, z0 + nz)
    m = Mesh()
    h = depth / 2
    ring = [a, b, c, d]
    for i in range(4):
        u, v = ring[i], ring[(i + 1) % 4]
        m.quad(p(*u, -h), p(*v, -h), p(*v, h), p(*u, h))
    m.quad(p(*a, -h), p(*d, -h), p(*c, -h), p(*b, -h))
    m.quad(p(*a, h), p(*b, h), p(*c, h), p(*d, h))
    return m


def knob(side):
    """The star-shaped locking knob on a pivot, and its bolt."""
    m = frustum("x", side * 0.118, side * 0.140, 0.011, 0.011)
    m.add(frustum("x", side * 0.136, side * 0.166, 0.029, 0.029, sides=8))
    m.add(frustum("x", side * 0.166, side * 0.170, 0.024, 0.020, sides=8))
    return m


def body_mesh():
    m = Mesh()
    # The front head: a smooth drum, its lip, and the deep bezel round the lens.
    m.add(frustum("y", FRONT + 0.004, HEAD_BACK, R_HEAD, R_HEAD, caps=False, sides=SIDES_ROUND))
    m.add(frustum("y", FRONT, FRONT + 0.004, R_HEAD - 0.003, R_HEAD - 0.003, caps=False, sides=SIDES_ROUND))
    ring = Mesh()  # the front face, a ring from the lip to the opening
    for k in range(SIDES_ROUND):
        t0, t1 = 2 * math.pi * k / SIDES_ROUND, 2 * math.pi * (k + 1) / SIDES_ROUND
        o0 = (R_HEAD - 0.003) * math.cos(t0), (R_HEAD - 0.003) * math.sin(t0)
        o1 = (R_HEAD - 0.003) * math.cos(t1), (R_HEAD - 0.003) * math.sin(t1)
        i0 = R_LENS_OPENING * math.cos(t0), R_LENS_OPENING * math.sin(t0)
        i1 = R_LENS_OPENING * math.cos(t1), R_LENS_OPENING * math.sin(t1)
        ring.quad((o0[0], FRONT, o0[1]), (i0[0], FRONT, i0[1]), (i1[0], FRONT, i1[1]), (o1[0], FRONT, o1[1]))
    m.add(ring)
    # The bezel's cone down to the lens.
    m.add(frustum("y", FRONT, LENS_AT, R_LENS_OPENING, R_LENS + 0.004, caps=False, sides=SIDES_ROUND))
    # Behind the head: the core and its radial fins, all the way round.
    m.add(frustum("y", HEAD_BACK, FINS_BACK, R_CORE, R_CORE, caps=False, sides=SIDES_ROUND))
    fin = box(0, (HEAD_BACK + FINS_BACK) / 2, (R_CORE + R_FINS) / 2, 0.003, FINS_BACK - HEAD_BACK - 0.004, R_FINS - R_CORE)
    for k in range(40):
        m.add(rot_y(fin, 360 * k / 40))
    # The back housing, its four ribs, and the back panel.
    m.add(frustum("y", FINS_BACK, BACK, R_BACK, R_BACK, caps=False, sides=SIDES_ROUND))
    for k in range(4):
        m.add(rot_y(box(0, (FINS_BACK + BACK) / 2, R_BACK + 0.008, 0.022, BACK - FINS_BACK, 0.016), 45 + 90 * k))
    m.add(frustum("y", BACK - 0.002, BACK + 0.002, R_BACK - 0.004, R_BACK - 0.004, sides=SIDES_ROUND))
    # The handle at the top of the back, 20 mm out.
    m.add(box(0, BACK + 0.010, R_BACK - 0.010, 0.052, 0.020, 0.010))
    # On the panel (seen from behind its left is +X): the display and its buttons,
    # the four XLRs, the two powerCONs and the gland between them.
    m.add(box(0, BACK + 0.004, 0.055, 0.059, 0.006, 0.043))
    for x in (-0.062, -0.022, 0.019, 0.059):
        m.add(box(x, BACK + 0.006, 0.0, 0.026, 0.008, 0.028))
        m.add(frustum("y", BACK + 0.010, BACK + 0.022, 0.011, 0.011, x, 0.0, sides=16))
    for x in (0.047, -0.032):
        m.add(box(x, BACK + 0.008, -0.059, 0.032, 0.012, 0.040))
    m.add(frustum("y", BACK + 0.002, BACK + 0.012, 0.008, 0.008, 0.011, -0.059, sides=6))
    # The OXO plates on the sides and the bosses the brackets turn on.
    for side in (-1, 1):
        m.add(box(side * (R_BACK + 0.004), (FINS_BACK + BACK) / 2, 0.0, 0.008, BACK - FINS_BACK, 0.028))
        m.add(frustum("x", side * (R_HEAD - 0.004), side * 0.121, 0.032, 0.032, sides=20))
    return m


def lens_mesh():
    return frustum("y", LENS_AT, LENS_AT + 0.006, R_LENS, R_LENS, sides=SIDES_ROUND)


# The origin is the pipe's axis: the bracket's plate against the underside of
# the 48 mm tube (no clamp: the simulation has no use for one), the pivots
# 178 mm under the plate.
PLATE = -0.024
DROP = -PLATE + 0.178
STAND = 0.2645   # the floor stand, from the pivots to its foot


def bracket_mesh():
    """Both brackets folded together over the body, as it hangs: the hanging
    bracket from its plate down to the pivots, the floor stand round it (its
    foot over the pipe), and the knobs that lock them."""
    return hanging_bracket().moved(0, 0, PLATE).add(floor_stand().moved(0, 0, -DROP))


def floor_stand():
    """About the pivots: its arms 35 mm past them, straight for 137 mm, then in
    to its foot."""
    m = Mesh()
    for side in (-1, 1):
        x = side * 0.131
        m.add(box(x, 0, (0.137 - 0.035) / 2, 0.006, 0.040, 0.137 + 0.035))
        m.add(slab(x, 0.137, side * 0.106, STAND, 0.006, 0.040))
    m.add(box(0, 0, STAND, 0.218, 0.040, 0.010))
    return m


def hanging_bracket():
    """From the top of its plate down to the pivots, 178 mm under it, and the knobs."""
    m = Mesh()
    # The plate: 180 wide, 35 deep, with the slot for the clamp's bolt at its
    # middle (two halves either side) and a hole each side of it.
    for side in (-1, 1):
        m.add(box(side * 0.0485, 0, -0.003, 0.083, 0.035, 0.006))
    m.add(box(0, 0.0125, -0.003, 0.014, 0.010, 0.006))   # behind the slot
    for side in (-1, 1):
        x_arm = side * 0.123
        m.add(slab(side * 0.090, -0.003, x_arm, -0.071, 0.006, 0.030))  # out from the plate
        m.add(slab(x_arm, -0.071, x_arm, -0.178 - 0.025, 0.006, 0.030))  # down past the pivot
        m.add(knob(side).moved(0, 0, -0.178))
    return m

# ------------------------------------------------------------ DMX


SHUTTER = [  # (DMX from, attribute, name, sets)
    (0, "Shutter1", "Closed", [("Closed", 0)]),
    (11, "Shutter1", "Open", [("Open", 11)]),
    (21, "Shutter1Strobe", "Strobe", []),
    (81, "Shutter1", "Open 2", [("Open", 81)]),
    (91, "Shutter1StrobePulse", "Pulse", []),
    (151, "Shutter1", "Open 3", [("Open", 151)]),
    (161, "Shutter1StrobeRandom", "Random strobe", []),
    (221, "ZoomReset", "Reset zoom", [("Reset zoom after 5 s", 221)]),
    (231, "Shutter1", "Open 4", [("Open", 231)]),
]

MACROS = ["No function"] + [f"White {k}K" for k in (2700, 3200, 3500, 4000, 4500, 5000, 5600, 6000, 6500, 7000, 7500, 8000)] + [
    "Mauve 126", "Ultimate Violet 707", "Dark Lavender 180", "Cold Lavender 703", "Light Lavender 052", "Midnight Maya 508",
    "Tokyo Blue 71", "Zenith Blue 195", "Elysian Blue 714", "Just Blue 079", "Sky Blue 68", "Medium Blue 132",
    "Glacier Blue 352", "Steel Blue 117", "Lagon Blue 172", "Peacock Blue 115", "Jade 323", "Dark Yellow Green 090",
    "Lee Green 121", "Fern Green 122", "Moss Green 089", "Sally Green 505", "Ice and a Slice 513", "Light Amber 102",
    "Surprise Peach 017", "Dark Salmon 008", "Madge 507", "Light Red 182", "Scarlet 024", "Pink 157", "Rose Pink 002",
    "Magical Magenta 795", "Bright Pink 128", "Magenta 113", "Lavender Tint 003"]
# Macros 0 to 47 are four values each from 0 (0-4, then 5-8 ...); the fades after.
MACRO_FROM = [0] + [5 + 4 * k for k in range(47)]
FADES = [(193, "Fade macro 1 to 12"), (201, "Fade macro 13 to 47"), (210, "Fade macro 13 to 18"), (219, "Fade macro 19 to 29"),
         (228, "Fade macro 30 to 34"), (237, "Fade macro 35 to 41"), (246, "Fade macro 42 to 47")]


def dmx(value, fine):
    return f"{value}/1" if not fine else f"{value * 256}/2"


def plain(attr, name, fine, offset, physical=(0, 1), default=0, geometry="Beam", highlight=None):
    offs = f"{offset},{offset + 1}" if fine else str(offset)
    hl = f' Highlight="{dmx(highlight, fine)}"' if highlight is not None else ""
    return f"""          <DMXChannel DMXBreak="1" Offset="{offs}" InitialFunction="Beam_{attr}.{attr}.{name}"{hl} Geometry="{geometry}">
            <LogicalChannel Attribute="{attr}" Snap="No" Master="{'Grand' if attr == 'Dimmer' else 'None'}" MibFade="0" DMXChangeTimeLimit="0">
              <ChannelFunction Name="{name}" Attribute="{attr}" OriginalAttribute="" DMXFrom="{dmx(0, fine)}" Default="{dmx(default, fine)}" PhysicalFrom="{physical[0]}" PhysicalTo="{physical[1]}" RealFade="0" RealAcceleration="0"/>
            </LogicalChannel>
          </DMXChannel>"""


def shutter(offset):
    fns = []
    for frm, attr, name, sets in SHUTTER:
        # A Shutter1 is closed at 0, open at 1.
        lo, hi = (1, 20) if "Strobe" in attr else (0, 1) if attr != "Shutter1" else (0, 0) if name == "Closed" else (1, 1)
        phys = f'PhysicalFrom="{lo}" PhysicalTo="{hi}"'
        body = "".join(f'\n                <ChannelSet Name={quoteattr(n)} DMXFrom="{f}/1" WheelSlotIndex="0"/>' for n, f in sets)
        close = f">{body}\n              </ChannelFunction>" if sets else "/>"
        fns.append(f'              <ChannelFunction Name="{name}" Attribute="{attr}" OriginalAttribute="" DMXFrom="{frm}/1" Default="{frm}/1" {phys} RealFade="0" RealAcceleration="0"{close}')
    fns = "\n".join(fns)
    return f"""          <DMXChannel DMXBreak="1" Offset="{offset}" InitialFunction="Beam_Shutter1.Shutter1.Open" Highlight="11/1" Geometry="Beam">
            <LogicalChannel Attribute="Shutter1" Snap="Yes" Master="None" MibFade="0" DMXChangeTimeLimit="0">
{fns}
            </LogicalChannel>
          </DMXChannel>"""


def macros(offset):
    sets = "".join(f'\n                <ChannelSet Name={quoteattr(n)} DMXFrom="{f}/1" WheelSlotIndex="0"/>' for n, f in zip(MACROS, MACRO_FROM))
    sets += "".join(f'\n                <ChannelSet Name={quoteattr(n)} DMXFrom="{f}/1" WheelSlotIndex="0"/>' for f, n in FADES)
    return f"""          <DMXChannel DMXBreak="1" Offset="{offset}" InitialFunction="Beam_ColorMacro1.ColorMacro1.Color and macro" Geometry="Beam">
            <LogicalChannel Attribute="ColorMacro1" Snap="Yes" Master="None" MibFade="0" DMXChangeTimeLimit="0">
              <ChannelFunction Name="Color and macro" Attribute="ColorMacro1" OriginalAttribute="" DMXFrom="0/1" Default="0/1" PhysicalFrom="0" PhysicalTo="1" RealFade="0" RealAcceleration="0">{sets}
              </ChannelFunction>
            </LogicalChannel>
          </DMXChannel>"""


ZOOM = (10, 53)   # degrees, as the manual's DMX chart has it


def mode(name, channels):
    chans = []
    for k, c in enumerate(channels):
        chans.append(c)
    return f"""      <DMXMode Name="{name}" Geometry="Bracket">
        <DMXChannels>
{chr(10).join(chans)}
        </DMXChannels>
        <Relations/>
        <FTMacros/>
      </DMXMode>"""


def modes():
    colors = ["ColorAdd_R", "ColorAdd_G", "ColorAdd_B", "ColorAdd_W"]
    names = ["Red", "Green", "Blue", "White"]
    six = [plain("Dimmer", "Dimmer", False, 1, highlight=255)] + [plain(a, n, False, 2 + k, highlight=255) for k, (a, n) in enumerate(zip(colors, names))] + [
        plain("Zoom", "Zoom", False, 6, ZOOM)]
    nine = [plain("Dimmer", "Dimmer", False, 1, highlight=255)] + [plain(a, n, False, 2 + k, highlight=255) for k, (a, n) in enumerate(zip(colors, names))] + [
        shutter(6), macros(7), plain("ColorMacro1Rate", "Speed", False, 8), plain("Zoom", "Zoom", False, 9, ZOOM)]
    fourteen = [plain("Dimmer", "Dimmer", True, 1, highlight=255)] + [plain(a, n, True, 3 + 2 * k, highlight=255) for k, (a, n) in enumerate(zip(colors, names))] + [
        shutter(11), macros(12), plain("ColorMacro1Rate", "Speed", False, 13), plain("Zoom", "Zoom", False, 14, ZOOM)]
    return "\n".join([mode("6 CH", six), mode("9 CH", nine), mode("14 CH", fourteen)])

# ------------------------------------------------------------ the file


def main():
    br, bc_, bs = centred(bracket_mesh())
    bo, oc, os_ = centred(body_mesh())
    le, lc, ls = centred(lens_mesh())
    bracket_at = T(*bc_)
    # The body turns about the pivots: a geometry of their own on the knobs' axis.
    pivot_at = mul(mul(T(-bc_[0], -bc_[1], -bc_[2]), T(0, 0, -DROP)), Rx(TIP))
    body_at = T(*oc)
    lens_at = mul(T(-oc[0], -oc[1], -oc[2]), T(*lc))
    beam_at = mul(mul(T(-lc[0], -lc[1], -lc[2]), T(0, LENS_AT - 0.001, 0)), BEAM_OUT)
    files = {"bracket": glb(br, (0.08, 0.08, 0.09)), "body": glb(bo, (0.07, 0.07, 0.08)), "lens": glb(le, (0.55, 0.57, 0.6))}
    model = lambda n, f, s: f'<Model Name="{n}" Length="{s[0]:.4f}" Width="{s[1]:.4f}" Height="{s[2]:.4f}" PrimitiveType="Undefined" File="{f}"/>'
    type_id = uuid.uuid5(uuid.UUID("6f1d6c0e-2a3b-4f61-9d2e-7c1b5a4e8d10"), "Oxo ColorZoom 180 W")
    attrs = [
        ("Dimmer", "Dim", "Dimmer.Dimmer", "LuminousIntensity", ""),
        ("Shutter1", "Sh1", "Beam.Beam", "None", ""),
        ("Shutter1Strobe", "Strobe1", "Beam.Beam", "Frequency", ' MainAttribute="Shutter1"'),
        ("Shutter1StrobePulse", "Pulse1", "Beam.Beam", "Frequency", ' MainAttribute="Shutter1"'),
        ("Shutter1StrobeRandom", "Random1", "Beam.Beam", "Frequency", ' MainAttribute="Shutter1"'),
        ("ColorAdd_R", "R", "Color.RGB", "ColorComponent", ' ActivationGroup="ColorRGB"'),
        ("ColorAdd_G", "G", "Color.RGB", "ColorComponent", ' ActivationGroup="ColorRGB"'),
        ("ColorAdd_B", "B", "Color.RGB", "ColorComponent", ' ActivationGroup="ColorRGB"'),
        ("ColorAdd_W", "W", "Color.RGB", "ColorComponent", ' ActivationGroup="ColorRGB"'),
        ("ColorMacro1", "Color Macro1", "Color.Color", "None", ""),
        ("ColorMacro1Rate", "Color Macro1 rate", "Color.Color", "Speed", ' MainAttribute="ColorMacro1"'),
        ("Zoom", "Zoom", "Focus.Focus", "Angle", ""),
        ("ZoomReset", "Zoom Reset", "Control.Control", "None", ""),
    ]
    attr_xml = "\n".join(f'        <Attribute Name="{n}" Pretty="{p}" Feature="{f}" PhysicalUnit="{u}"{x}/>' for n, p, f, u, x in attrs)
    xml = f"""<?xml version="1.0" encoding="UTF-8"?>
<GDTF DataVersion="1.2">
  <FixtureType Name="ColorZoom 180 W" ShortName="CZ180" LongName="ColorZoom 180 W" Manufacturer="Oxo" Description="RGBW COB 180 W, motorised zoom 10-53 degrees, IP65. Shape from the Oxo dimension drawing V1.0, DMX from the user manual V1.6 (11/2021); made by LXCAD." FixtureTypeID="{type_id}" Thumbnail="thumbnail" RefFT="" CanHaveChildren="Yes">
    <AttributeDefinitions>
      <ActivationGroups><ActivationGroup Name="ColorRGB"/></ActivationGroups>
      <FeatureGroups>
        <FeatureGroup Name="Dimmer" Pretty="Dimmer"><Feature Name="Dimmer"/></FeatureGroup>
        <FeatureGroup Name="Beam" Pretty="Beam"><Feature Name="Beam"/></FeatureGroup>
        <FeatureGroup Name="Color" Pretty="Color"><Feature Name="RGB"/><Feature Name="Color"/></FeatureGroup>
        <FeatureGroup Name="Focus" Pretty="Focus"><Feature Name="Focus"/></FeatureGroup>
        <FeatureGroup Name="Control" Pretty="Control"><Feature Name="Control"/></FeatureGroup>
      </FeatureGroups>
      <Attributes>
{attr_xml}
      </Attributes>
    </AttributeDefinitions>
    <Wheels/>
    <PhysicalDescriptions>
      <Emitters/><Filters/><ColorSpace Mode="sRGB"/><DMXProfiles/><CRIs/>
      <Connectors>
        <Connector Name="Power in" Type="PowerconTRUE1"/>
        <Connector Name="Power out" Type="PowerconTRUE1"/>
        <Connector Name="DMX in XLR3" Type="XLR3" DMXBreak="1"/>
        <Connector Name="DMX in XLR5" Type="XLR5" DMXBreak="1"/>
        <Connector Name="DMX out XLR3" Type="XLR3" DMXBreak="1"/>
        <Connector Name="DMX out XLR5" Type="XLR5" DMXBreak="1"/>
      </Connectors>
      <Properties>
        <OperatingTemperature Low="-10" High="45"/>
        <Weight Value="10"/>
        <PowerConsumption Value="220"/>
        <LegHeight Value="0"/>
      </Properties>
    </PhysicalDescriptions>
    <Models>
      {model("Bracket", "bracket", bs)}
      {model("Body", "body", os_)}
      {model("Lens", "lens", ls)}
    </Models>
    <Geometries>
      <Geometry Name="Bracket" Model="Bracket" Position="{text(bracket_at)}">
        <Geometry Name="Pivot" Position="{text(pivot_at)}">
          <Geometry Name="Body" Model="Body" Position="{text(body_at)}">
            <Geometry Name="Lens" Model="Lens" Position="{text(lens_at)}">
              <Beam Name="Beam" Model="" Position="{text(beam_at)}" LampType="LED" PowerConsumption="180" LuminousFlux="4900" ColorTemperature="6500" BeamAngle="10" FieldAngle="21" BeamRadius="0.086" BeamType="Wash" ColorRenderingIndex="100"/>
            </Geometry>
          </Geometry>
        </Geometry>
      </Geometry>
    </Geometries>
    <DMXModes>
{modes()}
    </DMXModes>
    <Revisions><Revision Text="Made by LXCAD from the Oxo dimension drawing and user manual V1.6" Date="2026-12-23T12:00:00" UserID="0"/></Revisions>
    <FTPresets/>
    <Protocols/>
  </FixtureType>
</GDTF>
"""
    bracket_w = bracket_at
    body_w = mul(mul(bracket_w, pivot_at), body_at)
    lens_w = mul(body_w, lens_at)
    placed = [(br, bracket_w), (bo, body_w), (le, lens_w)]
    entries = [("description.xml", xml.encode()), ("thumbnail.png", thumbnail(placed))]
    entries += [(f"models/gltf/{n}.glb", d) for n, d in files.items()]
    with zipfile.ZipFile(OUT, "w", zipfile.ZIP_DEFLATED) as z:
        for entry, data in entries:
            info = zipfile.ZipInfo(entry, date_time=(2026, 12, 23, 12, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info, data)
    print(OUT)


if __name__ == "__main__":
    main()
