#!/usr/bin/env python3
"""Cameo FLAT PRO FLOOD IP65 TRI (CLFLOODIP65TRI) as GDTF 1.2: its shape from
Cameo's 2D drawing (D001797, Rev. 1.0.0: front, side and back views, 1:1 in
millimetres), its DMX modes and data from the user manual and its light from
the photometric data sheet. Mesh, glTF and thumbnail helpers come from
make-conventionals.py, beside it.

    tools/make-cameo-flat-pro-flood.py [out.gdtf]

Writes Cameo@Flat_Pro_Flood_IP65_Tri@LXCAD_1.gdtf in the current folder unless
told where."""
import importlib.util
import math
import os
import sys
import uuid
import zipfile
from xml.sax.saxutils import quoteattr

HERE = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("conv", os.path.join(HERE, "make-conventionals.py"))
conv = importlib.util.module_from_spec(spec)
spec.loader.exec_module(conv)
Mesh, box, frustum, glb, mul, T, Rx, BEAM_OUT, text, centred, thumbnail = (
    conv.Mesh, conv.box, conv.frustum, conv.glb, conv.mul, conv.T, conv.Rx, conv.BEAM_OUT, conv.text, conv.centred, conv.thumbnail)

OUT = sys.argv[1] if len(sys.argv) > 1 else "Cameo@Flat_Pro_Flood_IP65_Tri@LXCAD_1.gdtf"
TIP = 45  # the head tipped toward the front, as LXPlot's conventionals hang

# ------------------------------------------------------------ shape
# Standing as drawn, in millimetres about the pivots (the knobs' axis, through
# the middle of the head): X across (+ right seen from the front), Y back
# (GDTF's: the front is -Y), Z up. Turned over to hang at the end.
# Measured on the drawing: the head 179.6 square and 122.3 deep with its back,
# 222.8 from under the bracket to its top, 202 over the knobs; the bracket's
# foot 188 x 90.
FRONT = -56.3        # the bezel's front
RING_BACK = -25.3    # the bezel and the front housing, full size, to here
FINS_BACK = 0.7      # the fins over and under the body, from the ring to here
BODY_BACK = 34.7     # the body, 148 square
BOX_BACK = 47.4      # the control box behind it
PANEL = 51.0         # its middle panel (display and keys)
COVER_BACK = 66.0    # the cover over the control box
HEAD, BODY = 179.6, 148.2
OPENING = 142.0      # the bezel's square opening
REFLECTOR = 125.0    # the square reflector's mouth, its corners round 19.6
REFLECTOR_BACK = -23.0
COB_R = 12.5
PLATE_UNDER = -133.0  # the underside of the bracket's foot plate (3 thick)


def orient(mesh, good):
    """Each triangle turned to face the way `good(centroid, normal)` wants."""
    out = Mesh()
    for a, b, c in mesh.tris:
        u = [b[i] - a[i] for i in range(3)]
        v = [c[i] - a[i] for i in range(3)]
        n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        m = tuple((a[i] + b[i] + c[i]) / 3 for i in range(3))
        out.tris.append((a, b, c) if good(m, n) else (a, c, b))
    return out


def facing(sign):
    """Faces turned toward -Y (sign -1, the front) or +Y (the back)."""
    return lambda m, n: n[1] * sign > 0


def outward(cx=0.0, cz=0.0, sign=1):
    """Walls turned away from (sign 1) or toward (sign -1) the axis at (cx, cz)."""
    return lambda m, n: ((m[0] - cx) * n[0] + (m[2] - cz) * n[2]) * sign > 0


def rrect(w, h, r, n=6, cx=0.0, cz=0.0):
    """A rectangle with round corners in the X-Z plane, its corners' arcs n steps each."""
    pts = []
    for k, (sx, sz) in enumerate(((1, 1), (-1, 1), (-1, -1), (1, -1))):
        ox, oz = cx + sx * (w / 2 - r), cz + sz * (h / 2 - r)
        for j in range(n + 1):
            a = math.radians(90 * k + 90 * j / n)
            pts.append((ox + r * math.cos(a), oz + r * math.sin(a)))
    return pts


