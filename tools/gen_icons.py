"""Draws Orbit's crisp geometric Metro / Segoe MDL2-style icon set as LVGL A8 images.

Icons live on a 24x24 grid with clean flat-capped geometric strokes (1.75 unit)
and razor-sharp corners, supersampled 8x and downsampled with LANCZOS.

  python3 tools/gen_icons.py            -> main/assets/gen/icons.c + icons.h
  python3 tools/gen_icons.py --sheet p  -> also writes a contact sheet PNG to p
"""
import math
import sys
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw

SS = 8
OUT = Path(__file__).resolve().parent.parent / "main" / "assets" / "gen"


class Ic:
    def __init__(self, size):
        self.size = size
        self.k = size * SS / 24.0
        self.img = Image.new("L", (size * SS, size * SS), 0)

    # -- plumbing ---------------------------------------------------------
    def _layer(self):
        im = Image.new("L", self.img.size, 0)
        return im, ImageDraw.Draw(im)

    def _add(self, layer):
        self.img = ImageChops.lighter(self.img, layer)

    def _cut(self, layer):
        self.img = ImageChops.multiply(self.img, ImageChops.invert(layer))

    def _p(self, x, y):
        return (x * self.k, y * self.k)

    def _disc(self, d, x, y, r):
        cx, cy = self._p(x, y)
        rr = r * self.k
        d.ellipse((cx - rr, cy - rr, cx + rr, cy + rr), fill=255)

    def _seg_quad(self, d, a, b, w):
        ax, ay = self._p(*a)
        bx, by = self._p(*b)
        dx, dy = bx - ax, by - ay
        L = math.hypot(dx, dy)
        if L < 1e-6:
            return
        hw = w * self.k * 0.5
        nx, ny = -dy / L * hw, dx / L * hw
        d.polygon([(ax + nx, ay + ny), (bx + nx, by + ny), (bx - nx, by - ny), (ax - nx, ay - ny)], fill=255)

    def _stroke(self, d, pts, w, closed):
        """Crisp Metro stroke: flat butt endpoints, tight bevel/miter joins."""
        pts = list(pts)
        if len(pts) < 2:
            return
        if closed:
            pts.append(pts[0])
        for a, b in zip(pts, pts[1:]):
            self._seg_quad(d, a, b, w)
        # Fill interior corners cleanly without protruding round blobs at endpoints.
        start_idx = 0 if closed else 1
        end_idx = len(pts) - 1
        for idx in range(start_idx, end_idx):
            p = pts[idx]
            prev_p = pts[idx - 1] if idx > 0 else pts[-2]
            next_p = pts[idx + 1]
            v1x, v1y = p[0] - prev_p[0], p[1] - prev_p[1]
            v2x, v2y = next_p[0] - p[0], next_p[1] - p[1]
            l1, l2 = math.hypot(v1x, v1y), math.hypot(v2x, v2y)
            if l1 < 1e-6 or l2 < 1e-6:
                continue
            # Clean bevel/miter join for sharp angles; subtle micro-dot only on smooth curves
            dot_cos = (v1x * v2x + v1y * v2y) / (l1 * l2)
            if dot_cos > 0.85:
                self._disc(d, p[0], p[1], w * 0.49)
            else:
                # Sharp square/bevel corner fill
                n1x, n1y = -v1y / l1, v1x / l1
                n2x, n2y = -v2y / l2, v2x / l2
                cross = v1x * v2y - v1y * v2x
                sign = 1.0 if cross < 0 else -1.0
                hw = w * 0.5
                p1 = (p[0] + sign * n1x * hw, p[1] + sign * n1y * hw)
                p2 = (p[0] + sign * n2x * hw, p[1] + sign * n2y * hw)
                # Miter point clamped to avoid spikes
                mx, my = (n1x + n2x), (n1y + n2y)
                ml = math.hypot(mx, my)
                if ml > 0.35:
                    scale = min(hw / (ml * 0.5), hw * 1.45)
                    mp = (p[0] + sign * mx / ml * scale, p[1] + sign * my / ml * scale)
                    d.polygon([self._p(*p), self._p(*p1), self._p(*mp), self._p(*p2)], fill=255)
                else:
                    d.polygon([self._p(*p), self._p(*p1), self._p(*p2)], fill=255)

    # -- primitives -------------------------------------------------------
    def line(self, pts, w=1.75, closed=False):
        im, d = self._layer()
        self._stroke(d, pts, w, closed)
        self._add(im)

    def dot(self, x, y, r):
        im, d = self._layer()
        self._disc(d, x, y, r)
        self._add(im)

    def sq(self, x, y, half):
        """Sharp square dot centered at (x, y)."""
        self.rect_fill(x - half, y - half, x + half, y + half)

    def cut_dot(self, x, y, r):
        im, d = self._layer()
        self._disc(d, x, y, r)
        self._cut(im)

    def poly(self, pts):
        im, d = self._layer()
        d.polygon([self._p(*p) for p in pts], fill=255)
        self._add(im)

    def cut_poly(self, pts):
        im, d = self._layer()
        d.polygon([self._p(*p) for p in pts], fill=255)
        self._cut(im)

    @staticmethod
    def arc_pts(cx, cy, r, a0, a1, n=48):
        return [
            (cx + r * math.cos(math.radians(a0 + (a1 - a0) * i / n)),
             cy + r * math.sin(math.radians(a0 + (a1 - a0) * i / n)))
            for i in range(n + 1)
        ]

    def arc(self, cx, cy, r, a0, a1, w=1.75):
        self.line(self.arc_pts(cx, cy, r, a0, a1), w)

    def ring(self, cx, cy, r, w=1.75):
        self.line(self.arc_pts(cx, cy, r, 0, 360, 72), w, closed=True)

    def rect(self, x0, y0, x1, y1, w=1.75):
        self.line([(x0, y0), (x1, y0), (x1, y1), (x0, y1)], w, closed=True)

    def rect_fill(self, x0, y0, x1, y1):
        self.poly([(x0, y0), (x1, y0), (x1, y1), (x0, y1)])

    def done(self):
        return self.img.resize((self.size, self.size), Image.LANCZOS)


