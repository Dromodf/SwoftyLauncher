"""Dungeon Works models. Run: python3 models.py (writes the .obj files next to it, textured from atlas.png and fx.png).

atlas.svg and fx.svg are drawn to the regions below; render them with `magick -background none atlas.svg atlas.png`.
"""

import math
import os
import sys

here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(here, "..", "..", "maps-shared"))

from objkit import Atlas, Mesh, box, cylinder, disc, lathe, sphere  # noqa: E402

A = Atlas(1024, 1024)
IRON = A.region(0, 0, 128, 128)
IRON_HI = A.region(128, 0, 256, 128)
RUST = A.region(256, 0, 384, 128)
STEEL = A.region(384, 0, 512, 128)
WOOD = A.region(512, 0, 768, 128)
WOOD_DARK = A.region(768, 0, 896, 128)
CLOTH = A.region(896, 0, 1024, 128)
STONE = A.region(0, 128, 256, 384)
STONE_DARK = A.region(256, 128, 384, 256)
HOLE = A.region(256, 256, 384, 384)
FUR = A.region(384, 128, 640, 384)
PINK = A.region(640, 128, 768, 256)
EYE = A.region(768, 128, 832, 192)
WHITE = A.region(832, 128, 896, 192)
WHISKER = A.region(896, 128, 1024, 192)
BONE = A.region(768, 192, 896, 256)
SKULL = A.region(640, 256, 768, 384)
WHEEL = A.region(768, 256, 896, 384)
WATER = A.region(896, 192, 1024, 320)
STONE_TOP = A.region(0, 384, 256, 640)
EMBER = A.region(256, 384, 384, 512)

F = Atlas(512, 512)
FLAME = F.region(0, 0, 128, 256)
GLOW = F.region(128, 0, 384, 256)
DUST = F.region(384, 0, 512, 128)
RIPPLE = F.region(384, 128, 512, 256)
WEB = F.region(0, 256, 256, 512)
DROP = F.region(256, 256, 320, 320)


def out(mesh, name):
    mesh.write(os.path.join(here, name + ".obj"), name)


def quad_xy(w, h, region, y0=0.0):
    m = Mesh()
    u0, v0, u1, v1 = region
    a = m.vert((-w / 2, y0, 0), (u0, v0))
    b = m.vert((w / 2, y0, 0), (u1, v0))
    c = m.vert((w / 2, y0 + h, 0), (u1, v1))
    d = m.vert((-w / 2, y0 + h, 0), (u0, v1))
    m.flat.update([a, b, c, d])
    m.quad(a, b, c, d)
    m.quad(a, d, c, b)
    return m


def two_sided(m):
    m.tris.extend([(a, c, b) for a, b, c in list(m.tris)])
    return m


def spike(s, h, region):
    m = Mesh()
    u0, v0, u1, v1 = region
    pts = [(-s, 0, -s), (s, 0, -s), (s, 0, s), (-s, 0, s)]
    tip = (0, -h, 0)
    for i in range(4):
        p, q = pts[i], pts[(i + 1) % 4]
        a = m.vert(p, (u0, v1))
        b = m.vert(q, (u1, v1))
        c = m.vert(tip, ((u0 + u1) / 2, v0))
        m.flat.update([a, b, c])
        m.tri(a, c, b)
    return m


def torus(r, t, region, seg=16, sides=8):
    prof = [(r + t * math.cos(2 * math.pi * k / sides), t * math.sin(2 * math.pi * k / sides)) for k in range(sides + 1)]
    return lathe(prof, region, seg)


