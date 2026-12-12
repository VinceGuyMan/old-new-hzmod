#!/usr/bin/env python3
"""Generate animated 3D glTF scenes for Old 'New' HzMod 3DS HOME Menu banners
and convert them to CGFX using pycgfx (v2.7.1 6-node layout + OPAQUE backdrop occlusion, <512 KiB)."""
from __future__ import annotations

import argparse
from io import BytesIO
import math
from pathlib import Path
import struct
import sys

from PIL import Image, ImageDraw, ImageFilter
import gltflib

ASSETS_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(ASSETS_DIR))
import gen_assets as ga  # noqa: E402


def make_backdrop_tex(*, himem: bool) -> bytes:
    """256x128 opaque edge-to-edge midnight-navy oscilloscope-grid backdrop card."""
    ss = 2
    w, h = 256 * ss, 128 * ss

    top_c = (20, 14, 18) if himem else ga.NAVY_TOP
    bot_c = (44, 24, 16) if himem else ga.NAVY_BOT
    tile = ga.make_gradient_bg(w, h, top_c, bot_c)
    draw = ImageDraw.Draw(tile, "RGBA")
    grid_col = (160, 108, 36, 36) if himem else (52, 92, 190, 36)
    for gx in range(0, w, 32):
        draw.line([(gx, 0), (gx, h)], fill=grid_col, width=2)
    for gy in range(0, h, 32):
        draw.line([(0, gy), (w, gy)], fill=grid_col, width=2)

    accent = ga.AMBER_LIGHT if himem else ga.COBALT_LIGHT
    draw.rectangle([4, 4, w - 5, h - 5], outline=accent + (230,), width=6)

    out = tile.resize((256, 128), Image.Resampling.LANCZOS)
    buf = BytesIO()
    out.save(buf, "PNG")
    return buf.getvalue()


def make_logo_tex(*, himem: bool) -> bytes:
    """256x128 transparent-background Old 'New' HzMod title + mode badge."""
    ss = 2
    w, h = 256 * ss, 128 * ss
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    draw = ImageDraw.Draw(img, "RGBA")

    f_big = ga.load_font(84, bold=True)
    f_pill = ga.load_font(26, bold=True)

    x0 = 20
    accent_word = ga.AMBER_LIGHT if himem else ga.MINT
    draw.text((x0 + 4, 20 + 4), "Old “New”", font=f_big, fill=(0, 0, 0, 150))
    draw.text((x0, 20), "Old", font=f_big, fill=ga.WHITE + (255,))
    old_w = draw.textlength("Old ", font=f_big)
    draw.text((x0 + old_w, 20), "“New”", font=f_big, fill=accent_word + (255,))

    draw.text((x0 + 4, 104 + 4), "HzMod", font=f_big, fill=(0, 0, 0, 150))
    draw.text((x0, 104), "HzMod", font=f_big, fill=ga.WHITE + (255,))

    pill_text = "HIMEM 80 MB  •  v2.7" if himem else "WIRELESS 3DS  •  v2.7"
    pill_fill = (68, 42, 12, 235) if himem else (14, 46, 112, 235)
    pill_outline = ga.AMBER_LIGHT if himem else ga.MINT
    draw.rounded_rectangle([x0, 198, x0 + 340, 244], radius=18, fill=pill_fill, outline=pill_outline + (240,), width=4)
    draw.text((x0 + 170, 221), pill_text, font=f_pill, fill=ga.WHITE + (255,), anchor="mm")

    out = img.resize((256, 128), Image.Resampling.LANCZOS)
    buf = BytesIO()
    out.save(buf, "PNG")
    return buf.getvalue()


def make_console_tex(*, himem: bool) -> bytes:
    """128x128 transparent-background stylized Old 3DS console."""
    ss = 2
    w, h = 128 * ss, 128 * ss
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    ga.draw_3ds_console(img, w * 0.5, h * 0.51, scale=w * 0.96, himem=himem)
    out = img.resize((128, 128), Image.Resampling.LANCZOS)
    buf = BytesIO()
    out.save(buf, "PNG")
    return buf.getvalue()