def brect(half, r, bulge, n=6, m=8):
    """A square with round corners whose sides bow out, `bulge` at their middle
    as the bezel's do: its corners' arcs n steps each, its sides m. Outlines
    made with the same n and m pair up point for point."""
    pts, run = [], half - r
    for k, (sx, sz) in enumerate(((1, 1), (-1, 1), (-1, -1), (1, -1))):
        ox, oz = sx * run, sz * run
        for j in range(n + 1):
            a = math.radians(90 * k + 90 * j / n)
            pts.append((ox + r * math.cos(a), oz + r * math.sin(a)))
        a = math.radians(90 * (k + 1))
        ex, ez = round(math.cos(a)), round(math.sin(a))    # the side after this corner faces (ex, ez)
        for j in range(1, m):
            t = 1 - 2 * j / m                                # from this corner (1) to the next (-1)
            d, out = 2 * run * j / m, r + bulge * (1 - t * t)
            pts.append((ox + ex * out - ez * d, oz + ez * out + ex * d))
    return pts


def walls(pts, y0, y1):
    m = Mesh()
    for i in range(len(pts)):
        (x0, z0), (x1, z1) = pts[i], pts[(i + 1) % len(pts)]
        m.quad((x0, y0, z0), (x1, y0, z1), (x1, y1, z1), (x0, y1, z0))
    return m


def cap(pts, y, cx=0.0, cz=0.0):
    m = Mesh()
    for i in range(len(pts)):
        (x0, z0), (x1, z1) = pts[i], pts[(i + 1) % len(pts)]
        m.tris.append(((cx, y, cz), (x0, y, z0), (x1, y, z1)))
    return m


def band(outer, inner, y_outer, y_inner):
    """Between two outlines of as many points, at their own depths."""
    m = Mesh()
    for i in range(len(outer)):
        j = (i + 1) % len(outer)
        m.quad((outer[i][0], y_outer, outer[i][1]), (outer[j][0], y_outer, outer[j][1]),
               (inner[j][0], y_inner, inner[j][1]), (inner[i][0], y_inner, inner[i][1]))
    return m


def block(pts, y0, y1, cx=0.0, cz=0.0):
    """A convex outline pushed from y0 back to y1, closed at both ends."""
    m = orient(walls(pts, y0, y1), outward(cx, cz))
    m.add(orient(cap(pts, y0, cx, cz), facing(-1)))
    m.add(orient(cap(pts, y1, cx, cz), facing(1)))
    return m


# ---- flat parts with holes (the bracket): an outline triangulated by ear clipping

def area2(poly):
    return sum(poly[i][0] * poly[(i + 1) % len(poly)][1] - poly[(i + 1) % len(poly)][0] * poly[i][1] for i in range(len(poly)))


def cross(a, b, c):
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])


def crosses(p, q, a, b):
    """Whether segments p-q and a-b cross, other than at a shared end."""
    if p in (a, b) or q in (a, b):
        return False
    d1, d2, d3, d4 = cross(a, b, p), cross(a, b, q), cross(p, q, a), cross(p, q, b)
    return d1 * d2 < 0 and d3 * d4 < 0


def triangulate(outer, holes):
    """Triangles over an outline less its holes, counter-clockwise."""
    poly = outer if area2(outer) > 0 else outer[::-1]
    holes = [h if area2(h) < 0 else h[::-1] for h in holes]
    left = list(holes)
    for h in sorted(holes, key=lambda h: -max(p[0] for p in h)):
        left.remove(h)
        edges = [(poly[i], poly[(i + 1) % len(poly)]) for i in range(len(poly))]
        for o in left + [h]:
            edges += [(o[i], o[(i + 1) % len(o)]) for i in range(len(o))]
        j = max(range(len(h)), key=lambda k: h[k][0])
        m = h[j]
        seen = [i for i, p in enumerate(poly) if not any(crosses(m, p, a, b) for a, b in edges)]
        i = min(seen, key=lambda i: (poly[i][0] - m[0]) ** 2 + (poly[i][1] - m[1]) ** 2)
        poly = poly[:i + 1] + h[j:] + h[:j + 1] + poly[i:]
    tris, idx = [], list(range(len(poly)))
    while len(idx) > 3:
        for k in range(len(idx)):
            a, b, c = poly[idx[k - 1]], poly[idx[k]], poly[idx[(k + 1) % len(idx)]]
            if cross(a, b, c) <= 1e-9:
                continue
            inside = False
            for t in idx:
                p = poly[t]
                if p in (a, b, c):
                    continue
                if cross(a, b, p) > 0 and cross(b, c, p) > 0 and cross(c, a, p) > 0:
                    inside = True
                    break
            if not inside:
                tris.append((a, b, c))
                idx.pop(k)
                break
        else:
            raise RuntimeError("cannot triangulate")
    tris.append(tuple(poly[t] for t in idx))
    return tris, poly


