#!/usr/bin/env python3
"""Draws the figures of the v2 documentation as SVG files.

    python3 doc/v2/figures/make_figures.py            # write every figure
    python3 doc/v2/figures/make_figures.py --check    # fail if a file is stale

Only the standard library is used. Colors have one meaning in all figures:
blue is the region a process owns (primary), orange is the region it helps
(secondary), green is what was added or handed over. HOT_SPOT and WEIGHTED hold the output of balance_example.c; the
other figures are schematic. The script fails when a text is wider than its
box, estimated from the number of characters.
"""
import math
import os
import sys
import unicodedata
from xml.sax.saxutils import escape

HERE = os.path.dirname(os.path.abspath(__file__))

BLUE, ORANGE, AQUA = "#257de0", "#f47230", "#00b894"
BLUE_L, ORANGE_L, AQUA_L = "#dcebfb", "#fde4d8", "#d5f4ec"
INK, SUB, RULE, FAINT = "#191919", "#5c5c5c", "#bdbdbd", "#f3f3f3"
SANS = ("'Noto Sans CJK JP','Noto Sans JP','Hiragino Sans','Yu Gothic UI',"
        "Meiryo,sans-serif")
MONO = "'DejaVu Sans Mono',Menlo,Consolas,'Noto Sans Mono CJK JP',monospace"

# mpirun -n 16 balance_example 20 4 4 \
#   40,60,50,40,60,420,150,50,50,200,160,60,30,60,90,80
# process: (population of its region, region it helps, primary, secondary)
HOT_SPOT = [
    (40, 5, 40, 60), (60, 10, 60, 40), (50, 9, 50, 50), (40, 5, 40, 60),
    (60, 5, 60, 40), (420, 9, 90, 10), (150, 10, 100, 0), (50, 5, 50, 50),
    (50, 5, 50, 50), (200, 10, 100, 0), (160, -1, 100, 0), (60, 6, 60, 40),
    (30, 5, 30, 70), (60, 9, 60, 40), (90, 6, 90, 10), (80, 10, 80, 20)]
# mpirun -n 4 balance_example 20 4 1 120,120,120,120 [1,1,3,1]
WEIGHTS = [1, 1, 3, 1]
WEIGHTED = [(120, 2, 120, 20), (120, 2, 120, 20), (120, -1, 60, 0),
            (120, 2, 120, 20)]


PROBLEMS = []


def text_width(s, size, mono=False):
    wide = sum(unicodedata.east_asian_width(c) in "WF" for c in s)
    return size*(wide + (len(s)-wide)*(0.605 if mono else 0.56))


class Fig:
    def __init__(self, name, w, h, title):
        self.name, self.w, self.h = name, w, h
        self.title = title
        self.out = []

    def add(self, s):
        self.out.append(s)

    def rect(self, x, y, w, h, fill="none", stroke="none", rx=0, sw=1,
             dash=None):
        d = f' stroke-dasharray="{dash}"' if dash else ""
        r = f' rx="{rx}"' if rx else ""
        self.add(f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}"{r} '
                 f'fill="{fill}" stroke="{stroke}" stroke-width="{sw:g}"{d}/>')

    def line(self, x1, y1, x2, y2, stroke=RULE, sw=1, dash=None):
        d = f' stroke-dasharray="{dash}"' if dash else ""
        self.add(f'<line x1="{x1:g}" y1="{y1:g}" x2="{x2:g}" y2="{y2:g}" '
                 f'stroke="{stroke}" stroke-width="{sw:g}"{d}/>')

    def circle(self, x, y, r, fill=SUB, stroke="none", sw=1):
        self.add(f'<circle cx="{x:g}" cy="{y:g}" r="{r:g}" fill="{fill}" '
                 f'stroke="{stroke}" stroke-width="{sw:g}"/>')

    def poly(self, pts, stroke=SUB, sw=1.5, dash=None):
        d = f' stroke-dasharray="{dash}"' if dash else ""
        p = " ".join(f"{x:g},{y:g}" for x, y in pts)
        self.add(f'<polyline points="{p}" fill="none" stroke="{stroke}" '
                 f'stroke-width="{sw:g}" stroke-linejoin="round"{d}/>')

    def arrow(self, *pts, color=SUB, sw=1.5, both=False, dash=None, head=7):
        """An arrow through the points, with its head at the last one."""
        pts = [tuple(p) for p in pts]

        def tip(a, b):
            t = math.atan2(b[1]-a[1], b[0]-a[0])
            q = [(b[0]-head*math.cos(t+s*0.42), b[1]-head*math.sin(t+s*0.42))
                 for s in (1, -1)]
            p = " ".join(f"{x:.1f},{y:.1f}" for x, y in [b]+q)
            self.add(f'<polygon points="{p}" fill="{color}"/>')
            return (b[0]-0.7*head*math.cos(t), b[1]-0.7*head*math.sin(t))
        line = list(pts)
        line[-1] = tip(pts[-2], pts[-1])
        if both:
            line[0] = tip(pts[1], pts[0])
        self.poly(line, color, sw, dash)

    def text(self, x, y, s, size=13, anchor="start", weight=None, fill=INK,
             mono=False, fit=None):
        w = text_width(s, size, mono) * (1.04 if weight else 1)
        left = x - {"start": 0, "middle": w/2, "end": w}[anchor]
        if fit is not None and w > fit:
            PROBLEMS.append(f"{self.name}: {s!r} needs {w:.0f} px, "
                            f"has {fit:.0f}")
        if left < 2 or left+w > self.w-2 or y > self.h-3:
            PROBLEMS.append(f"{self.name}: {s!r} leaves the figure "
                            f"({left:.0f}..{left+w:.0f} of {self.w}, y {y:g})")
        a = f' text-anchor="{anchor}"' if anchor != "start" else ""
        b = f' font-weight="{weight}"' if weight else ""
        f = f' font-family="{MONO}"' if mono else ""
        self.add(f'<text x="{x:g}" y="{y:g}" font-size="{size:g}"{a}{b}{f} '
                 f'fill="{fill}">{escape(s)}</text>')

    def head(self, x, y, s, size=14):
        self.text(x, y, s, size, weight="bold")

    def box(self, x, y, w, h, lines, fill="#ffffff", stroke=RULE, rx=4, sw=1,
            align="middle", pad=10):
        """A box with lines of (text, options) centered vertically."""
        self.rect(x, y, w, h, fill, stroke, rx, sw)
        lines = [(s, {}) if isinstance(s, str) else s for s in lines]
        sizes = [o.get("size", 13) for _, o in lines]
        yy = y + (h - sum(sizes)*1.42)/2
        for (s, o), size in zip(lines, sizes):
            yy += size*1.42
            xx = x+w/2 if align == "middle" else x+pad
            o = dict(o, size=size)
            self.text(xx, yy-size*0.38, s, anchor=align, fit=w-pad, **o)

    def brace(self, x1, x2, y, up=True, color=SUB):
        d = -6 if up else 6
        self.poly([(x1, y), (x1, y+d), (x2, y+d), (x2, y)], color, 1.2)

    def key(self, x, y, color, label, size=12):
        self.rect(x, y-10, 11, 11, color, rx=2)
        self.text(x+17, y, label, size, fill=SUB)

    def svg(self):
        return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{self.w}" '
                f'height="{self.h}" viewBox="0 0 {self.w} {self.h}" '
                f'role="img" font-family="{SANS}">\n'
                f'<title>{escape(self.title)}</title>\n'
                f'<rect width="{self.w}" height="{self.h}" fill="#ffffff"/>\n'
                + "\n".join(self.out) + "\n</svg>\n")