# -- Metro / MDL2 geometric icons -----------------------------------------
def clock(i):
    i.ring(12, 12, 9.2)
    i.line([(12, 6.2), (12, 12), (16.2, 14.5)])


def music(i):
    i.line([(9.5, 17.5), (9.5, 5), (19.5, 3.2), (19.5, 15.5)], 1.8)
    i.line([(9.5, 8.6), (19.5, 6.8)], 1.6)
    i.dot(6.8, 17.5, 2.8)
    i.dot(16.8, 15.5, 2.8)


def keys(i):
    i.rect_fill(3, 3, 10.6, 10.6)
    i.rect(13.4, 3, 21, 10.6)
    i.rect(3, 13.4, 10.6, 21)
    i.rect(13.4, 13.4, 21, 21)


def bell(i):
    body = i.arc_pts(12, 10.2, 5.8, 180, 360, 24) + [(17.8, 15.2), (20.2, 17.8), (3.8, 17.8), (6.2, 15.2)]
    i.line(body, 1.75, closed=True)
    i.line([(12, 2.2), (12, 4.4)], 1.75)
    i.line([(9.5, 20.5), (14.5, 20.5)], 1.75)


def pin(i):
    top = i.arc_pts(12, 9.2, 6.2, 150, 390, 32)
    i.line(top + [(12, 21.8)], 1.75, closed=True)
    i.sq(12, 9.2, 1.9)


def camera(i):
    i.line([(8.2, 6.5), (9.8, 4), (14.2, 4), (15.8, 6.5)])
    i.rect(2.5, 6.5, 21.5, 19.5)
    i.ring(12, 13, 3.6)


def image(i):
    i.rect(2.8, 4, 21.2, 20)
    i.sq(8.2, 9, 1.5)
    i.line([(3.4, 18), (9, 12.6), (12.6, 16), (16.4, 12), (20.6, 16.8)])


def paw(i):
    i.dot(6.0, 10.2, 1.9)
    i.dot(10.0, 6.4, 2.0)
    i.dot(14.8, 6.6, 2.0)
    i.dot(18.5, 10.6, 1.9)
    i.poly([(12.2, 10.8), (17.2, 14.8), (17.2, 19.0), (14.2, 20.0), (12.2, 19.0),
            (10.2, 20.0), (7.2, 18.8), (7.2, 14.8)])


def spark(i):
    # Cortana-inspired concentric Metro rings + inner star spark
    i.ring(12, 12, 8.8, 1.8)
    i.ring(12, 12, 4.6, 2.2)