def plate(outer, holes, axis, a0, a1):
    """A flat part: an outline in (u, v) less its holes, `a0` to `a1` thick along
    `axis` ('x': u, v = Y, Z; 'z': u, v = X, Y)."""
    at = (lambda u, v, a: (a, u, v)) if axis == "x" else (lambda u, v, a: (u, v, a))
    tris, _ = triangulate(outer, holes)
    m = Mesh()
    for a, b, c in tris:
        m.tris.append((at(*a, a1), at(*b, a1), at(*c, a1)))   # counter-clockwise in (u, v): faces +axis
        m.tris.append((at(*a, a0), at(*c, a0), at(*b, a0)))
    loops = [outer if area2(outer) > 0 else outer[::-1]] + [h if area2(h) < 0 else h[::-1] for h in holes]
    for loop in loops:
        for i in range(len(loop)):
            p, q = loop[i], loop[(i + 1) % len(loop)]
            m.quad(at(*p, a0), at(*q, a0), at(*q, a1), at(*p, a1))
    return m


def circle(cx, cy, r, n=20):
    return [(cx + r * math.cos(2 * math.pi * k / n), cy + r * math.sin(2 * math.pi * k / n)) for k in range(n)]


def stadium(cx, cy, length, height, n=10):
    """A slot: two half circles joined, `length` over them."""
    r = height / 2
    pts = [(cx + length / 2 - r + r * math.cos(math.radians(-90 + 180 * k / n)), cy + r * math.sin(math.radians(-90 + 180 * k / n))) for k in range(n + 1)]
    pts += [(cx - length / 2 + r + r * math.cos(math.radians(90 + 180 * k / n)), cy + r * math.sin(math.radians(90 + 180 * k / n))) for k in range(n + 1)]
    return pts


# ---- the head

def reflector_mouth():
    """The reflector: its square mouth (round corners) and the circle round the
    COB, point for point, so that its eight creases run as the drawing's do
    (each corner to 24 degrees of the circle, each side to 66)."""
    half, r = REFLECTOR / 2, 19.6
    mouth, ring = [], []
    for k, base in enumerate((45, 135, 225, 315)):
        sx, sz = math.copysign(1, math.cos(math.radians(base))), math.copysign(1, math.sin(math.radians(base)))
        ox, oz = sx * (half - r), sz * (half - r)
        for j in range(7):                            # the corner's arc
            a = math.radians(base - 45 + 90 * j / 6)
            mouth.append((ox + r * math.cos(a), oz + r * math.sin(a)))
            ring.append(math.radians(base - 12 + 24 * j / 6))
        nxt = base + 90                               # the side to the next corner
        nx, nz = math.copysign(1, math.cos(math.radians(nxt))), math.copysign(1, math.sin(math.radians(nxt)))
        a0 = mouth[-1]
        a1 = (nx * (half - r) + r * math.cos(math.radians(nxt - 45)), nz * (half - r) + r * math.sin(math.radians(nxt - 45)))
        for j in range(1, 6):
            t = j / 6
            mouth.append((a0[0] + (a1[0] - a0[0]) * t, a0[1] + (a1[1] - a0[1]) * t))
            ring.append(math.radians(base + 12 + 66 * t))
    return mouth, [(21.5 * math.cos(a), 21.5 * math.sin(a)) for a in ring]