def make_arc_tex(*, himem: bool) -> bytes:
    """64x32 transparent-background glowing wireless broadcast arc."""
    ss = 4
    w, h = 64 * ss, 32 * ss
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    col = ga.AMBER_LIGHT if himem else ga.MINT

    glow = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    gd = ImageDraw.Draw(glow, "RGBA")
    cx, cy = w * 0.5, h * 1.45
    r = h * 1.25
    gd.arc([cx - r, cy - r, cx + r, cy + r], start=228, end=312, fill=col + (180,), width=16)
    glow = glow.filter(ImageFilter.GaussianBlur(radius=6))
    img.alpha_composite(glow)

    draw = ImageDraw.Draw(img, "RGBA")
    draw.arc([cx - r, cy - r, cx + r, cy + r], start=228, end=312, fill=ga.WHITE + (245,), width=8)
    out = img.resize((64, 32), Image.Resampling.LANCZOS)
    buf = BytesIO()
    out.save(buf, "PNG")
    return buf.getvalue()


def euler_to_quat(rx: float, ry: float, rz: float) -> list[float]:
    cx, sx = math.cos(rx * 0.5), math.sin(rx * 0.5)
    cy, sy = math.cos(ry * 0.5), math.sin(ry * 0.5)
    cz, sz = math.cos(rz * 0.5), math.sin(rz * 0.5)
    return [
        sx * cy * cz - cx * sy * sz,
        cx * sy * cz + sx * cy * sz,
        cx * cy * sz - sx * sy * cz,
        cx * cy * cz + sx * sy * sz,
    ]


class BinBuilder:
    def __init__(self) -> None:
        self.buf = bytearray()
        self.views: list[gltflib.BufferView] = []
        self.accessors: list[gltflib.Accessor] = []

    def _pad4(self) -> None:
        rem = len(self.buf) % 4
        if rem:
            self.buf.extend(b"\x00" * (4 - rem))

    def add_bytes(self, data: bytes, target: int | None = None) -> int:
        self._pad4()
        offset = len(self.buf)
        self.buf.extend(data)
        idx = len(self.views)
        self.views.append(gltflib.BufferView(buffer=0, byteOffset=offset, byteLength=len(data), target=target))
        return idx

    def add_accessor(self, values, comp_type: int, acc_type: str, target: int | None = None, *, with_minmax: bool = False) -> int:
        fmt_map = {5126: "f", 5123: "H"}
        f = fmt_map[comp_type]
        if acc_type == "SCALAR":
            raw = struct.pack(f"<{len(values)}{f}", *values)
            vmin = [min(values)] if with_minmax else None
            vmax = [max(values)] if with_minmax else None
        else:
            flat = [c for v in values for c in v]
            raw = struct.pack(f"<{len(flat)}{f}", *flat)
            n = len(values[0])
            vmin = [min(v[i] for v in values) for i in range(n)] if with_minmax else None
            vmax = [max(v[i] for v in values) for i in range(n)] if with_minmax else None
        bv = self.add_bytes(raw, target=target)
        idx = len(self.accessors)
        self.accessors.append(
            gltflib.Accessor(
                bufferView=bv,
                componentType=comp_type,
                count=len(values),
                type=acc_type,
                min=vmin,
                max=vmax,
            )
        )
        return idx