def gate_frame():
    m = Mesh()
    for side in (-1, 1):
        x = side * 0.69
        m.add(box(0.3, 3.0, 0.56, STONE).move(x, 0, 0))
        m.add(box(0.36, 0.14, 0.62, STONE_DARK).move(x, 0, 0))
        m.add(box(0.34, 0.12, 0.6, STONE_DARK).move(x, 2.88, 0))
        for y in (0.9, 1.9):
            m.add(box(0.32, 0.07, 0.58, IRON).move(x, y, 0))
        m.add(box(0.06, 2.6, 0.08, IRON_HI).move(x - side * 0.17, 0.15, 0))
    m.add(box(1.74, 0.5, 0.64, STONE).move(0, 2.95, 0))
    m.add(box(1.8, 0.1, 0.7, STONE_DARK).move(0, 3.45, 0))
    drum = cylinder(0.11, 1.1, WOOD_DARK, seg=14, cap_region=IRON).rot_z(90).move(0.55, 3.2, -0.33)
    m.add(drum)
    for side in (-1, 1):
        m.add(box(0.06, 0.3, 0.1, IRON).move(side * 0.58, 3.05, -0.33))
    m.add(box(0.12, 0.42, 0.06, IRON).move(0.0, 3.0, -0.33))
    return m


def portcullis():
    m = Mesh()
    w = 1.06
    for i in range(6):
        x = -w / 2 + 0.06 + i * (w - 0.12) / 5
        m.add(box(0.075, 1.52, 0.075, IRON).move(x, 0.16, 0))
        m.add(spike(0.045, 0.16, IRON_HI).move(x, 0.16, 0))
    for y in (0.42, 0.9, 1.38):
        m.add(box(w, 0.075, 0.1, IRON_HI).move(0, y, 0))
        for i in range(6):
            x = -w / 2 + 0.06 + i * (w - 0.12) / 5
            m.add(sphere(0.022, RUST, seg=6, rings=4).move(x, y + 0.02, -0.055))
    m.add(box(w + 0.04, 0.09, 0.12, RUST).move(0, 1.62, 0))
    for side in (-1, 1):
        m.add(torus(0.035, 0.012, IRON, seg=10, sides=6).rot_x(90).move(side * 0.42, 1.74, 0))
    return m


def chain_link():
    return torus(0.04, 0.011, IRON_HI, seg=12, sides=6).scale(0.65, 1.0, 1.0).rot_x(90).scale(1.0, 1.35, 1.0)


def rat_body():
    prof = [(0.0, 0.0), (0.05, 0.01), (0.09, 0.04), (0.115, 0.09), (0.125, 0.15), (0.12, 0.21), (0.1, 0.27),
            (0.075, 0.31), (0.0, 0.335)]
    m = lathe(prof, FUR, seg=20, radius=lambda th, j: 1.0 + 0.08 * max(0.0, math.cos(th - math.pi * 1.5)))
    m.rot_x(90).move(0, 0, -0.17)
    m.scale(1.0, 0.92, 1.0)
    return m


def rat_head():
    prof = [(0.0, 0.0), (0.075, 0.01), (0.088, 0.05), (0.075, 0.1), (0.045, 0.15), (0.02, 0.18), (0.0, 0.19)]
    m = lathe(prof, FUR, seg=18).rot_x(90)
    m.scale(1.0, 0.9, 1.0)
    m.add(sphere(0.024, PINK, seg=10, rings=6).move(0, -0.024, 0.165))
    for side in (-1, 1):
        m.add(sphere(0.024, EYE, seg=10, rings=6).move(side * 0.045, 0.012, 0.075))
        m.add(sphere(0.008, WHITE, seg=6, rings=4).move(side * 0.05, 0.044, 0.09))
        for k in (-1, 0, 1):
            w = box(0.13, 0.005, 0.005, WHISKER).move(side * 0.07, 0.0, 0.0)
            w.rot_z(side * k * 10).move(side * 0.02, -0.01 + k * 0.006, 0.15)
            m.add(w)
    m.add(box(0.05, 0.012, 0.02, PINK).move(0, -0.05, 0.14))
    return m