def head_mesh():
    m = Mesh()
    # The bezel's sides bow out 4.5 mm (85.3 from the middle at its corners,
    # 89.8 halfway), and so does the edge of its sloping front, 14 mm in.
    outer, body = brect(HEAD / 2 - 4.5, 9, 4.5), brect(BODY / 2, 6, 0)
    rim, opening = brect(71.5, 2, 4.5), brect(OPENING / 2, 0.01, 0)
    # The bezel: its front sloping from that edge out, a flat band inside it
    # to the opening, the bezel's sides back to the body and the step down to it.
    m.add(orient(band(outer, rim, FRONT + 4, FRONT), facing(-1)))
    m.add(orient(band(rim, opening, FRONT, FRONT), facing(-1)))
    m.add(orient(walls(outer, FRONT + 4, RING_BACK), outward()))
    m.add(orient(band(outer, body, RING_BACK, RING_BACK), facing(1)))
    # Inside the opening: its sides, then the flat lip round the reflector.
    mouth, ring = reflector_mouth()
    # The opening's outline, a point straight out from each of the mouth's.
    hw = hh = OPENING / 2
    lip = [(x * min(hw / abs(x or 1e-9), hh / abs(z or 1e-9)), z * min(hw / abs(x or 1e-9), hh / abs(z or 1e-9))) for x, z in mouth]
    m.add(orient(walls(lip, FRONT, FRONT + 3), outward(sign=-1)))
    m.add(orient(band(lip, mouth, FRONT + 3, FRONT + 3), facing(-1)))
    # The barn door's fixing points: pads top and bottom, either side, a screw each.
    for s in (-1, 1):
        m.add(box(0, FRONT + 1.5, s * 84.9, 61.5, 5, 9.8))
        m.add(frustum("y", FRONT - 1.5, FRONT - 1.0, 4.2, 4.2, 0, s * 82.9, sides=16))
        m.add(box(s * 82.4, FRONT + 1.5, 0, 13.7, 5, 61.2))
        m.add(frustum("y", FRONT - 1.5, FRONT - 1.0, 4.2, 4.2, s * 81.4, 0, sides=16))
    # The body behind, its fins over and under it, and the bosses the bracket holds.
    m.add(orient(walls(body, RING_BACK, BODY_BACK), outward()))
    m.add(orient(cap(body, BODY_BACK), facing(1)))
    for s in (-1, 1):
        for k in range(18):
            x = -68.8 + 137.6 * k / 17
            top = HEAD / 2 - 4.5 + 4.5 * (1 - (x / 76.3) ** 2) - 0.8   # under the bezel's bowed edge
            m.add(box(x, (RING_BACK + FINS_BACK) / 2, s * (BODY / 2 + top) / 2, 2.0, FINS_BACK - RING_BACK, top - BODY / 2))
        m.add(box(s * 82.2, (RING_BACK + 33.0) / 2, 0, 16.0, 33.0 - RING_BACK, 31.0))
    # Behind: the cover over the upper half, the control box under it with its
    # middle panel, display and keys, and the four glands (power and DMX, in and out).
    m.add(block(rrect(136, 71, 5, cz=34.1), BODY_BACK, COVER_BACK, 0, 34.1))
    m.add(block(rrect(134, 65, 4, cz=-33.9), BODY_BACK, BOX_BACK, 0, -33.9))
    m.add(block(rrect(86.5, 65, 4, cz=-36.3), BODY_BACK, PANEL, 0, -36.3))
    m.add(box(0, PANEL + 0.3, -23.0, 44.7, 0.6, 22.6))
    for x in (-19.2, -6.4, 6.4, 19.2):
        m.add(frustum("y", PANEL, PANEL + 2.0, 6.3, 5.8, x, -46.5, sides=16))
    for x in (-54.5, 54.5):
        for z in (-18.1, -44.8):
            m.add(frustum("y", BOX_BACK, BOX_BACK + 7.6, 9.5, 9.5, x, z, sides=6))
            m.add(frustum("y", BOX_BACK + 7.6, 61.4, 6.5, 6.0, x, z, sides=16))
    return m


def reflector_mesh():
    mouth, ring = reflector_mouth()
    m = orient(band(mouth, ring, FRONT + 3, REFLECTOR_BACK), facing(-1))
    m.add(orient(band(ring, [(x * 15 / 21.5, z * 15 / 21.5) for x, z in ring], REFLECTOR_BACK, REFLECTOR_BACK), facing(-1)))
    m.add(orient(frustum("y", REFLECTOR_BACK - 1.5, REFLECTOR_BACK, 15.0, 15.0, caps=False, sides=32), outward(sign=-1)))
    return m


def cob_mesh():
    return frustum("y", REFLECTOR_BACK - 1.6, REFLECTOR_BACK - 0.6, COB_R, COB_R, sides=32)


# ---- the bracket