def gear(i):
    for n in range(8):
        a = math.radians(n * 45)
        i.line([(12 + 6.8 * math.cos(a), 12 + 6.8 * math.sin(a)),
                (12 + 9.8 * math.cos(a), 12 + 9.8 * math.sin(a))], 2.4)
    i.ring(12, 12, 6.2, 2.0)
    i.ring(12, 12, 2.3, 1.7)


def timer(i):
    i.ring(12, 13.5, 7.8)
    i.line([(9, 2.4), (15, 2.4)], 1.8)
    i.line([(12, 13.5), (12, 8.6)], 1.8)
    i.line([(18.2, 6.2), (20.0, 8.0)], 1.8)


def play(i):
    i.poly([(7.5, 4.5), (19.5, 12), (7.5, 19.5)])


def pause(i):
    i.rect_fill(6.2, 4.5, 9.8, 19.5)
    i.rect_fill(14.2, 4.5, 17.8, 19.5)


def nxt(i):
    i.poly([(4.8, 5.5), (14.8, 12), (4.8, 18.5)])
    i.rect_fill(17.2, 5.5, 19.6, 18.5)


def prev(i):
    i.poly([(19.2, 5.5), (9.2, 12), (19.2, 18.5)])
    i.rect_fill(4.4, 5.5, 6.8, 18.5)


def _speaker(i):
    i.poly([(3.2, 9.2), (7.2, 9.2), (12.0, 4.8), (12.0, 19.2), (7.2, 14.8), (3.2, 14.8)])


def vol_up(i):
    _speaker(i)
    i.arc(12, 12, 4.2, -44, 44, 1.75)
    i.arc(12, 12, 7.8, -44, 44, 1.75)


def vol_down(i):
    _speaker(i)
    i.arc(12, 12, 4.5, -44, 44, 1.75)


def bluetooth(i):
    i.line([(6.5, 7.5), (17.2, 16.5), (12, 21.2), (12, 2.8), (17.2, 7.5), (6.5, 16.5)], 1.75)


def wifi(i):
    i.arc(12, 18.5, 12.6, 226, 314, 1.75)
    i.arc(12, 18.5, 8.2, 226, 314, 1.75)
    i.arc(12, 18.5, 4.0, 226, 314, 1.75)
    i.sq(12, 18.8, 1.35)


def sun(i):
    i.ring(12, 12, 4.0, 1.75)
    for n in range(8):
        a = math.radians(n * 45)
        i.line([(12 + 7.0 * math.cos(a), 12 + 7.0 * math.sin(a)),
                (12 + 9.8 * math.cos(a), 12 + 9.8 * math.sin(a))], 1.75)


def moon(i):
    i.dot(11.4, 12.5, 8.8)
    i.cut_dot(16.4, 8.4, 7.6)


def torch(i):
    i.line([(6.8, 3.2), (17.2, 3.2), (17.2, 6.8), (14.4, 10.4), (14.4, 20.8),
            (9.6, 20.8), (9.6, 10.4), (6.8, 6.8)], 1.75, closed=True)
    i.line([(12, 12.5), (12, 15.5)], 1.8)


def bolt(i):
    i.poly([(13.8, 2.0), (5.2, 13.5), (11.2, 13.5), (9.8, 22.0), (18.8, 10.0), (12.8, 10.0)])


def back(i):
    i.line([(15.0, 4.5), (7.5, 12), (15.0, 19.5)], 2.0)


def check(i):
    i.line([(4.2, 12.4), (9.6, 17.8), (19.8, 6.2)], 2.1)


def close(i):
    i.line([(5.5, 5.5), (18.5, 18.5)], 2.0)
    i.line([(18.5, 5.5), (5.5, 18.5)], 2.0)


def plus(i):
    i.line([(12, 4.5), (12, 19.5)], 2.0)
    i.line([(4.5, 12), (19.5, 12)], 2.0)


def minus(i):
    i.line([(4.5, 12), (19.5, 12)], 2.0)


def phone(i):
    i.rect(6.2, 2.4, 17.8, 21.6)
    i.line([(10.5, 18.4), (13.5, 18.4)], 1.75)


def apple(i):
    i.ring(12, 14.2, 6.6)
    i.line([(12, 7.6), (12.5, 3.8)], 1.8)
    i.line([(13.5, 5.2), (17.0, 3.4)], 2.0)