FIGURES = []


def figure(*args):
    def register(f):
        FIGURES.append((f, args))
        return f
    return register


def region_xy(m, x0, y0, cell, nx=4, ny=4):
    """Upper left corner of region m; region 0 is at the lower left."""
    return x0 + (m % nx)*cell, y0 + (ny-1-m//nx)*cell


def dots(f, x, y, w, h, n, color=SUB, r=2.2, seed=0):
    """n evenly scattered dots (a low-discrepancy sequence)."""
    for i in range(37*seed, 37*seed+n):
        u, v = (0.5+(i+1)*0.7548776662) % 1, (0.5+(i+1)*0.5698402910) % 1
        f.circle(x+u*w, y+v*h, r, color)


MONO12 = {"size": 12, "mono": True}
SUB12 = {"size": 12, "fill": SUB}


# --- what OhHelp does -------------------------------------------------------

@figure("ja")
@figure("en")
def overview(lang):
    ja = lang == "ja"
    f = Fig("overview" if ja else "overview.en", 900, 430,
            "粒子の偏りと、process ごとの粒子数" if ja else
            "Uneven particles and the particles of each process")
    f.head(20, 28, "4 × 4 領域の粒子の偏り" if ja else
           "Particles in 4 × 4 regions")
    f.text(20, 48, "点 1 つが 10 粒子。左上の数字は領域の番号" if ja else
           "one dot = 10 particles; region number at top left", 12, fill=SUB)
    x0, y0, cell = 20, 62, 86
    for m, (pop, *_) in enumerate(HOT_SPOT):
        x, y = region_xy(m, x0, y0, cell)
        f.rect(x, y, cell, cell, "#ffffff", RULE)
        f.text(x+5, y+14, str(m), 11, fill=SUB)
        dots(f, x+7, y+20, cell-14, cell-27, pop//10, seed=m)
    left, pitch, bar, scale = 450, 24, 15, 0.31
    right = left+16*pitch
    panels = [
        (192, "領域の持ち主だけが計算するとき" if ja else
         "Each process computes its own region", False),
        (394, "OhHelp が分担した後" if ja else "After OhHelp shared the work",
         True)]
    for base, title, after in panels:
        f.head(left-30, base-164, title)
        for v in (0, 200, 400):
            f.line(left-4, base-v*scale, right, base-v*scale,
                   RULE if v == 0 else "#e6e6e6")
            f.text(left-10, base-v*scale+4, str(v), 11, "end", fill=SUB)
        for p, (pop, _, pri, sec) in enumerate(HOT_SPOT):
            x = left+p*pitch+(pitch-bar)/2
            v = pri if after else pop
            f.rect(x, base-v*scale, bar, v*scale, BLUE)
            if after and sec:
                f.rect(x, base-(v+sec)*scale, bar, sec*scale-1.5, ORANGE)
            f.text(x+bar/2, base+14, str(p), 10, "middle", fill=SUB)
        f.line(left-4, base-100*scale, right, base-100*scale, SUB, 1.3, "6 4")
        f.text(right+4, base-100*scale+4, "平均 100" if ja else "mean 100",
               11, fill=SUB)
    f.text(left+5.5*pitch+14, 192-420*scale+11, "420", 12)
    for base in (192, 394):
        f.text(right+4, base+14, "process", 11, fill=SUB)
    f.key(left+10, 262, BLUE, "自分の領域の粒子" if ja else
          "particles of the own region")
    f.key(left+10 + (150 if ja else 200), 262, ORANGE,
          "手伝う領域の粒子" if ja else "of the helped region")
    return f


@figure()
def family_tree():
    f = Fig("family-tree", 880, 410, "手伝いの木と領域 5 の family")
    leaf = {1: 0, 11: 1, 14: 2, 2: 3, 0: 4, 3: 5, 4: 6, 7: 7, 8: 8, 12: 9,
            13: 10, 15: 11, 6: 1.5, 5: 6.5, 9: 6.5, 10: 5}
    parent = {p: v[1] for p, v in enumerate(HOT_SPOT) if v[1] >= 0}

    def depth(p):
        return 0 if p not in parent else 1+depth(parent[p])

    def pos(p):
        return 52+70*leaf[p], 84+88*depth(p)
    x1, x2 = pos(0)[0]-32, pos(12)[0]+32
    x5, y5 = pos(5)
    neck = [(x5-34, y5-26), (x5+34, y5-26), (x5+34, y5+24), (x2, y5+58),
            (x2, y5+114), (x1, y5+114), (x1, y5+58), (x5-34, y5+24)]
    f.add('<polygon points="' + " ".join(f"{x:g},{y:g}" for x, y in neck) +
          f'" fill="#f3f3f3" stroke="{RULE}" stroke-dasharray="5 4"/>')
    f.head(20, 28, "だれがどの領域を手伝うか")
    f.text(20, 48, "丸の中は process の番号。線の数字は、上の process の領域の"
           "うち下の process が受け持つ粒子数（上の図と同じ計算）", 12,
           fill=SUB)
    for p, q in parent.items():
        (xa, ya), (xb, yb) = pos(q), pos(p)
        f.line(xa, ya, xb, yb, "#8c8c8c", 1.4)
    for p, q in parent.items():
        (xa, ya), (xb, yb) = pos(q), pos(p)
        x, y, s = xa+(xb-xa)*0.6, ya+(yb-ya)*0.6, str(HOT_SPOT[p][3])
        w = text_width(s, 12)+6
        f.rect(x-w/2, y-8, w, 16, "#f3f3f3" if q == 5 else "#ffffff")
        f.text(x, y+4.5, s, 12, "middle")
    for p in range(16):
        x, y = pos(p)
        fill = (BLUE_L if p == 5 else
                ORANGE_L if parent.get(p) == 5 else "#ffffff")
        f.circle(x, y, 17, fill, SUB, 1.3)
        f.text(x, y+5, str(p), 13, "middle")
    f.text((x1+x2)/2, 398, "領域 5 の family: 持ち主の process 5 と、"
           "手伝う 6 つの process", 13, "middle")
    return f


@figure()
def one_process():
    f = Fig("one-process", 880, 318, "process 4 が持つもの")
    f.head(20, 28, "process 4 が受け持つ領域")
    x0, y0, cell = 20, 62, 50
    for m in range(16):
        x, y = region_xy(m, x0, y0, cell)
        f.rect(x, y, cell, cell, {4: BLUE_L, 5: ORANGE_L}.get(m, "#ffffff"),
               RULE)
        f.text(x+cell/2, y+cell/2+5, str(m), 13, "middle",
               fill=INK if m in (4, 5) else SUB)
    f.text(20, 284, "領域 4: 自分の領域", 12, fill=SUB)
    f.text(20, 303, "領域 5: 手伝う領域（持ち主は process 5）", 12, fill=SUB)
    for k, (x, name, tint, color, reg, n) in enumerate([
            (300, "primary（自分の領域）", BLUE_L, BLUE, 4, 60),
            (590, "secondary（手伝う領域）", ORANGE_L, ORANGE, 5, 40)]):
        f.head(x, 28, name)
        f.text(x, 48, f"sdid[{k}] = {reg}", 12, mono=True, fill=SUB)
        f.rect(x, 62, 270, 200, tint, "none", 6)
        f.text(x+14, 86, f"領域 {reg} の粒子 {n} 個", 13)
        dots(f, x+150, 72, 106, 24, n//10, color, 3)
        for j, (s, t) in enumerate([
                (f"領域 {reg} の場（E, B）", "領域全体の写し"),
                (f"領域 {reg} の電流・電荷", "自分が持つ粒子の分だけ")]):
            y = 108+76*j
            for a in range(5):
                f.line(x+14, y+13*a, x+14+52, y+13*a, color, 1)
                f.line(x+14+13*a, y, x+14+13*a, y+52, color, 1)
            f.text(x+82, y+22, s, 13, fit=180)
            f.text(x+82, y+42, t, 12, fill=SUB, fit=180)
    f.text(300, 284, "同じ領域の場と電流・電荷は、family のあいだで OhHelp の"
           "関数が配り、合計する。", 12, fill=SUB)
    f.text(300, 303, "手伝う領域が無いときは sdid[1] = -1 で、右側は使わない。",
           12, fill=SUB)
    return f


# --- the step ---------------------------------------------------------------

@figure()
def pic_step():
    f = Fig("pic-step", 860, 574, "PIC の 1 step と OhHelp の受け持ち")
    xa, xo, w, h, pitch = 40, 450, 370, 50, 66
    f.head(xa, 28, "アプリケーション")
    f.head(xo, 28, "OhHelp")
    f.line((xa+w+xo)/2, 14, (xa+w+xo)/2, 560, "#dddddd")
    steps = [
        (0, "粒子を動かす", None),
        (0, "行き先の領域を求め、粒子に書き、数える",
         "oh_context_map_particle_to_neighbor"),
        (1, "粒子を送る。偏っていれば分担を組み直す",
         "oh_context_transbound3"),
        (0, "電流・電荷を primary と secondary の配列に足す", None),
        (1, "family の中で合計する",
         "oh_context_reduce_field / allreduce_field"),
        (1, "隣の領域と境界の面を交換する", "oh_context_exchange_borders"),
        (0, "場を解く", None),
        (1, "新しい場の境界を交換し、family に配る",
         "oh_context_exchange_borders / bcast_field")]
    boxes = []
    for i, (lane, s, api) in enumerate(steps):
        x, y = (xo if lane else xa), 42+pitch*i
        lines = [(f"{i+1}. {s}", {})]
        if api:
            lines.append((api, dict(size=11.5, mono=True, fill=SUB)))
        f.box(x, y, w, h, lines, FAINT if lane else "#ffffff",
              "#8c8c8c" if lane else RULE, align="start", pad=12)
        boxes.append((lane, x, y))
    for (l1, x1, y1), (l2, x2, y2) in zip(boxes, boxes[1:]):
        if l1 == l2:
            f.arrow((x1+w/2, y1+h), (x2+w/2, y2))
        elif l2:
            f.arrow((x1+w, y1+h/2), (x2+w/2, y1+h/2), (x2+w/2, y2))
        else:
            f.arrow((x1, y1+h/2), (x2+w/2, y1+h/2), (x2+w/2, y2))
    ylast, yfirst = boxes[-1][2]+h/2, boxes[0][2]+h/2
    f.arrow((xo, ylast), (18, ylast), (18, yfirst), (xa, yfirst))
    f.text(28, ylast-7, "次の step へ", 12, fill=SUB)
    return f


@figure()
def modes():
    f = Fig("modes", 900, 372, "transbound が返す mode の決まり方")
    f.head(20, 28, "transbound の判定")
    f.head(420, 28, "戻り値と、そのときの状態")
    rows = [
        ("どの領域の負荷も上限以下か", None, "OH_MODE_NORMAL_PRIMARY", "0",
         "どの process も自分の領域だけを受け持つ。",
         "sdid[1] は -1、secondary の粒子は無い。", "はい"),
        ("いまの手伝い先のままで上限に収まるか",
         "前の step で手伝いが無ければ「いいえ」",
         "OH_MODE_NORMAL_SECONDARY", "1",
         "手伝い先は前の step と同じ。",
         "手伝う領域ごとに持つ配列も、そのまま使える。", "はい"),
        ("手伝い先を組み直す", None, "OH_MODE_REBALANCE_SECONDARY", "-1",
         "sdid[1] が変わる。",
         "場など、手伝う領域ごとに持つ配列を入れ替える。", None)]
    for i, (q, note, name, val, a, b, yes) in enumerate(rows):
        y = 46+100*i
        lines = [(q, {})] + ([(note, SUB12)] if note else [])
        f.box(20, y, 300, 66, lines, "#ffffff" if yes else FAINT,
              "#8c8c8c")
        f.rect(420, y, 460, 78, "#ffffff", RULE, 4)
        f.text(434, y+23, name, 13, mono=True, weight="bold")
        f.text(866, y+23, val, 13, "end", mono=True, fill=SUB)
        f.text(434, y+45, a, 12.5, fit=436)
        f.text(434, y+65, b, 12.5, fit=436)
        f.arrow((320, y+33), (420, y+33))
        if yes:
            f.text(370, y+27, yes, 12, "middle", fill=SUB)
            f.arrow((170, y+66), (170, y+100))
            f.text(180, y+87, "いいえ", 12, fill=SUB)
    f.text(20, 360, "上限 = 1 process あたりの平均の負荷 × (100 + maxfrac) / "
           "100。負荷 = 粒子数 × 領域の重み（重みの既定は 1）。", 12.5,
           fill=SUB)
    return f


@figure()
def levels():
    f = Fig("levels", 900, 356, "Level ごとの受け持ち")
    rows = [("分担を決める", 1), ("family の中で配る・合計する", 1),
            ("粒子を送り、buffer に並べ直す", 2),
            ("座標から領域を求める", 3),
            ("場の配布・合計・境界の交換", 3),
            ("粒子を格子点ごとに並べる", 4)]
    cols = [("Level 1", "oh_context_transbound1"),
            ("Level 2", "oh_context_transbound2"),
            ("Level 3", "oh_context_transbound3"),
            ("Level 4p / 4s", "oh4p_ / oh4s_transbound")]
    x0, y0, cw, rh = 226, 66, 166, 42
    for c, (name, api) in enumerate(cols):
        x = x0+c*cw
        f.text(x+cw/2, 26, name, 14, "middle", weight="bold")
        f.text(x+cw/2, 48, api, 10.5, "middle", mono=True, fill=SUB, fit=cw-6)
    for r, (name, lev) in enumerate(rows):
        y = y0+r*rh
        f.text(14, y+26, name, 13, fit=x0-16)
        for c in range(4):
            own = c+1 >= lev
            f.rect(x0+c*cw+2, y+2, cw-4, rh-4, "#e2e2e2" if own else
                   "#ffffff", "none" if own else RULE, 3)
            f.text(x0+c*cw+cw/2, y+26, "OhHelp" if own else
                   "アプリケーション", 12.5, "middle",
                   fill=INK if own else SUB)
    f.text(14, 344, "粒子を動かす、電流・電荷を足す、場を解く、の 3 つは、"
           "どの Level でもアプリケーションの仕事。", 12.5, fill=SUB)
    return f


@figure()
def context_lifecycle():
    f = Fig("context-lifecycle", 880, 500, "context を使う順番")
    rows = [
        ("oh_context_create", "communicator", ""),
        ("oh_context_configure_particles", "species の数と maxfrac",
         "ほかの設定より先"),
        ("oh_context_set_region_weights_n", "領域の重み（使うときだけ）",
         "後から変えてよい"),
        ("oh_context_set_particle_adapter", "粒子の構造体の形",
         "粒子の buffer より先"),
        ("oh_context_configure_level3", "領域の分割、境界、場の配列",
         "最初の transbound より先"),
        ("oh_context_bind_region_ids", "sdid", ""),
        ("oh_context_bind_particles", "粒子の buffer と容量", ""),
        ("oh_context_bind_particle_accounting", "nphgram, totalp, pbase",
         ""),
        ("oh_context_transbound3", "粒子を送り、分担を決める",
         "前の戻り値を渡す"),
        ("oh_context_unbind_…", "結び付けを外す", ""),
        ("oh_context_destroy", "context を消す", "MPI_Finalize より先")]
    y0, pitch = 40, 41
    f.text(180, 22, "関数", 12, fill=SUB)
    f.text(480, 22, "渡すもの・すること", 12, fill=SUB)
    f.text(700, 22, "順番の決まり", 12, fill=SUB)
    for a, b, s in ((0, 8, "準備（1 回）"), (8, 9, "毎 step"),
                    (9, 11, "終わり")):
        ya, yb = y0+a*pitch, y0+b*pitch
        f.rect(14, ya+3, 126, yb-ya-6, "#e2e2e2" if a == 8 else FAINT,
               "none", 4)
        f.text(77, (ya+yb)/2+5, s, 13, "middle")
    for i, (api, what, rule) in enumerate(rows):
        y = y0+pitch*i
        f.line(148, y+pitch, 866, y+pitch, "#e4e4e4")
        f.circle(162, y+21, 4, SUB)
        if i+1 < len(rows):
            f.line(162, y+25, 162, y+pitch+17, SUB, 1.3)
        f.text(180, y+25, api, 12.5, mono=True, fit=290)
        f.text(480, y+25, what, 12.5, fit=214)
        f.text(700, y+25, rule, 12.5, fill=SUB, fit=168)
    return f


# --- data the library and the application share ------------------------------

@figure()
def buffer_layout():
    f = Fig("buffer-layout", 900, 322, "transbound の後の粒子の buffer")
    f.head(20, 28, "transbound の後の粒子の buffer（species が 2 つのとき）")
    segs = [(150, "species 0", "totalp[0][0]", BLUE_L),
            (120, "species 1", "totalp[0][1]", BLUE_L),
            (120, "species 0", "totalp[1][0]", ORANGE_L),
            (104, "species 1", "totalp[1][1]", ORANGE_L),
            (110, "足した粒子", "注入の領域", AQUA_L),
            (246, "空き", "", "#ffffff")]
    x, y, h, edges = 24, 92, 58, []
    for w, a, b, fill in segs:
        edges.append(x)
        f.rect(x, y, w, h, fill, "#8c8c8c")
        f.text(x+w/2, y+(24 if b else 34), a, 13, "middle", fit=w-6)
        if b:
            f.text(x+w/2, y+44, b, 11, "middle", mono=b[0] == "t", fill=SUB,
                   fit=w-4)
        x += w
    edges.append(x)
    f.brace(edges[0]+2, edges[2]-2, y-6)
    f.text((edges[0]+edges[2])/2, y-20, "primary: 領域 sdid[0]", 13, "middle")
    f.brace(edges[2]+2, edges[4]-2, y-6)
    f.text((edges[2]+edges[4])/2, y-20, "secondary: 領域 sdid[1]", 13,
           "middle")
    marks = [(edges[0], "pbase[0]", "pbase(1)", "start"),
             (edges[2], "pbase[1]", "pbase(2)", "middle"),
             (edges[4], "pbase[2]", "pbase(3)", "middle"),
             (edges[6], "maxlocalp", "maxlocalp", "end")]
    for ex, c, ft, anchor in marks:
        f.arrow((ex, y+h+28), (ex, y+h+3))
        f.text(ex, y+h+45, c, 12.5, anchor, mono=True)
        f.text(ex, y+h+64, ft, 12.5, anchor, mono=True, fill=SUB)
    f.text(edges[2]+48, y+h+45, "（C）", 12)
    f.text(edges[2]+48, y+h+64, "（Fortran）", 12, fill=SUB)
    f.text(24, 262, "pbase の値は、C でも Fortran でも 0 から数えた位置。"
           "Fortran の配列では、primary が p(pbase(1)+1 : pbase(2))、", 12.5,
           fill=SUB)
    f.text(24, 282, "secondary が p(pbase(2)+1 : pbase(3)) になる。", 12.5,
           fill=SUB)
    f.text(24, 306, "足した粒子は、次の transbound で primary か secondary の"
           "並びに入る。", 12.5, fill=SUB)
    return f


@figure()
def counting():
    f = Fig("counting", 900, 330, "nphgram の数え方")
    f.head(20, 28, "process 4 の粒子の行き先")
    f.text(20, 48, "青: 領域 4 から。橙: 領域 5 から", 12, fill=SUB)
    x0, y0, cell = 20, 62, 56
    for m in range(16):
        x, y = region_xy(m, x0, y0, cell)
        f.rect(x, y, cell, cell, {4: BLUE_L, 5: ORANGE_L}.get(m, "#ffffff"),
               RULE)
        f.text(x+4, y+13, str(m), 10.5, fill=SUB)

    def c(m, dx=0, dy=0):
        x, y = region_xy(m, x0, y0, cell)
        return x+cell/2+dx, y+cell/2+dy
    f.text(*c(4, -9, 9), "52", 13, "middle")
    f.text(*c(5, 14, 11), "33", 13, "middle")
    f.arrow(c(4, 12, -6), c(5, -10, -6), color=BLUE, sw=2)
    f.text(*c(4, 14, -11), "5", 12, "middle")
    f.arrow(c(5, -10, 21), c(4, 12, 21), color=ORANGE, sw=2)
    f.text(*c(5, -9, 15), "3", 12, "middle")
    f.arrow(c(4, -10, 14), c(0, -10, -8), color=BLUE, sw=2)
    f.text(*c(0, 2, -10), "3", 12, "middle")
    f.arrow(c(5, 14, -6), c(9, 14, 14), color=ORANGE, sw=2)
    f.text(*c(9, 4, 20), "4", 12, "middle")
    tx, ty, cw, rh = 400, 118, 26, 38
    f.head(tx-116, 28, "数えた結果")
    f.text(tx-116, 48, "species s の粒子を、いまの側（primary / secondary）と"
           "行き先の領域 m で数える", 12, fill=SUB)
    f.text(tx, ty-28, "行き先の領域 m", 12, fill=SUB)
    data = [("nphgram[0][s][m]", {0: 3, 4: 52, 5: 5}, BLUE_L, "計 60"),
            ("nphgram[1][s][m]", {4: 3, 5: 33, 9: 4}, ORANGE_L, "計 40")]
    for m in range(16):
        f.text(tx+m*cw+cw/2, ty-8, str(m), 11, "middle", fill=SUB)
    for r, (name, row, tint, total) in enumerate(data):
        y = ty+r*(rh+6)
        f.text(tx-6, y+24, name, 11, "end", mono=True)
        for m in range(16):
            v = row.get(m, 0)
            f.rect(tx+m*cw, y, cw, rh, tint if v else "#ffffff", RULE)
            f.text(tx+m*cw+cw/2, y+24, str(v), 12.5, "middle",
                   fill=INK if v else "#a5a5a5")
        f.text(tx+16*cw+8, y+24, total, 12, fill=SUB)
    for i, s in enumerate([
            "C の並びは nphgram[m + N * (s + S * c)]、Fortran は "
            "nphgram(m+1, s, c)（s, c は 1 から）。",
            "N は領域の数、S は species の数、c は primary が 0、"
            "secondary が 1。",
            "transbound は終わるときに全部を 0 に戻す。次の transbound の"
            "前に、毎 step 数え直す。"]):
        f.text(tx-116, 236+22*i, s, 12.5, fill=SUB)
    f.text(tx-116, 236+22*3+6, "数字は模式的な例", 12, fill=SUB)
    return f


@figure()
def particle_adapter():
    f = Fig("particle-adapter", 910, 350, "粒子の構造体と adapter の設定")
    f.head(20, 28, "struct my_particle の 1 粒子")
    names = [("x", 8), ("y", 8), ("z", 8), ("vx", 8), ("vy", 8), ("vz", 8),
             ("region", 4), ("species", 4)]
    x0, y0, px, h = 40, 60, 14, 44
    off, at = 0, {}
    for n, b in names:
        x = x0+off*px
        used = n in ("region", "species")
        pos = n in "xyz"
        f.rect(x, y0, b*px, h, "#e2e2e2" if used else FAINT if pos else
               "#ffffff", "#8c8c8c")
        f.text(x+b*px/2, y0+27, n, 12, "middle", mono=True, fit=b*px-2)
        f.text(x+1, y0-5, str(off), 10.5, fill=SUB)
        at[n] = (x, x+b*px)
        off += b
    end = x0+off*px
    f.text(end+1, y0-5, str(off), 10.5, fill=SUB)
    yb = y0+h
    f.brace(at["x"][0]+2, at["z"][1]-2, yb+5, up=False)
    f.text(x0, yb+32, "座標（使うときだけ）", 12.5)
    f.text(x0, yb+51, "x_offset 0, y_offset 8, z_offset 16", 11.5, mono=True,
           fill=SUB)
    f.text(at["vx"][0]+168, yb+32, "速度などは設定しない", 12.5, "middle",
           fill=SUB)
    f.text(at["vx"][0]+168, yb+51, "粒子と一緒に運ばれる", 12.5, "middle",
           fill=SUB)
    f.arrow((at["region"][0]+28, yb+76), (at["region"][0]+28, yb+3))
    f.arrow((at["species"][0]+28, yb+76), (at["species"][0]+28, yb+3))
    f.text(at["region"][0]+34, yb+92, "行き先の領域", 12.5, "end")
    f.text(at["region"][0]+34, yb+110, "region_offset 48", 11.5, "end",
           mono=True, fill=SUB)
    f.text(at["species"][0]+16, yb+92, "species", 12.5)
    f.text(at["species"][0]+16, yb+110, "species_offset 52", 11.5, mono=True,
           fill=SUB, fit=140)
    y = 272
    f.head(20, y-18, "粒子の配列")
    w = 118
    for i in range(6):
        f.rect(x0+i*w, y, w, 30, "#ffffff", "#8c8c8c")
        f.text(x0+i*w+w/2, y+20, f"particles[{i}]", 11.5, "middle", mono=True)
    f.text(x0+6*w+10, y+20, "…", 14)
    f.arrow((x0, y+44), (x0+w, y+44), both=True)
    f.text(x0+w+10, y+48, "adapter.stride = sizeof(struct my_particle) = 56",
           12, mono=True, fill=SUB)
    return f


@figure()
def injection():
    f = Fig("injection", 900, 330, "粒子を足す関数と数の変化")
    f.head(20, 28, "関数を呼ぶたびの数（nphgram）の変化")
    f.text(560, 28, "行き先 領域 4", 12.5, "middle", fill=SUB)
    f.text(690, 28, "行き先 領域 5", 12.5, "middle", fill=SUB)

    def row(y, api, note, a, b, da="", db="", bad=False):
        f.text(32, y+18, api, 12, mono=api.startswith("oh_"), fit=440)
        if note:
            f.text(32, y+36, note, 12, fill=SUB, fit=440)
        for x, v, d in ((560, a, da), (690, b, db)):
            f.rect(x-32, y+3, 64, 32, "#e2e2e2" if v else "#ffffff",
                   INK if bad else RULE, 3, 2 if bad else 1)
            f.text(x, y+24, str(v), 14, "middle")
            if d:
                f.text(x+38, y+24, d, 12.5, fill=SUB)
    row(44, "oh_context_inject_particle_get(ctx, &p)",
        "p を buffer の注入の領域に写す。戻り値は写しの場所", 1, 0, "+1")
    row(92, "oh_context_remove_injected_particle(ctx, copy)",
        "数を戻し、写しに「消した」印を付ける", 0, 0, "-1")
    row(140, "copy の座標と region を領域 5 に書き換える", "", 0, 0)
    row(182, "oh_context_remap_injected_particle(ctx, copy)",
        "新しい行き先で数える", 0, 1, "", "+1")
    f.line(20, 236, 880, 236)
    f.text(20, 258, "remove を呼ばずに remap したとき", 13, weight="bold")
    row(264, "oh_context_remap_injected_particle(ctx, copy)",
        "前の数が残り、1 個の粒子が 2 個に数えられる", 1, 1, "", "+1", True)
    f.text(752, 288, "二重計上", 13)
    return f


# --- weights -----------------------------------------------------------------

@figure()
def weighted_load():
    f = Fig("weighted-load", 900, 330, "重みを付けたときの負荷")
    f.text(20, 28, "4 領域に 120 粒子ずつ。領域 2 だけ 1 粒子の計算が 3 倍"
           "かかる（重み 1, 1, 3, 1）", 13)
    scale, base, pitch, bar = 0.52, 284, 70, 24
    panels = [(70, "重みなし: 粒子数はそろう", False),
              (490, "重みあり: 粒子数 × 重みがそろう", True)]
    for x0, title, on in panels:
        f.head(x0-50, 62, title)
        for v in (0, 120, 240, 360):
            f.line(x0, base-v*scale, x0+4*pitch, base-v*scale,
                   RULE if v == 0 else "#e6e6e6")
            f.text(x0-6, base-v*scale+4, str(v), 11, "end", fill=SUB)
        for p, (pop, _, pri, sec) in enumerate(WEIGHTED):
            n = pri if on else pop
            load, extra = n*WEIGHTS[p], sec*WEIGHTS[2] if on else 0
            x = x0+p*pitch+(pitch-bar)/2
            f.rect(x, base-load*scale, bar, load*scale, BLUE)
            if extra:
                f.rect(x, base-(load+extra)*scale, bar, extra*scale-2, ORANGE)
            f.text(x+bar/2, base-(load+extra)*scale-7, str(load+extra), 12.5,
                   "middle")
            f.text(x+bar/2, base+16, f"process {p}", 11.5, "middle", fill=SUB)
            s = f"{n} + {sec}" if on and sec else str(n)
            f.text(x+bar/2, base+34, s, 11.5, "middle", fill=SUB)
        f.text(x0+4*pitch+8, base+34, "粒子数", 11.5, fill=SUB)
    f.text(20, 82, "計算の量（粒子数 × 重み）", 11.5, fill=SUB)
    f.key(600, 28, BLUE, "自分の領域")
    f.key(710, 28, ORANGE, "手伝う領域（領域 2）")
    return f


# --- SoA ---------------------------------------------------------------------

@figure()
def aos_soa():
    f = Fig("aos-soa", 900, 330, "AoS と SoA の並び")
    fields = [("x", "#ffffff"), ("vx", "#ffffff"), ("region", "#e2e2e2")]
    f.head(20, 28, "AoS: 粒子ごとに 1 つの record（既定）")
    x = 40
    for i in range(5):
        for n, fill in fields:
            w = 50 if n == "region" else 34
            f.rect(x, 48, w, 38, fill, RULE)
            f.text(x+w/2, 72, n, 11, "middle", mono=True)
            x += w
        f.rect(x-118, 48, 118, 38, "none", INK if i == 2 else "#8c8c8c", 0,
               2.4 if i == 2 else 1)
        f.text(x-59, 104, f"粒子 {i}", 12, "middle",
               fill=INK if i == 2 else SUB)
        x += 8
    f.text(20, 132, "oh_context_set_particle_adapter → "
           "oh_context_bind_particles", 12, mono=True, fill=SUB)
    f.head(20, 176, "SoA: 項目ごとに 1 本の配列（列）")
    for r, (n, fill) in enumerate(fields):
        y = 192+30*r
        f.text(96, y+19, n, 12, "end", mono=True)
        for i in range(10):
            f.rect(104+i*50, y, 50, 26, fill, RULE)
            f.text(104+i*50+25, y+18, f"[{i}]", 11, "middle", mono=True,
                   fill=SUB)
    f.rect(104+2*50, 190, 50, 90, "none", INK, 0, 2.4)
    f.text(104+2.5*50, 298, "粒子 2", 12, "middle")
    f.text(640, 208, "同じ番号の要素が 1 つの粒子。", 12.5)
    f.text(640, 230, "登録した列だけが一緒に動く。", 12.5)
    f.text(640, 252, "OhHelp は AoS の写しを作らない。", 12.5)
    f.text(20, 320, "oh_context_set_particle_storage → "
           "oh_context_configure_soa → oh_context_bind_soa_particles", 12,
           mono=True, fill=SUB)
    return f


@figure()
def compaction():
    f = Fig("compaction", 900, 372, "空いた場所の詰め方")
    w, x0 = 50, 170

    def strip(y, cells, moved=(), gone=(), fresh=()):
        for i, c in enumerate(cells):
            fill = (AQUA_L if i in fresh else "#ffffff" if i in gone else
                    "#d9d9d9" if i in moved else FAINT)
            f.rect(x0+i*w, y, w, 34, fill, RULE if i in gone else "#8c8c8c",
                   dash="4 3" if i in gone else None)
            f.text(x0+i*w+w/2, y+22, c, 13, "middle",
                   fill=SUB if i in gone else INK)
    f.text(x0-14, 66, "前", 13, "end")
    strip(44, "ABCDEFGH", gone=(1,))
    f.text(x0+8*w+16, 66, "B がほかの process へ出る。X, Y が届く", 12.5,
           fill=SUB)
    for i in range(9):
        f.text(x0+i*w+w/2, 36, str(i), 10.5, "middle", fill=SUB)
    f.head(20, 128, "並びを保つ詰め方（既定）")
    f.text(x0-14, 164, "後", 13, "end")
    strip(142, "ACDEFGHXY", moved=range(1, 7), fresh=(7, 8))
    f.text(x0+9*w+16, 158, "出た粒子より後ろを 1 つずつ", 12.5, fill=SUB)
    f.text(x0+9*w+16, 176, "ずらす。写すのは 6 個", 12.5, fill=SUB)
    f.head(20, 226, "並びを保たない詰め方")
    f.text(240, 226, "oh_context_set_stable_compaction(ctx, 0)", 12,
           mono=True, fill=SUB)
    f.text(x0-14, 262, "後", 13, "end")
    strip(240, "AHCDEFGXY", moved=(1,), fresh=(7, 8))
    f.text(x0+9*w+16, 256, "末尾の H で空きを埋める。", 12.5, fill=SUB)
    f.text(x0+9*w+16, 274, "写すのは 1 個", 12.5, fill=SUB)
    f.brace(x0+7*w+2, x0+9*w-2, 280, up=False)
    f.text(x0+8*w, 304, "届いた粒子の範囲 [start, start + count)", 12.5,
           "middle")
    f.text(x0+8*w, 324, "oh_context_get_fresh_particle_range", 12, "middle",
           mono=True, fill=SUB)
    f.text(20, 360, "1 つの領域・1 つの species の並び。濃い灰色は写した"
           "粒子、緑は届いた粒子。どちらの詰め方でも、個数と届いた粒子の範囲は"
           "同じ。", 12.5, fill=SUB)
    return f


# --- Level 3 -------------------------------------------------------------------

@figure()
def geometry():
    f = Fig("geometry", 900, 400, "領域の分割と番号")
    f.head(20, 28, "x, y の断面: pcoord = {3, 2, 1}")
    f.text(20, 48, "scoord = {{0, 23}, {0, 14}, {0, 6}}", 12, mono=True,
           fill=SUB)
    x0, y0, s = 76, 330, 17
    xs, ys = [0, 7, 15, 23], [0, 7, 14]
    for j in range(2):
        for i in range(3):
            m = i+3*j
            x, y = x0+xs[i]*s, y0-ys[j+1]*s
            f.rect(x, y, (xs[i+1]-xs[i])*s, (ys[j+1]-ys[j])*s,
                   BLUE_L if m == 1 else "#ffffff", "#8c8c8c", sw=1.3)
            cx = x+(xs[i+1]-xs[i])*s/2
            f.text(cx, y+54, f"領域 {m}", 14, "middle")
            f.text(cx, y+76, f"{xs[i+1]-xs[i]} × {ys[j+1]-ys[j]}", 12,
                   "middle", fill=SUB)
    for v in xs:
        f.line(x0+v*s, y0, x0+v*s, y0+6, SUB)
        f.text(x0+v*s, y0+20, str(v), 12, "middle", fill=SUB)
    for v in ys:
        f.line(x0-6, y0-v*s, x0, y0-v*s, SUB)
        f.text(x0-10, y0-v*s+4, str(v), 12, "end", fill=SUB)
    f.arrow((x0+150, y0+34), (x0+240, y0+34))
    f.text(x0+246, y0+38, "x", 13)
    f.arrow((24, y0-90), (24, y0-150))
    f.text(24, y0-158, "y", 13, "middle")
    f.text(20, 388, "領域の番号は x が先に進み、次に y、z。rank m の process "
           "が領域 m を持つ。", 12.5, fill=SUB)
    x = 510
    f.head(x, 28, "割り切れない軸の分け方")
    f.text(x, 50, "x は 23 格子を 3 つに分けるので 7, 8, 8。", 12.5)
    f.text(x, 70, "余りの分だけ、番号の大きい側が 1 格子広い。", 12.5)
    f.head(x, 112, "領域 1 の範囲")
    f.text(x, 134, "sdoms[1] = {{7, 15}, {0, 7}, {0, 6}}", 12.5, mono=True)
    f.text(x, 154, "下端を含み、上端を含まない（格子の数え方）", 12.5,
           fill=SUB)
    f.head(x, 196, "全体の端の扱い（bcond）")
    f.text(x, 218, "bcond = {{0, 0}, {0, 0}, {1, 1}}", 12.5, mono=True)
    f.box(x, 232, 176, 62, [("0: 周期境界", {}),
                            ("反対の端の領域が隣", SUB12)], FAINT, RULE)
    f.box(x+192, 232, 184, 62, [("1 以上: 端で終わる", {}),
                                ("出た粒子の行き先は -1", SUB12)],
          "#ffffff", RULE)
    f.text(x, 318, "この例では x, y が周期、z は両端が開いた境界。", 12.5,
           fill=SUB)
    f.text(x, 338, "1 以上の番号は、nbound - 1 まで使い分けられる。", 12.5,
           fill=SUB)
    return f


def node_strip(f, x0, y, dx, lo, hi, size, label=True, hot=(), tint=BLUE_L,
               r=7):
    """Grid points lo..hi of a region with cells 0..size-1."""
    f.rect(x0, y-17, size*dx, 34, tint)
    f.line(x0+lo*dx, y, x0+hi*dx, y, "#8c8c8c")
    for i in range(lo, hi+1):
        inside = 0 <= i < size
        f.circle(x0+i*dx, y, r, AQUA if i in hot else
                 INK if inside else "#ffffff", INK, 1.4)
        if label:
            s = ("S" if i == size else f"S+{i-size}" if i > size else
                 f"S{i-size}" if i == size-1 else str(i))
            f.text(x0+i*dx, y+33, s, 11.5, "middle", fill=SUB)


@figure()
def field_array():
    f = Fig("field-array", 900, 420, "場の配列の範囲")
    f.head(20, 28, "領域 0 と場の配列（x 軸の断面、S = 7 は領域の格子の数）")
    x0, dx, size = 250, 56, 7
    f.text(20, 84, "領域の格子点", 13)
    node_strip(f, x0, 80, dx, -1, 9, size)
    f.arrow((x0, 40), (x0, 70))
    f.text(x0+8, 50, "pfld, sfld が指す点", 12.5)
    f.text(x0+7.4*dx, 50, "いちばん広い領域は S = 8", 12, fill=SUB)

    def span(y, a, b, color, name, spec, note):
        f.rect(x0+a*dx-10, y-9, (b-a)*dx+20, 18, color, rx=3)
        f.text(20, y+5, name, 12.5, fit=205)
        f.text(x0+b*dx+22, y-1, spec, 12, mono=True)
        f.text(x0+b*dx+22, y+16, note, 12, fill=SUB)
    f.head(20, 152, "ftypes: family の中で受け渡す範囲")
    span(182, 0, 7, "#cfcfcf", "E を配る（bcast）", "{0, 1}", "点 0 から S")
    span(224, 0, 7, "#cfcfcf", "rho を合計する（reduce）", "{0, 1}",
         "点 0 から S")
    f.head(20, 272, "fsizes: 配列に要る大きさ（library が返す）")
    span(302, 0, 8, "#e6e6e6", "E", "{0, 9}", "点 0 から 8")
    span(344, -1, 8, "#e6e6e6", "rho", "{-1, 9}", "点 -1 から 8")
    f.text(20, 388, "上端は「いちばん広い領域の S + 1」で、その点を含まない。"
           "rho の点 -1 は、隣の領域から面を受け取る場所。", 12.5, fill=SUB)
    f.text(20, 409, "どの process も、どの領域を手伝ってもよいように、同じ"
           "大きさの配列を primary と secondary に 1 つずつ持つ。", 12.5,
           fill=SUB)
    return f


@figure()
def border_exchange():
    f = Fig("border-exchange", 900, 430, "境界の面の交換")
    size, dx = 5, 46
    xa, xb = 180, 560

    def pair(y, lo, hot_a, hot_b):
        node_strip(f, xa, y, dx, lo, size, size, hot=hot_a)
        node_strip(f, xb, y, dx, lo, size, size, hot=hot_b)
        f.text(xa+size*dx/2, y-26, "領域 A", 13, "middle")
        f.text(xb+size*dx/2, y-26, "領域 B（A の上側の隣）", 13, "middle")
    f.head(20, 28, "E: 隣が計算した値を、端の点 S に写す")
    f.text(420, 28, "ctypes の下向き（w = 0）= {0, 0, 1}", 12.5, fill=SUB)
    pair(86, 0, (size,), (0,))
    f.arrow((xb, 126), (xb, 142), (xa+size*dx, 142), (xa+size*dx, 125),
            color=AQUA, sw=2)
    f.text((xa+size*dx+xb)/2, 160, "B の点 0 を、A の点 S へ", 12.5, "middle")
    f.line(20, 190, 880, 190, "#dddddd")
    f.head(20, 220, "rho: 端の点 S に足した分を、隣に渡す")
    f.text(420, 220, "ctypes の上向き（w = 1）= {0, -1, 1}", 12.5, fill=SUB)
    pair(280, -1, (size,), (-1,))
    f.arrow((xa+size*dx, 320), (xa+size*dx, 338), (xb-dx, 338),
            (xb-dx, 319), color=AQUA, sw=2)
    f.text((xa+size*dx+xb-dx)/2, 356, "A の点 S を、B の点 -1 へ", 12.5,
           "middle")
    f.arrow((xb-dx+4, 270), (xb-dx/2, 254), (xb-4, 270), color=INK, sw=1.5)
    f.text(xb-dx/2+26, 378, "続けて、アプリケーションが点 -1 の値を点 0 に"
           "足す", 12.5, "middle")
    f.text(20, 402, "{from, to, size}: 送る面の位置、受け取る面の位置、面の数。"
           "下向きは送る側を 0 から、受け取る側を S から数える。", 12.5,
           fill=SUB)
    f.text(20, 421, "上向きは、送る側を S から、受け取る側を 0 から数える。",
           12.5, fill=SUB)
    return f


@figure()
def family_fields():
    f = Fig("family-fields", 900, 270, "family の中の場の受け渡し")
    panels = [("配る", "oh_context_bcast_field", "owner"),
              ("持ち主に合計する", "oh_context_reduce_field", "reduce"),
              ("全員に合計を配る", "oh_context_allreduce_field", "all")]
    for k, (name, api, kind) in enumerate(panels):
        x = 20+k*294
        f.head(x, 28, name)
        f.text(x, 48, api, 12, mono=True, fill=SUB)
        f.box(x+76, 66, 120, 50, [("持ち主", {}),
                                  ("primary の配列", dict(size=11.5))],
              BLUE_L, "#8c8c8c")
        for j in range(3):
            hx = x+j*92
            f.box(hx, 176, 86, 50, [("手伝う側", dict(size=12)),
                                    ("secondary", dict(size=11.5))],
                  ORANGE_L, "#8c8c8c", pad=4)
            a, b = (x+136+(j-1)*30, 118), (hx+43, 174)
            if kind == "owner":
                f.arrow(a, b)
            elif kind == "reduce":
                f.arrow(b, a)
            else:
                f.arrow(a, b, both=True)
    f.text(20, 254, "手伝いが無い step では、どの関数も何もしない。E, B は"
           "「配る」、電流・電荷は「合計」を使う。", 12.5, fill=SUB)
    return f


@figure()
def open_boundary():
    f = Fig("open-boundary", 900, 330, "開いた境界の端の点")
    n, dx = 5, 34
    f.text(20, 26, "x 方向の交換が運ぶ面を、z 方向（両端が開いた境界）に"
           "沿って見たところ。● は運ばれる点、○ は運ばれない点", 12.5)

    def panel(x, title, spec, last):
        f.head(x, 60, title)
        f.text(x, 80, spec, 12, mono=True, fill=SUB)
        x0, y0 = x+70, 282
        f.rect(x0-34, y0-n*dx, 68, n*dx, BLUE_L)
        for k in range(n+1):
            y = y0-k*dx
            on = k < n or last
            f.circle(x0, y, 7, INK if on else "#ffffff", INK, 1.4)
            f.text(x0-46, y+4, "S" if k == n else str(k), 12, "end",
                   fill=SUB)
            if on:
                f.arrow((x0+14, y), (x0+96, y))
        f.box(x0+104, y0-n*dx-14, 92, n*dx+28, ["隣の領域"], "#ffffff", RULE)
        f.text(x0-46, y0-n*dx-16, "z", 13, "end")
    panel(20, "境界 1 の指定が全部 0", "{{0,0,0}, {0,0,0}}", False)
    panel(330, "from と to を 1 にする", "{{0,1,0}, {1,0,0}}", True)
    for i, s in enumerate([
            "どちらも size は 0 なので、",
            "z の端から外へは何も送らない。",
            "",
            "ある軸の交換が運ぶ面の広さは、",
            "ほかの軸の from, to, size から",
            "決まる。size が 0 でも、from と",
            "to の値は効く。"]):
        if s:
            f.text(660, 104+21*i, s, 12.5)
    return f


# --- design pages (English) -----------------------------------------------------

@figure()
def architecture():
    f = Fig("architecture", 880, 430, "Layers of ohhelp2")

    def band(y, h, name):
        f.rect(20, y, 840, h, FAINT, "none", 5)
        f.text(34, y+22, name, 13, weight="bold")
    f.box(20, 14, 840, 38, ["Application: particles, fields, field solver"])
    band(76, 82, "Public API")
    f.box(170, 86, 330, 62, [("C", {"weight": "bold"}),
                             ("oh_context.h, oh_particle_adapter.h, …",
                              dict(size=11.5, mono=True, fill=SUB))])
    f.box(516, 86, 330, 62, [("Fortran", {"weight": "bold"}),
                             ("module ohhelp_v2",
                              dict(size=11.5, mono=True, fill=SUB))])
    band(182, 82, "One context")
    f.text(34, 224, "oh_context", 11.5, mono=True, fill=SUB)
    parts = ["communicators", "region weights", "adapter or schema",
             "accounting", "Level 3 geometry"]
    for i, s in enumerate(parts):
        f.box(170+i*136, 192, 130, 62, [(s, {"size": 12})])
    band(288, 82, "Implementation")
    for i, (s, src) in enumerate([
            ("schedule", "ohhelp1.c"),
            ("particle transfer", "ohhelp2.c"),
            ("geometry, fields", "ohhelp3.c"),
            ("packed grid", "ohhelp4p.c, 4s.c")]):
        f.box(170+i*170, 298, 164, 62,
              [(s, {}), (src, dict(size=11.5, mono=True, fill=SUB))])
    f.box(20, 392, 840, 30, ["MPI"])
    for y in (52, 158, 264, 370):
        f.arrow((440, y+1), (440, y+23), both=True)
    return f


@figure()
def storage_backends():
    f = Fig("storage-backends", 880, 380, "Storage backends")
    f.box(300, 14, 280, 40, ["Application particle arrays"])
    f.box(300, 84, 280, 46, [("Bound particle store", {"weight": "bold"})],
          FAINT, "#8c8c8c")
    f.arrow((440, 54), (440, 84), both=True)
    f.box(20, 76, 220, 62, [("Scheduling and mapping", {}),
                            ("indices, ranges, counts", SUB12)])
    f.arrow((240, 107), (300, 107))
    cols = [(150, "AoS backend", "fixed-stride records, particle adapter",
             "MPI datatype of one particle"),
            (450, "SoA backend", "one array per field, schema", None)]
    for x, a, b, c in cols:
        f.box(x, 176, 280, 58, [(a, {"weight": "bold"}), (b, SUB12)])
        f.arrow((440, 130), (440, 153), (x+140, 153), (x+140, 176))
    f.text(20, 210, "Storage", 13, weight="bold")
    f.text(20, 300, "Transport", 13, weight="bold")
    f.box(150, 272, 280, 52, [("MPI datatype of one particle", {})], FAINT)
    f.arrow((290, 234), (290, 272))
    f.box(450, 272, 200, 52, [("Level 2/3", {}),
                              ("packed records", SUB12)], FAINT)
    f.box(660, 272, 200, 52, [("Level 4p/4s", {}),
                              ("datatypes over columns", SUB12)], FAINT)
    f.arrow((590, 234), (590, 253), (550, 253), (550, 272))
    f.arrow((590, 234), (590, 253), (760, 253), (760, 272))
    f.box(150, 344, 710, 28, ["MPI messages"])
    for x in (290, 550, 760):
        f.arrow((x, 324), (x, 344))
    return f


@figure()
def transbound_exchange():
    f = Fig("transbound-exchange", 880, 410,
            "Processes that receive the particle counts of one process")
    cell, n = 26, 9
    sender, helped = (2, 3), (6, 5)

    def near(a, b):
        return max(abs(a[0]-b[0]), abs(a[1]-b[1])) <= 1
    for x0, title, new in ((20, "Up to v2.6.0", False),
                           (460, "Since v2.7.0", True)):
        f.head(x0, 28, title)
        for i in range(n):
            for j in range(n):
                p = (i, j)
                if p == sender:
                    fill = INK
                elif not new:
                    fill = "#d9d9d9"
                else:
                    fill = (BLUE_L if near(p, sender) else
                            ORANGE_L if near(p, helped) else "#ffffff")
                f.rect(x0+i*cell, 46+j*cell, cell-2, cell-2, fill,
                       "#d0d0d0", 2)
        x = x0+n*cell+14
        if new:
            f.rect(x0+helped[0]*cell, 46+helped[1]*cell, cell-2, cell-2,
                   "none", ORANGE, 2, 2.2)
        rows = ([("sender", INK), ("neighbors of its", BLUE_L),
                 ("neighbors of the", ORANGE_L)] if new else
                [("sender", INK), ("receives counts", "#d9d9d9")])
        for k, (s, c) in enumerate(rows):
            y = 66+44*k
            f.rect(x, y-11, 13, 13, c, "#b0b0b0", 2)
            f.text(x+20, y, s, 12.5)
            if new and k:
                f.text(x+20, y+17, ["own region", "helped region"][k-1], 12.5)
    x1, y1 = 20, 316
    f.text(x1+210, y1, "primary mode", 12.5, "middle", weight="bold")
    f.text(x1+342, y1, "secondary mode", 12.5, "middle", weight="bold")
    f.text(460+230, y1, "primary mode", 12.5, "middle", weight="bold")
    f.text(460+350, y1, "secondary mode", 12.5, "middle", weight="bold")
    for x, rows in ((20, [("counts sent to", "all", "all"),
                          ("collective calls", "3", "5")]),
                    (460, [("messages (3-D)", "≤ 26", "≤ 53"),
                           ("collective calls", "1", "1")])):
        for k, (a, b, c) in enumerate(rows):
            y = y1+26+26*k
            f.line(x, y-17, x+400, y-17, "#dddddd")
            f.text(x, y, a, 12.5)
            f.text(x+(210 if x == 20 else 230), y, b, 13, "middle")
            f.text(x+(342 if x == 20 else 350), y, c, 13, "middle")
    f.text(20, 398, "Schematic, 2-D slice. A square is a region and the "
           "process that owns it. The counts for a region go to its owner.",
           12, fill=SUB)
    return f


def main():
    check = "--check" in sys.argv[1:]
    stale, names = [], set()
    for f, args in FIGURES:
        fig = f(*args)
        path = os.path.join(HERE, fig.name + ".svg")
        names.add(fig.name + ".svg")
        new = fig.svg()
        if check:
            old = open(path, encoding="utf-8").read() if os.path.exists(
                path) else ""
            if old != new:
                stale.append(fig.name)
        else:
            with open(path, "w", encoding="utf-8") as out:
                out.write(new)
    if PROBLEMS:
        sys.exit("\n".join(PROBLEMS))
    extra = sorted(n for n in os.listdir(HERE)
                   if n.endswith(".svg") and n not in names)
    if extra:
        sys.exit("not drawn by this script: " + ", ".join(extra))
    if stale:
        sys.exit("stale, run make_figures.py: " + ", ".join(sorted(stale)))
    print(f"{len(names)} figures " + ("are up to date" if check else "written"))


if __name__ == "__main__":
    main()