def bracket_mesh():
    m = Mesh()
    # The foot: 188 x 90, 3 thick, a slot in its middle and a hole each side.
    foot = rrect(188, 90, 4)
    m.add(plate(foot, [stadium(0, 0, 60, 13), circle(-62, 0, 5), circle(62, 0, 5)], "z", PLATE_UNDER, PLATE_UNDER + 3))
    # Its rubber feet.
    for x in (-75, 75):
        for y in (-33.8, 33.8):
            m.add(frustum("z", PLATE_UNDER - 8.4, PLATE_UNDER, 6.5, 8.5, x, y, sides=16))
    # The sides: up from the foot, narrowing in a slight curve to a round top
    # behind the knob, cut through with the drawing's shield, the two side
    # triangles and the arch at the bottom.
    edge = [(40.9, PLATE_UNDER + 3), (38.9, -98.8), (34.9, -68.3), (27.9, -36.8), (22.4, -18.0)]
    top = [(16 * math.cos(math.radians(a)), 16 * math.sin(math.radians(a))) for a in range(-40, 221, 20)]
    side = [(-y, z) for y, z in reversed(edge)][-1:] + edge + top + [(-y, z) for y, z in reversed(edge)][:-1]
    holes = [
        [(-9.3, -28.2), (0, -29.3), (9.4, -28.2), (15.2, -48.7), (0, -61.9), (-15.2, -48.7)],
        [(-18.3, -65.4), (-8.5, -73.2), (-14.5, -83.0), (-23.1, -102.6)],
        [(18.3, -65.4), (23.1, -102.6), (14.5, -83.0), (8.5, -73.2)],
        [(0, -84.3), (-4.6, -91.0), (-9.3, -99.8), (-12.0, -109.0), (-13.5, -117.9),
         (13.6, -117.9), (12.0, -109.0), (9.3, -99.8), (4.6, -91.0)],
    ]
    for s in (-1, 1):
        m.add(plate(side, holes, "x", s * 92.5 - 1.5, s * 92.5 + 1.5))
        # The knob: the oval "cameo" one, and its logo's raised border.
        m.add(plate(stadium(0, -1.4, 57, 16), [], "x", *sorted((s * 94, s * 100.2))))
        m.add(plate(stadium(0, -1.4, 48, 10), [], "x", *sorted((s * 100.2, s * 101))))
    return m


def hung(mesh):
    """Turned over to hang (about Y: the front stays the front), in metres."""
    m = Mesh()
    m.tris = [tuple((-p[0] / 1000, p[1] / 1000, -p[2] / 1000) for p in t) for t in mesh.tris]
    return m


# The origin is the pipe's axis: the bracket's foot against the underside of
# the 48 mm tube (its rubber feet either side of it), the pivots 133 mm under it.
PIVOT = -0.024 + PLATE_UNDER / 1000

# ------------------------------------------------------------ DMX (user manual)

MACROS_2CH = [("Red", 0), ("Green", 37), ("Blue", 74), ("Yellow (RG)", 111), ("Magenta (RB)", 148), ("Cyan (GB)", 185), ("White (RGB)", 222)]
MACROS = [("Red", 5), ("Green", 16), ("Blue", 27), ("Yellow (RG)", 38), ("Magenta (RB)", 49), ("Cyan (GB)", 60), ("White (RGB)", 71)]


def function(name, attr, frm, sets=(), physical=(0, 1), emitter=""):
    body = "".join(f'\n                <ChannelSet Name={quoteattr(n)} DMXFrom="{f}/1" WheelSlotIndex="0"/>' for n, f in sets)
    close = f">{body}\n              </ChannelFunction>" if sets else "/>"
    em = f' Emitter="{emitter}"' if emitter else ""
    return (f'              <ChannelFunction Name={quoteattr(name)} Attribute="{attr}" OriginalAttribute="" DMXFrom="{frm}/1" Default="{frm}/1" '
            f'PhysicalFrom="{physical[0]}" PhysicalTo="{physical[1]}" RealFade="0" RealAcceleration="0"{em}{close}')


def channel(offset, attr, functions, highlight=None):
    hl = f' Highlight="{highlight}/1"' if highlight is not None else ""
    first = functions[0].split('Name="', 1)[1].split('"', 1)[0]
    return f"""          <DMXChannel DMXBreak="1" Offset="{offset}" InitialFunction="Beam_{attr}.{attr}.{first}"{hl} Geometry="Beam">
            <LogicalChannel Attribute="{attr}" Snap="{'No' if attr in ('Dimmer', 'ColorAdd_R', 'ColorAdd_G', 'ColorAdd_B') else 'Yes'}" Master="{'Grand' if attr == 'Dimmer' else 'None'}" MibFade="0" DMXChangeTimeLimit="0">
{chr(10).join(functions)}
            </LogicalChannel>
          </DMXChannel>"""