def rat_ear():
    m = lathe([(0.0, 0.0), (0.052, 0.0), (0.058, 0.012), (0.045, 0.02), (0.0, 0.01)], PINK, seg=16)
    m.rot_x(-80).scale(1.0, 1.15, 1.0)
    return m


def rat_leg():
    m = cylinder(0.022, 0.1, FUR, seg=8, caps=False).move(0, -0.1, 0)
    m.add(box(0.045, 0.02, 0.07, PINK).move(0, -0.11, 0.015))
    for k in (-1, 0, 1):
        m.add(sphere(0.009, PINK, seg=5, rings=3).move(k * 0.014, -0.11, 0.05))
    return m


def rat_tail(r0, r1, length):
    m = lathe([(r0, 0.0), (r1, length)], PINK, seg=8).rot_x(-90)
    m.add(sphere(r1, PINK, seg=8, rings=4).move(0, -r1, -length))
    return m


def rat_hole():
    m = Mesh()
    m.add(box(1.16, 0.47, 1.16, STONE, sides={"+y": STONE_TOP}))
    m.add(box(1.2, 0.06, 1.2, STONE_DARK).move(0, 0.44, 0))
    m.add(lathe([(0.27, 0.5), (0.31, 0.53), (0.3, 0.56), (0.24, 0.55), (0.21, 0.48)], STONE_DARK, seg=24))
    m.add(disc(0.22, 0.505, HOLE, seg=24))
    for i in range(4):
        x = -0.15 + i * 0.1
        m.add(box(0.035, 0.03, 0.46, RUST).move(x, 0, 0).rot_x(-28).move(0.0, 0.62, 0.32))
    m.add(box(0.46, 0.03, 0.04, RUST).rot_x(-28).move(0.0, 0.66, 0.15))
    m.add(box(0.46, 0.03, 0.04, RUST).rot_x(-28).move(0.0, 0.84, 0.48))
    arch = Mesh()
    for k in range(9):
        a = math.pi * k / 8
        arch.add(box(0.05, 0.05, 0.03, STONE_DARK).move(0.16 * math.cos(a), 0.12 + 0.13 * math.sin(a), 0))
    m.add(arch.move(0, 0, -0.585))
    m.add(quad_xy(0.3, 0.24, HOLE).move(0, 0.0, -0.586))
    for (x, z) in [(0.38, 0.32), (-0.36, -0.3), (0.3, -0.38)]:
        m.add(sphere(0.03, BONE, seg=6, rings=4).scale(1.0, 0.6, 1.0).move(x, 0.5, z))
    return m


def cart_body():
    m = Mesh()
    b, t, y0, y1 = 0.38, 0.48, 0.2, 0.6

    def side(p, q, r, s, region):
        u0, v0, u1, v1 = region
        a = m.vert(p, (u0, v0))
        bb = m.vert(q, (u1, v0))
        c = m.vert(r, (u1, v1))
        d = m.vert(s, (u0, v1))
        m.flat.update([a, bb, c, d])
        m.quad(a, bb, c, d)

    corners_lo = [(-b, y0, -b), (b, y0, -b), (b, y0, b), (-b, y0, b)]
    corners_hi = [(-t, y1, -t), (t, y1, -t), (t, y1, t), (-t, y1, t)]
    for i in range(4):
        j = (i + 1) % 4
        side(corners_lo[j], corners_lo[i], corners_hi[i], corners_hi[j], WOOD)
        inner = [(c[0] * 0.9, c[1], c[2] * 0.9) for c in (corners_lo[i], corners_lo[j], corners_hi[j], corners_hi[i])]
        side(inner[0], inner[1], inner[2], inner[3], WOOD_DARK)
    side((-b, y0, b), (b, y0, b), (b, y0, -b), (-b, y0, -b), WOOD_DARK)
    side((-b * 0.92, 0.42, -b * 0.92), (b * 0.92, 0.42, -b * 0.92), (b * 0.92, 0.42, b * 0.92), (-b * 0.92, 0.42, b * 0.92), WOOD_DARK)
    for y, s in ((0.27, b + (t - b) * 0.18), (0.55, t - 0.01)):
        for i in range(4):
            ring = box(2 * s + 0.03, 0.05, 0.03, IRON).move(0, y, s + 0.005).rot_y(90 * i)
            m.add(ring)
    for z in (-0.25, 0.25):
        m.add(cylinder(0.025, 0.9, IRON, seg=8).rot_z(90).move(0.45, 0.16, z))
    m.add(box(0.12, 0.12, 0.12, IRON_HI).move(0, 0.18, 0.47))
    m.add(box(0.12, 0.12, 0.12, IRON_HI).move(0, 0.18, -0.47))
    return m