def build_banner_glb(out_glb: Path, *, himem: bool) -> None:
    bb = BinBuilder()

    def make_quad_mesh(name: str, w: float, h: float, mat_idx: int) -> gltflib.Mesh:
        hw, hh = w * 0.5, h * 0.5
        positions = [(-hw, -hh, 0.0), (hw, -hh, 0.0), (hw, hh, 0.0), (-hw, hh, 0.0)]
        normals = [(0.0, 0.0, 1.0)] * 4
        uvs = [(0.0, 1.0), (1.0, 1.0), (1.0, 0.0), (0.0, 0.0)]
        indices = [0, 1, 2, 0, 2, 3]
        pos_acc = bb.add_accessor(positions, 5126, "VEC3", target=34962, with_minmax=True)
        nrm_acc = bb.add_accessor(normals, 5126, "VEC3", target=34962)
        uv_acc = bb.add_accessor(uvs, 5126, "VEC2", target=34962)
        idx_acc = bb.add_accessor(indices, 5123, "SCALAR", target=34963)
        prim = gltflib.Primitive(
            attributes=gltflib.Attributes(POSITION=pos_acc, NORMAL=nrm_acc, TEXCOORD_0=uv_acc),
            indices=idx_acc,
            material=mat_idx,
        )
        return gltflib.Mesh(name=name, primitives=[prim])

    tex_blobs = [
        ("bg", make_backdrop_tex(himem=himem), "OPAQUE"),
        ("logo", make_logo_tex(himem=himem), "BLEND"),
        ("console", make_console_tex(himem=himem), "BLEND"),
        ("arc", make_arc_tex(himem=himem), "BLEND"),
    ]
    samplers_gltf = [gltflib.Sampler(wrapS=33071, wrapT=33071, magFilter=9729, minFilter=9729)]
    images = []
    textures = []
    materials = []
    for idx, (label, png_bytes, alpha_mode) in enumerate(tex_blobs):
        bv = bb.add_bytes(png_bytes)
        images.append(gltflib.Image(name=f"img_{label}", bufferView=bv, mimeType="image/png"))
        textures.append(gltflib.Texture(name=f"tex_{label}", source=idx, sampler=0))
        materials.append(
            gltflib.Material(
                name=f"mat_{label}",
                pbrMetallicRoughness=gltflib.PBRMetallicRoughness(
                    baseColorTexture=gltflib.TextureInfo(index=idx),
                    metallicFactor=0.0,
                    roughnessFactor=1.0,
                ),
                alphaMode=alpha_mode,
                doubleSided=True,
            )
        )

    # Exact v2.7.1 6-node / 4-mesh structure verified on real Old 3DS hardware
    meshes = [
        make_quad_mesh("mesh_bg", 24.0, 12.0, 0),
        make_quad_mesh("mesh_logo", 12.8, 6.4, 1),
        make_quad_mesh("mesh_console", 8.8, 8.8, 2),
        make_quad_mesh("mesh_arc", 4.6, 2.3, 3),
    ]

    nodes = [
        gltflib.Node(name="Backdrop", mesh=0, translation=[0.0, 1.0, -2.0]),
        gltflib.Node(name="Logo", mesh=1, translation=[-4.8, 0.8, 0.5]),
        gltflib.Node(name="Console3DS", mesh=2, translation=[5.6, 0.4, 1.8]),
        gltflib.Node(name="Arc0", mesh=3, translation=[5.6, 5.1, 1.2], scale=[0.72, 0.72, 1.0]),
        gltflib.Node(name="Arc1", mesh=3, translation=[5.6, 5.65, 1.1], scale=[0.92, 0.92, 1.0]),
        gltflib.Node(name="Arc2", mesh=3, translation=[5.6, 6.2, 1.0], scale=[1.12, 1.12, 1.0]),
    ]

    duration = 4.0
    n_keys = 49
    times = [duration * i / (n_keys - 1) for i in range(n_keys)]
    t_acc = bb.add_accessor(times, 5126, "SCALAR", with_minmax=True)

    samplers: list[gltflib.AnimationSampler] = []
    channels: list[gltflib.Channel] = []

    def add_anim(node_idx: int, path: str, values, acc_type: str) -> None:
        v_acc = bb.add_accessor(values, 5126, acc_type)
        s_idx = len(samplers)
        samplers.append(gltflib.AnimationSampler(input=t_acc, output=v_acc, interpolation="LINEAR"))
        channels.append(gltflib.Channel(sampler=s_idx, target=gltflib.Target(node=node_idx, path=path)))

    # 1. Logo: gentle slide-in + smooth float
    logo_pos = []
    for t in times:
        u = t / duration
        slide = -2.2 * math.exp(-t * 6.5) * (1.0 - u)
        hover = 0.24 * math.sin(2.0 * math.pi * u)
        logo_pos.append((-4.8 + slide, 0.8 + hover, 0.5))
    add_anim(1, "translation", logo_pos, "VEC3")

    # 2. Console3DS: gentle 3D sway (Y +-16 deg, Z +-3.5 deg) + vertical bob
    con_pos = []
    con_rot = []
    for t in times:
        u = t / duration
        bob = 0.42 * math.sin(2.0 * math.pi * u)
        ry = math.radians(16.0) * math.sin(2.0 * math.pi * u)
        rz = math.radians(3.5) * math.sin(4.0 * math.pi * u)
        con_pos.append((5.6, 0.4 + bob, 1.8))
        con_rot.append(euler_to_quat(0.0, ry, rz))
    add_anim(2, "translation", con_pos, "VEC3")
    add_anim(2, "rotation", con_rot, "VEC4")

    # 3. Wireless broadcast arcs: staggered outward wave pulse
    for idx, (node_idx, base_y, base_s, phase_off) in enumerate(
        [(3, 5.1, 0.72, 0.0), (4, 5.65, 0.92, 0.33), (5, 6.2, 1.12, 0.66)]
    ):
        a_pos = []
        a_scl = []
        for t in times:
            u = (t / duration + phase_off) % 1.0
            pulse = 0.5 - 0.5 * math.cos(2.0 * math.pi * u)
            s = base_s * (0.85 + 0.28 * pulse)
            y = base_y + 0.32 * pulse
            a_pos.append((5.6, y, 1.2 - idx * 0.1))
            a_scl.append((s, s, 1.0))
        add_anim(node_idx, "translation", a_pos, "VEC3")
        add_anim(node_idx, "scale", a_scl, "VEC3")

    animation = gltflib.Animation(name="BannerLoop", samplers=samplers, channels=channels)

    model = gltflib.GLTFModel(
        asset=gltflib.Asset(version="2.0", generator="hzmod2026-gen_banner_3d"),
        scene=0,
        scenes=[gltflib.Scene(nodes=list(range(len(nodes))))],
        nodes=nodes,
        meshes=meshes,
        materials=materials,
        textures=textures,
        samplers=samplers_gltf,
        images=images,
        accessors=bb.accessors,
        bufferViews=bb.views,
        buffers=[gltflib.Buffer(uri="buffer.bin", byteLength=len(bb.buf))],
        animations=[animation],
    )
    gltf = gltflib.GLTF(model=model, resources=[gltflib.FileResource("buffer.bin", data=bytes(bb.buf))])
    out_glb.parent.mkdir(parents=True, exist_ok=True)
    gltf.export_glb(str(out_glb))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out_dir", type=Path, help="Output directory for .glb and .cgfx files")
    parser.add_argument("--pycgfx-dir", type=Path, default=Path("/tmp/pycgfx"))
    args = parser.parse_args()

    sys.path.insert(0, str(args.pycgfx_dir))
    import main as pycgfx_main  # noqa: E402

    for name, himem in (("banner_std", False), ("banner_himem", True)):
        glb_path = args.out_dir / f"{name}.glb"
        cgfx_path = args.out_dir / f"{name}.cgfx"
        build_banner_glb(glb_path, himem=himem)
        gltf = gltflib.GLTF.load(str(glb_path), load_file_resources=True)
        cgfx_obj = pycgfx_main.convert_gltf(gltf)
        data = pycgfx_main.write(cgfx_obj)
        cgfx_path.write_bytes(data)
        print(f"Built {cgfx_path.name}: {len(data)} bytes ({len(data)/1024:.1f} KiB, limit 512 KiB)")
        assert len(data) <= 0x80000, f"{cgfx_path.name} exceeds 512 KiB!"


if __name__ == "__main__":
    main()