def dimmer(offset):
    return channel(offset, "Dimmer", [function("Dimmer", "Dimmer", 0)], 255)


def strobe(offset):
    # The manual's table stops strobing at 225 (1 to 20 Hz); read as 255.
    return channel(offset, "Shutter1", [function("No function", "Shutter1", 0, [("Open", 0)], physical=(1, 1)),  # 1: open
                                        function("Strobe", "Shutter1Strobe", 1, physical=(1, 20))])


def rgb(offset):
    return [channel(offset + k, a, [function(n, a, 0, emitter=n)], 255)
            for k, (a, n) in enumerate((("ColorAdd_R", "Red"), ("ColorAdd_G", "Green"), ("ColorAdd_B", "Blue")))]


def programs(offset, zero):
    return channel(offset, "ColorMacro1", [
        function(zero, "ColorMacro1", 0, [(zero, 0)]),
        function("Colour macros", "ColorMacro1", 5, MACROS),
        function("Colour change", "ColorEffects1", 81, [("Colour change, slow to fast", 81)]),
        function("Colour fading", "ColorEffects1", 151, [("Colour fading, slow to fast", 151)])])


def mode(name, channels):
    return f"""      <DMXMode Name="{name}" Geometry="Bracket">
        <DMXChannels>
{chr(10).join(channels)}
        </DMXChannels>
        <Relations/>
        <FTMacros/>
      </DMXMode>"""


def modes():
    return "\n".join([
        mode("2-channel", [dimmer(1), channel(2, "ColorMacro1", [function("Colour macros", "ColorMacro1", 0, MACROS_2CH)])]),
        mode("3-channel 1", [dimmer(1), strobe(2), programs(3, "Blackout")]),
        mode("3-channel 2", rgb(1)),
        mode("6-channel", [dimmer(1), strobe(2)] + rgb(3) + [programs(6, "Colour mix (CH3 to CH5)")]),
    ])

# ------------------------------------------------------------ the file