def ball(i):
    i.ring(12, 12, 9.0)
    i.arc(3.5, 3.5, 9.5, 12, 78)
    i.arc(20.5, 20.5, 9.5, 192, 258)


def drop(i):
    pts = [(12, 2.5)] + i.arc_pts(12, 14.2, 6.4, -42, 222, 40)
    i.line(pts, 1.75, closed=True)


def heart(i):
    left = i.arc_pts(8.1, 9, 4.4, 150, 330, 20)
    right = i.arc_pts(15.9, 9, 4.4, 210, 390, 20)
    i.line(left + right + [(12, 20.2)], 1.75, closed=True)


def steps(i):
    i.line([(3.2, 19.5), (8.2, 19.5), (8.2, 14.5), (13.2, 14.5), (13.2, 9.5),
            (18.2, 9.5), (18.2, 4.5), (21.2, 4.5)], 2.0)


def power(i):
    i.arc(12, 13, 8.0, -55, 235, 1.9)
    i.line([(12, 2.6), (12, 12.2)], 1.9)


def target(i):
    i.ring(12, 12, 6.5)
    i.sq(12, 12, 1.7)
    for a, b in (((12, 1.8), (12, 5.2)), ((12, 18.8), (12, 22.2)),
                 ((1.8, 12), (5.2, 12)), ((18.8, 12), (22.2, 12))):
        i.line([a, b], 1.75)


def link(i):
    i.rect(2.8, 8.2, 13.2, 15.8)
    i.rect(10.8, 8.2, 21.2, 15.8)


def trash(i):
    i.line([(3.8, 6.2), (20.2, 6.2)], 1.75)
    i.line([(9.2, 6.2), (9.2, 3.4), (14.8, 3.4), (14.8, 6.2)], 1.75)
    i.line([(5.8, 6.2), (6.8, 20.6), (17.2, 20.6), (18.2, 6.2)], 1.75)


def face(i):
    i.ring(12, 12, 9.0)
    i.sq(8.6, 10, 1.2)
    i.sq(15.4, 10, 1.2)
    i.arc(12, 12.2, 4.6, 25, 155)


def compass(i):
    i.ring(12, 12, 9.0)
    i.poly([(16.2, 7.8), (13.4, 13.4), (7.8, 16.2), (10.6, 10.6)])
    i.cut_dot(12, 12, 1.2)


def info(i):
    i.ring(12, 12, 9.0)
    i.line([(12, 10.8), (12, 16.8)], 2.0)
    i.sq(12, 7.4, 1.15)


def aperture(i):
    i.ring(12, 12, 9.0)
    for n in range(6):
        a = math.radians(n * 60 + 20)
        b = math.radians(n * 60 + 105)
        i.line([(12 + 9 * math.cos(a), 12 + 9 * math.sin(a)),
                (12 + 4.4 * math.cos(b), 12 + 4.4 * math.sin(b))], 1.5)


def stop(i):
    i.rect_fill(5.5, 5.5, 18.5, 18.5)


def restart(i):
    i.arc(12, 12.5, 8.0, -50, 250, 1.9)
    i.line([(12.5, 1.6), (16.8, 5.4), (12.2, 8.8)], 2.0)


def zzz(i):
    i.line([(3.8, 5), (11, 5), (3.8, 13), (11, 13)], 1.9)
    i.line([(13.8, 12), (20.2, 12), (13.8, 19.6), (20.2, 19.6)], 1.8)


def rec(i):
    i.dot(12, 12, 7.0)


def alarm(i):
    i.ring(12, 13.5, 7.5)
    i.line([(12, 9.2), (12, 13.5), (15.0, 15.2)], 1.75)
    i.line([(3.0, 6.6), (6.6, 3.0)], 2.0)
    i.line([(21.0, 6.6), (17.4, 3.0)], 2.0)


def hourglass(i):
    i.line([(5.5, 2.8), (18.5, 2.8)], 2.0)
    i.line([(5.5, 21.2), (18.5, 21.2)], 2.0)
    i.line([(7.2, 3.4), (7.2, 6.6), (12, 12), (16.8, 6.6), (16.8, 3.4)], 1.75)
    i.line([(7.2, 20.6), (7.2, 17.4), (12, 12), (16.8, 17.4), (16.8, 20.6)], 1.75)


