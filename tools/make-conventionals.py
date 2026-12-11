#!/usr/bin/env python3
"""Writes the generic conventional fixtures Rig Plan ships with: PAR 64s,
profiles of the 614 and 714 kind, and PCs, as GDTF 1.2 files in
resources/conventional/. Each is a dimmer channel with its parts' sizes,
weight, power and beam, hung from its yoke with its body tipped 45 degrees
toward the front (-Y), the way it is usually focused.

Run it again after changing the table below; the files are committed.
"""
import io
import math
import os
import sys
import uuid
import zipfile

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "resources", "conventional")
NAMESPACE = uuid.UUID("6f1d6c0e-2a3b-4f61-9d2e-7c1b5a4e8d10")
TIP = 45  # degrees the body is tipped toward the front

# name, long name, watts, kg, beam, field, body (x, along, z), lens (x, along, z), yoke height, lens radius, round body
FIXTURES = [
    ("PAR 64 CP60", "PAR 64, 1 kW CP60 (very narrow spot)", 1000, 3.2, 10, 14, (0.24, 0.36, 0.24), (0.22, 0.04, 0.22), 0.16, 0.09, True),
    ("PAR 64 CP61", "PAR 64, 1 kW CP61 (narrow spot)", 1000, 3.2, 13, 18, (0.24, 0.36, 0.24), (0.22, 0.04, 0.22), 0.16, 0.09, True),
    ("PAR 64 CP62", "PAR 64, 1 kW CP62 (medium flood)", 1000, 3.2, 24, 34, (0.24, 0.36, 0.24), (0.22, 0.04, 0.22), 0.16, 0.09, True),
    ("Profile 614", "Profile 1 kW, zoom 16-35 degrees (614 kind)", 1000, 11.5, 25, 35, (0.30, 0.34, 0.34), (0.20, 0.42, 0.20), 0.22, 0.08, False),
    ("Profile 714", "Profile 2 kW, zoom 15-40 degrees (714 kind)", 2000, 22.0, 27, 40, (0.38, 0.42, 0.42), (0.26, 0.52, 0.26), 0.28, 0.10, False),
    ("PC 1 kW", "Pebble convex 1 kW, 8-60 degrees", 1000, 6.5, 30, 45, (0.26, 0.30, 0.28), (0.22, 0.06, 0.22), 0.18, 0.08, False),
    ("PC 2 kW", "Pebble convex 2 kW, 7-55 degrees", 2000, 11.0, 30, 45, (0.32, 0.36, 0.34), (0.28, 0.07, 0.28), 0.22, 0.10, False),
]


def matrix(rows):
    return "".join("{" + ",".join(f"{v:.6g}" for v in r) + "}" for r in rows)


def translate(x, y, z):
    return matrix([(1, 0, 0, x), (0, 1, 0, y), (0, 0, 1, z), (0, 0, 0, 1)])


def tipped(z, degrees):
    """Down by z, then turned about X so its front (-Y) goes down."""
    a = math.radians(degrees)
    c, s = math.cos(a), math.sin(a)
    return matrix([(1, 0, 0, 0), (0, c, -s, 0), (0, s, c, -z), (0, 0, 0, 1)])


# The beam leaves a geometry along its -Z; turned so it leaves along -Y, out of the lens.
BEAM_OUT = lambda y: matrix([(1, 0, 0, 0), (0, 0, 1, y), (0, -1, 0, 0), (0, 0, 0, 1)])