def main():
    br, bc_, bs = centred(hung(bracket_mesh()).moved(0, 0, PIVOT))
    hd, hc, hs = centred(hung(head_mesh()))
    rf, rc, rs = centred(hung(reflector_mesh()))
    cb, cc, cs = centred(hung(cob_mesh()))
    bracket_at = T(*bc_)
    # The head turns about the pivots: a geometry of their own on the knobs' axis.
    pivot_at = mul(mul(T(-bc_[0], -bc_[1], -bc_[2]), T(0, 0, PIVOT)), Rx(TIP))
    head_at = T(*hc)
    reflector_at = mul(T(-hc[0], -hc[1], -hc[2]), T(*rc))
    cob_at = mul(T(-hc[0], -hc[1], -hc[2]), T(*cc))
    beam_at = mul(mul(T(-hc[0], -hc[1], -hc[2]), T(0, (FRONT - 1) / 1000, 0)), BEAM_OUT)
    files = {"bracket": glb(br, (0.05, 0.05, 0.055)), "head": glb(hd, (0.06, 0.06, 0.065)),
             "reflector": glb(rf, (0.6, 0.61, 0.63)), "cob": glb(cb, (0.85, 0.8, 0.55))}
    model = lambda n, f, s: f'<Model Name="{n}" Length="{s[0]:.4f}" Width="{s[1]:.4f}" Height="{s[2]:.4f}" PrimitiveType="Undefined" File="{f}"/>'
    type_id = uuid.uuid5(uuid.UUID("6f1d6c0e-2a3b-4f61-9d2e-7c1b5a4e8d10"), "Cameo Flat Pro Flood IP65 Tri")
    attrs = [
        ("Dimmer", "Dim", "Dimmer.Dimmer", "LuminousIntensity", ""),
        ("Shutter1", "Sh1", "Beam.Beam", "None", ""),
        ("Shutter1Strobe", "Strobe1", "Beam.Beam", "Frequency", ' MainAttribute="Shutter1"'),
        ("ColorAdd_R", "R", "Color.RGB", "ColorComponent", ' ActivationGroup="ColorRGB"'),
        ("ColorAdd_G", "G", "Color.RGB", "ColorComponent", ' ActivationGroup="ColorRGB"'),
        ("ColorAdd_B", "B", "Color.RGB", "ColorComponent", ' ActivationGroup="ColorRGB"'),
        ("ColorMacro1", "Color Macro1", "Color.RGB", "None", ""),
        ("ColorEffects1", "Color FX1", "Color.Color", "None", ""),
    ]
    attr_xml = "\n".join(f'        <Attribute Name="{n}" Pretty="{p}" Feature="{f}" PhysicalUnit="{u}"{x}/>' for n, p, f, u, x in attrs)
    xml = f"""<?xml version="1.0" encoding="UTF-8"?>
<GDTF DataVersion="1.2">
  <FixtureType Name="Flat Pro Flood IP65 Tri" ShortName="FlatProFlood" LongName="FLAT PRO FLOOD IP65 TRI (CLFLOODIP65TRI)" Manufacturer="Cameo" Description="Outdoor flood, 60 W RGB COB LED, 80 degrees (field 130.5), IP65. Shape from Cameo's 2D drawing D001797 Rev. 1.0.0, DMX from the user manual, light from the photometric data sheet; made by LXCAD." FixtureTypeID="{type_id}" Thumbnail="thumbnail" RefFT="" CanHaveChildren="Yes">
    <AttributeDefinitions>
      <ActivationGroups><ActivationGroup Name="ColorRGB"/></ActivationGroups>
      <FeatureGroups>
        <FeatureGroup Name="Dimmer" Pretty="Dimmer"><Feature Name="Dimmer"/></FeatureGroup>
        <FeatureGroup Name="Beam" Pretty="Beam"><Feature Name="Beam"/></FeatureGroup>
        <FeatureGroup Name="Color" Pretty="Color"><Feature Name="RGB"/><Feature Name="Color"/></FeatureGroup>
      </FeatureGroups>
      <Attributes>
{attr_xml}
      </Attributes>
    </AttributeDefinitions>
    <Wheels/>
    <PhysicalDescriptions>
      <Emitters>
        <Emitter Name="Red" Color="0.691000,0.303000,709.000000"/>
        <Emitter Name="Green" Color="0.159000,0.687000,1162.000000"/>
        <Emitter Name="Blue" Color="0.143000,0.043000,276.000000"/>
      </Emitters>
      <Filters/><ColorSpace Mode="sRGB"/><DMXProfiles/><CRIs/>
      <Connectors>
        <Connector Name="Power in" Type="IP65 screw-on"/>
        <Connector Name="Power out" Type="IP65 screw-on"/>
        <Connector Name="DMX in" Type="IP65 3-pin screw-on" DMXBreak="1"/>
        <Connector Name="DMX out" Type="IP65 3-pin screw-on" DMXBreak="1"/>
      </Connectors>
      <Properties>
        <Weight Value="3.6"/>
        <PowerConsumption Value="75"/>
        <LegHeight Value="0"/>
      </Properties>
    </PhysicalDescriptions>
    <Models>
      {model("Bracket", "bracket", bs)}
      {model("Head", "head", hs)}
      {model("Reflector", "reflector", rs)}
      {model("COB", "cob", cs)}
    </Models>
    <Geometries>
      <Geometry Name="Bracket" Model="Bracket" Position="{text(bracket_at)}">
        <Geometry Name="Pivot" Position="{text(pivot_at)}">
          <Geometry Name="Head" Model="Head" Position="{text(head_at)}">
            <Geometry Name="Reflector" Model="Reflector" Position="{text(reflector_at)}"/>
            <Geometry Name="COB" Model="COB" Position="{text(cob_at)}"/>
            <Beam Name="Beam" Model="" Position="{text(beam_at)}" LampType="LED" PowerConsumption="60" LuminousFlux="2002" ColorTemperature="6500" BeamAngle="80" FieldAngle="130.5" BeamRadius="0.0625" BeamType="Wash"/>
          </Geometry>
        </Geometry>
      </Geometry>
    </Geometries>
    <DMXModes>
{modes()}
    </DMXModes>
    <Revisions><Revision Text="Made by LXCAD from Cameo's drawing D001797, user manual and photometric data" Date="2026-12-23T12:00:00" UserID="0"/></Revisions>
    <FTPresets/>
    <Protocols/>
  </FixtureType>
</GDTF>
"""
    head_w = mul(mul(bracket_at, pivot_at), head_at)
    placed = [(br, bracket_at), (hd, head_w), (rf, mul(head_w, reflector_at)), (cb, mul(head_w, cob_at))]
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