def cloud(i):
    pts = (i.arc_pts(7.5, 14.5, 4.5, 90, 250, 16)
           + i.arc_pts(12.5, 10, 5.2, 195, 345, 20)
           + i.arc_pts(17.2, 14.6, 4.4, 285, 450, 16))
    i.line(pts, 1.75, closed=True)


def calc(i):
    i.rect(4.2, 2.4, 19.8, 21.6)
    i.line([(7.8, 6.8), (16.2, 6.8)], 2.0)
    for y in (12.0, 16.8):
        for x in (8.2, 12, 15.8):
            i.sq(x, y, 1.2)


def sunrise(i):
    i.arc(12, 16, 5.0, 180, 360)
    i.line([(2.2, 16), (21.8, 16)], 1.75)
    i.line([(5.5, 20), (18.5, 20)], 1.75)
    for a in (200, 235, 270, 305, 340):
        r = math.radians(a)
        i.line([(12 + 7.4 * math.cos(r), 16 + 7.4 * math.sin(r)),
                (12 + 9.8 * math.cos(r), 16 + 9.8 * math.sin(r))], 1.75)


def dumbbell(i):
    i.line([(8, 12), (16, 12)], 2.2)
    i.rect_fill(4.4, 6.2, 8.0, 17.8)
    i.rect_fill(16.0, 6.2, 19.6, 17.8)
    i.line([(2.4, 9.2), (2.4, 14.8)], 1.9)
    i.line([(21.6, 9.2), (21.6, 14.8)], 1.9)


def monitor(i):
    i.rect(2.4, 3.8, 21.6, 16.4)
    i.line([(12, 16.4), (12, 20.6)], 1.75)
    i.line([(7.5, 20.6), (16.5, 20.6)], 1.75)


def shuffle(i):
    i.line([(2.8, 7), (7, 7), (15, 17), (20.6, 17)], 1.75)
    i.line([(2.8, 17), (7, 17), (9.3, 14.2)], 1.75)
    i.line([(12.7, 9.8), (15, 7), (20.6, 7)], 1.75)
    i.line([(17.8, 4.2), (20.8, 7), (17.8, 9.8)], 1.75)
    i.line([(17.8, 14.2), (20.8, 17), (17.8, 19.8)], 1.75)


def repeat(i):
    i.line([(17.4, 3.0), (20.6, 6.0), (17.4, 9.0)], 1.75)
    i.line([(3.4, 11.2), (3.4, 6.0), (20.0, 6.0)], 1.75)
    i.line([(6.6, 21.0), (3.4, 18.0), (6.6, 15.0)], 1.75)
    i.line([(20.6, 12.8), (20.6, 18.0), (4.0, 18.0)], 1.75)


def calendar(i):
    i.rect(3.2, 5.0, 20.8, 20.8)
    i.line([(3.2, 10.2), (20.8, 10.2)], 1.75)
    i.line([(7.8, 2.4), (7.8, 6.4)], 2.0)
    i.line([(16.2, 2.4), (16.2, 6.4)], 2.0)
    for x in (8, 12, 16):
        i.sq(x, 15.2, 1.3)


def grid(i):
    # Metro 4-tile Windows Start icon
    i.rect_fill(3.2, 3.2, 10.8, 10.8)
    i.rect_fill(13.2, 3.2, 20.8, 10.8)
    i.rect_fill(3.2, 13.2, 10.8, 20.8)
    i.rect_fill(13.2, 13.2, 20.8, 20.8)


def half(i):
    i.ring(12, 12, 9.0)
    i.poly(i.arc_pts(12, 12, 9.0, -90, 90, 24))


def globe(i):
    i.ring(12, 12, 9.0)
    i.line([(3, 12), (21, 12)], 1.65)
    i.line(i.arc_pts(4.5, 12, 11.7, -50, 50, 20), 1.65)
    i.line(i.arc_pts(19.5, 12, 11.7, 130, 230, 20), 1.65)


def month(i):
    i.rect(3.2, 4.4, 20.8, 20.8)
    i.rect_fill(3.2, 4.4, 20.8, 9.4)
    for y in (13.0, 17.2):
        for x in (8, 12, 16):
            i.sq(x, y, 1.2)