def cart_wheel():
    m = cylinder(0.16, 0.07, RUST, seg=18, cap_region=WHEEL).move(0, -0.035, 0).rot_z(90)
    m.add(cylinder(0.05, 0.1, IRON_HI, seg=8).move(0, -0.05, 0).rot_z(90))
    return m


def rails():
    m = Mesh()
    length = 3.6
    for side in (-1, 1):
        m.add(box(0.05, 0.07, length, STEEL).move(side * 0.32, 0.0, 0))
        m.add(box(0.09, 0.02, length, IRON).move(side * 0.32, 0.0, 0))
    n = 9
    for i in range(n):
        z = -length / 2 + 0.2 + i * (length - 0.4) / (n - 1)
        m.add(box(0.92, 0.035, 0.14, WOOD_DARK).move(0, 0.0, z))
    for side in (-1, 1):
        x = side * 0.66
        m.add(box(0.24, 1.15, 1.12, STONE).move(x, 0, 0))
        m.add(box(0.28, 0.1, 1.16, STONE_DARK).move(x, 1.1, 0))
    top = Mesh()
    top.add(box(1.56, 0.32, 1.12, STONE, sides={"+y": STONE_TOP}).move(0, 1.18, 0))
    m.add(top)
    for z in (-0.57, 0.57):
        for k in range(7):
            a = math.pi * k / 6
            m.add(box(0.09, 0.08, 0.05, STONE_DARK).move(0.5 * math.cos(a), 0.78 + 0.34 * math.sin(a), z))
    m.add(box(1.4, 0.05, 0.03, WOOD).move(0, 1.08, -0.585))
    return m


def torch():
    m = Mesh()
    m.add(box(0.16, 0.3, 0.04, IRON).move(0, -0.15, 0))
    m.add(sphere(0.02, IRON_HI, seg=6, rings=4).move(0, 0.1, 0.03))
    m.add(sphere(0.02, IRON_HI, seg=6, rings=4).move(0, -0.1, 0.03))
    arm = box(0.04, 0.04, 0.22, IRON).move(0, -0.02, 0.11)
    m.add(arm)
    cup = lathe([(0.0, 0.0), (0.04, 0.0), (0.07, 0.07), (0.075, 0.1), (0.06, 0.1)], IRON_HI, seg=12).move(0, 0.0, 0.22)
    m.add(cup)
    stick = cylinder(0.032, 0.42, WOOD, seg=10).move(0, -0.06, 0).rot_x(18).move(0, 0.04, 0.22)
    m.add(stick)
    wrap = cylinder(0.046, 0.12, CLOTH, seg=10).rot_x(18).move(0, 0.38, 0.33)
    m.add(wrap)
    m.add(sphere(0.05, EMBER, seg=10, rings=6).scale(1.0, 0.6, 1.0).rot_x(18).move(0, 0.49, 0.37))
    return m


def flame():
    m = Mesh()
    for rot in (0, 60, 120):
        m.add(quad_xy(0.34, 0.56, FLAME).rot_y(rot))
    return m


def glow():
    return quad_xy(1.0, 1.0, GLOW, y0=-0.5)