def description(f):
    name, long_name, watts, kg, beam, field, body, lens, yoke_h, lens_r, round_body = f
    bx, by, bz = body
    lx, ly, lz = lens
    type_id = uuid.uuid5(NAMESPACE, name)
    # The body's middle hangs yoke_h under the clamp; the lens sits in front of it.
    lens_y = -(by / 2 + ly / 2)
    beam_y = -(ly / 2)
    shape = "Cylinder" if round_body else "Cube"
    return f"""<?xml version="1.0" encoding="UTF-8"?>
<GDTF DataVersion="1.2">
  <FixtureType Name="{name}" ShortName="{name}" LongName="{long_name}" Manufacturer="Generic" Description="{long_name}, made by Rig Plan" FixtureTypeID="{type_id}" Thumbnail="thumbnail" RefFT="" CanHaveChildren="Yes">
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
      <Model Name="Yoke" Length="{bx + 0.06:.3f}" Width="0.04" Height="0.04" PrimitiveType="Cube"/>
      <Model Name="Body" Length="{bx}" Width="{by}" Height="{bz}" PrimitiveType="{shape}"/>
      <Model Name="Lens" Length="{lx}" Width="{ly}" Height="{lz}" PrimitiveType="Cylinder"/>
    </Models>
    <Geometries>
      <Geometry Name="Yoke" Model="Yoke" Position="{translate(0, 0, 0)}">
        <Geometry Name="Body" Model="Body" Position="{tipped(yoke_h, TIP)}">
          <Geometry Name="Lens" Model="Lens" Position="{translate(0, lens_y, 0)}">
            <Beam Name="Beam" Model="" Position="{BEAM_OUT(beam_y)}" LampType="Tungsten" PowerConsumption="{watts}" LuminousFlux="{watts * 20}" ColorTemperature="3200" BeamAngle="{beam}" FieldAngle="{field}" BeamRadius="{lens_r}" BeamType="{'Wash' if round_body else 'Spot'}" ColorRenderingIndex="100"/>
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
          </DMXChannel>
        </DMXChannels>
        <Relations/>
        <FTMacros/>
      </DMXMode>
    </DMXModes>
    <Revisions><Revision Text="Made by Rig Plan" Date="2026-12-11T12:00:00" UserID="0"/></Revisions>
    <FTPresets/>
    <Protocols/>
  </FixtureType>
</GDTF>
"""


def thumbnail(f):
    """Its side, as it hangs: yoke, body and lens in grey on white."""
    name, _, _, _, _, _, body, lens, yoke_h, _, round_body = f
    size = 256
    image = Image.new("RGBA", (size, size), (255, 255, 255, 0))
    draw = ImageDraw.Draw(image)
    bx, by, bz = body
    lx, ly, lz = lens
    span = by + ly
    scale = size * 0.78 / max(span, bz + yoke_h)
    cx, top = size / 2 + ly * scale / 2, size * 0.12
    a = math.radians(TIP)

    def turned(points, about):
        ox, oy = about
        out = []
        for x, y in points:
            dx, dy = x - ox, y - oy
            out.append((ox + dx * math.cos(a) - dy * math.sin(a), oy + dx * math.sin(a) + dy * math.cos(a)))
        return out

    middle = (cx, top + yoke_h * scale)
    w, h = by * scale, bz * scale
    body_box = [(middle[0] - w / 2, middle[1] - h / 2), (middle[0] + w / 2, middle[1] - h / 2),
                (middle[0] + w / 2, middle[1] + h / 2), (middle[0] - w / 2, middle[1] + h / 2)]
    lw, lh = ly * scale, lz * scale
    lens_box = [(middle[0] - w / 2 - lw, middle[1] - lh / 2), (middle[0] - w / 2, middle[1] - lh / 2),
                (middle[0] - w / 2, middle[1] + lh / 2), (middle[0] - w / 2 - lw, middle[1] + lh / 2)]
    # The yoke: down from the clamp to the body's middle.
    draw.line([(cx, top), middle], fill=(60, 60, 60, 255), width=10)
    draw.rectangle([cx - 26, top - 8, cx + 26, top + 6], fill=(60, 60, 60, 255))
    # Tipped toward the front, which is to the left.
    a = -a
    draw.polygon(turned(lens_box, middle), fill=(40, 40, 40, 255))
    draw.polygon(turned(body_box, middle), fill=(110, 110, 110, 255), outline=(40, 40, 40, 255))
    buffer = io.BytesIO()
    image.save(buffer, "PNG")
    return buffer.getvalue()


def main():
    os.makedirs(OUT, exist_ok=True)
    for f in FIXTURES:
        file_name = "Generic@" + f[0].replace(" ", "_") + "@Rig_Plan_1.gdtf"
        path = os.path.join(OUT, file_name)
        with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
            # Fixed times, so the files only change when what is in them does.
            for entry, data in (("description.xml", description(f).encode()), ("thumbnail.png", thumbnail(f))):
                info = zipfile.ZipInfo(entry, date_time=(2026, 12, 11, 12, 0, 0))
                info.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(info, data)
        print(path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