def orbit(i):
    # New Flat Metro Orbit Mark: crisp broken geometric ring + sharp diamond satellite
    i.arc(11.4, 12.6, 8.2, -16, 286, 2.3)
    # Diamond at -45 degrees
    cx, cy = 11.4 + 8.2 * 0.7071, 12.6 - 8.2 * 0.7071
    r = 2.7
    i.poly([(cx, cy - r), (cx + r, cy), (cx, cy + r), (cx - r, cy)])


def chev_down(i):
    i.line([(5.0, 8.8), (12, 15.8), (19.0, 8.8)], 2.0)


def chev_up(i):
    i.line([(5.0, 15.2), (12, 8.2), (19.0, 15.2)], 2.0)


def chev_right(i):
    i.line([(9.0, 5.0), (16.0, 12), (9.0, 19.0)], 2.0)


ICONS = [
    ("clock", clock), ("music", music), ("keys", keys), ("bell", bell), ("pin", pin),
    ("camera", camera), ("image", image), ("paw", paw), ("spark", spark), ("gear", gear),
    ("timer", timer), ("play", play), ("pause", pause), ("next", nxt), ("prev", prev),
    ("vol_up", vol_up), ("vol_down", vol_down), ("bluetooth", bluetooth), ("wifi", wifi),
    ("sun", sun), ("moon", moon), ("torch", torch), ("bolt", bolt), ("back", back),
    ("check", check), ("close", close), ("plus", plus), ("minus", minus),
    ("phone", phone), ("apple", apple), ("ball", ball),
    ("drop", drop), ("heart", heart), ("steps", steps), ("power", power), ("target", target),
    ("link", link), ("trash", trash), ("face", face), ("compass", compass),
    ("info", info), ("aperture", aperture), ("stop", stop), ("restart", restart), ("zzz", zzz),
    ("rec", rec), ("half", half), ("grid", grid), ("alarm", alarm), ("hourglass", hourglass),
    ("cloud", cloud), ("calc", calc),
    ("sunrise", sunrise), ("dumbbell", dumbbell),
    ("monitor", monitor), ("shuffle", shuffle), ("repeat", repeat),
    ("calendar", calendar),
    ("globe", globe), ("month", month), ("orbit", orbit),
    ("chev_down", chev_down), ("chev_up", chev_up), ("chev_right", chev_right),
]

SIZES = [48, 28]


def render(fn, size):
    ic = Ic(size)
    fn(ic)
    return ic.done()


def emit():
    OUT.mkdir(parents=True, exist_ok=True)
    c = ['/* Generated by tools/gen_icons.py. Do not edit. */', '#include "icons.h"', ""]
    h = ['/* Generated by tools/gen_icons.py. Do not edit. */', "#pragma once", '#include "lvgl.h"', ""]
    for name, fn in ICONS:
        for size in SIZES:
            data = render(fn, size).tobytes()
            sym = f"ic_{name}_{size}"
            c.append(f"static const uint8_t {sym}_map[] = {{")
            for o in range(0, len(data), 24):
                c.append("    " + ",".join(str(b) for b in data[o:o + 24]) + ",")
            c.append("};")
            c.append(f"const lv_image_dsc_t {sym} = {{")
            c.append("    .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8,")
            c.append(f"                .w = {size}, .h = {size}, .stride = {size} }},")
            c.append(f"    .data_size = sizeof({sym}_map), .data = {sym}_map,")
            c.append("};")
            c.append("")
            h.append(f"extern const lv_image_dsc_t {sym};")
    (OUT / "icons.c").write_text("\n".join(c) + "\n")
    (OUT / "icons.h").write_text("\n".join(h) + "\n")
    print(f"icons: {len(ICONS)} x {SIZES} -> {OUT}")


def sheet(path):
    cols, cell = 8, 96
    rows = math.ceil(len(ICONS) / cols)
    im = Image.new("RGB", (cols * cell, rows * cell), (0, 0, 0))
    for n, (name, fn) in enumerate(ICONS):
        x, y = (n % cols) * cell, (n // cols) * cell
        big = render(fn, 48)
        small = render(fn, 28)
        im.paste((255, 255, 255), (x + 8, y + 24), big)
        im.paste((0xE6, 0x00, 0x7E), (x + 62, y + 34), small)
        ImageDraw.Draw(im).text((x + 8, y + 4), name, fill=(140, 140, 140))
    im.save(path)
    print("sheet:", path)


if __name__ == "__main__":
    emit()
    if "--sheet" in sys.argv:
        sheet(sys.argv[sys.argv.index("--sheet") + 1])