def cage():
    m = Mesh()
    r, h = 0.3, 0.62
    m.add(torus(r, 0.018, IRON_HI, seg=24, sides=6))
    m.add(torus(r, 0.018, IRON_HI, seg=24, sides=6).move(0, h * 0.55, 0))
    m.add(lathe([(r, h), (r * 0.9, h + 0.14), (r * 0.55, h + 0.24), (0.04, h + 0.28), (0.0, h + 0.29)], IRON, seg=16))
    m.add(disc(r, 0.0, IRON, seg=20, up=True))
    for k in range(12):
        a = 2 * math.pi * k / 12
        m.add(box(0.025, h, 0.025, IRON).move(r * math.cos(a), 0, r * math.sin(a)))
    m.add(torus(0.06, 0.014, IRON_HI, seg=12, sides=6).rot_x(90).move(0, h + 0.33, 0))
    skull = sphere(0.12, SKULL, seg=14, rings=10).scale(1.0, 0.95, 1.1).rot_y(90).move(0.04, 0.03, 0.0)
    skull.add(box(0.12, 0.05, 0.09, BONE).move(0.04, 0.02, 0.06))
    m.add(skull.rot_y(-25))
    m.add(cylinder(0.018, 0.3, BONE, seg=6).rot_z(80).move(0.12, 0.03, -0.12))
    return m


def bars():
    m = Mesh()
    w, h = 2.3, 4.0
    for i in range(7):
        x = -w / 2 + i * w / 6
        m.add(box(0.07, h, 0.07, IRON).move(x, 0, 0))
    for y in (0.05, h * 0.36, h * 0.7, h - 0.07):
        m.add(box(w + 0.1, 0.08, 0.09, IRON_HI).move(0, y, 0))
    return m


def drop():
    return sphere(0.04, WATER, seg=8, rings=6).scale(1.0, 1.5, 1.0)


def puddle():
    prof = [(0.0, 0.0), (0.3, 0.0), (0.34, 0.004), (0.36, 0.0)]
    return two_sided(lathe(prof, WATER, seg=24, radius=lambda th, j: 1.0 + 0.12 * math.sin(3 * th) + 0.06 * math.cos(5 * th)))


def ripple():
    m = Mesh()
    u0, v0, u1, v1 = RIPPLE
    a = m.vert((-0.5, 0, -0.5), (u0, v0))
    b = m.vert((0.5, 0, -0.5), (u1, v0))
    c = m.vert((0.5, 0, 0.5), (u1, v1))
    d = m.vert((-0.5, 0, 0.5), (u0, v1))
    m.flat.update([a, b, c, d])
    m.quad(a, d, c, b)
    return two_sided(m)


def web():
    return quad_xy(1.4, 1.4, WEB)


def dust():
    return quad_xy(1.0, 1.0, DUST, y0=-0.5)


if __name__ == "__main__":
    out(gate_frame(), "gate-frame")
    out(portcullis(), "portcullis")
    out(chain_link(), "chain-link")
    out(rat_body(), "rat-body")
    out(rat_head(), "rat-head")
    out(rat_ear(), "rat-ear")
    out(rat_leg(), "rat-leg")
    out(rat_tail(0.026, 0.019, 0.17), "rat-tail-1")
    out(rat_tail(0.019, 0.013, 0.16), "rat-tail-2")
    out(rat_tail(0.013, 0.006, 0.15), "rat-tail-3")
    out(rat_hole(), "rat-hole")
    out(cart_body(), "cart-body")
    out(cart_wheel(), "cart-wheel")
    out(rails(), "rails")
    out(torch(), "torch")
    out(flame(), "flame")
    out(glow(), "glow")
    out(cage(), "cage")
    out(bars(), "bars")
    out(drop(), "drop")
    out(puddle(), "puddle")
    out(ripple(), "ripple")
    out(web(), "web")
    out(dust(), "dust")
