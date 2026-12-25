#!/usr/bin/env python3
"""The program of the PS2's vector unit 1: vu.py > draw.vsm. It turns a batch of vertices and draws its triangles.

Memory, in quadwords: 0 to 39 are the same for a whole draw (see constants() in gfx.c):
    0  what the picture's place is multiplied by to see if it is beyond the edges (in w -1 if no triangle has a back), and 1 what is added, times w; and in
       w which triangles are not to be seen: 1 those that run against the clock, -1 those that run with it, 0 none
    2  the texture's scale and offset      3  the GIF tag of the output, but for its count
    4-7  the matrix to the picture, by columns       8-39  eight bones, four columns each, divided by 128
A batch is at TOP: a quadword with the numbers of vertices and of triangles, then of each vertex its place, its place in
the texture, its colour and, if it has bones, two of weights; then for each triangle the addresses of its vertices, from
the batch's second quadword on. The output goes behind it. A triangle with a vertex beyond the edges is not drawn, and
none that shows its back."""
L = []
def op(up="nop", low="nop"): L.append("         %-44s%s" % (up, low))
def label(s): L.append(s + ":")
wait = lambda n: [op() for _ in range(n)]

def program(name, stride, bones):
    L.append("         .global VU_%s\nVU_%s:" % (name, name))
    op(low="xtop VI01")
    op(low="lq VF01, 0(VI00)")
    op(low="lq VF02, 1(VI00)")
    op(low="lq VF03, 2(VI00)")
    op(low="lq VF04, 4(VI00)")
    op(low="lq VF05, 5(VI00)")
    op(low="lq VF06, 6(VI00)")
    op(low="lq VF07, 7(VI00)")
    op(low="ilw.x VI02, 0(VI01)")               # vertices
    op(low="ilw.y VI03, 0(VI01)")               # triangles
    op(low="iaddiu VI04, VI01, 1")              # the vertex
    op(low="iaddiu VI15, VI00, 0x10")           # the sign of w
    label(name + "_vertex")
    op(low="lq VF08, 0(VI04)")
    if bones:
        op(low="lq VF09, 3(VI04)")
        op(low="lq VF10, 4(VI04)")
        ops, lows = [], {}
        ops += ["itof0.xyzw VF09, VF09", "itof0.xyzw VF10, VF10"]
        for b in range(8): ops.append("mul%s.xyz VF%02d, VF08, VF%02d%s" % ("xyzw"[b % 4], 24 + b, 9 + b // 4, "xyzw"[b % 4]))
        first = len(ops)
        for k in range(32):                     # a column is loaded five instructions before it is used
            b, c = k // 4, k % 4
            r = 16 + k % 8
            w = "VF%02d%s" % (24 + b, "xyz"[c]) if c < 3 else "VF%02d%s" % (9 + b // 4, "xyzw"[b % 4])
            kind = "mula" if k == 0 else "madd" if k == 31 else "madda"
            ops.append("%s%s.xyz %s, VF%02d, %s" % (kind, w[-1], "VF08" if k == 31 else "ACC", r, w))
            lows[first + k - 5] = "lq VF%02d, %d(VI00)" % (r, 8 + k)
        for i, u in enumerate(ops): op(u, lows.get(i, "nop"))
    op("mulax.xyzw ACC, VF04, VF08x")
    op("madday.xyzw ACC, VF05, VF08y")
    op("maddaz.xyzw ACC, VF06, VF08z")
    op("maddw.xyzw VF11, VF07, VF00w", "lq VF12, 1(VI04)")
    op("mulaw.xyz ACC, VF02, VF11w", "div Q, VF00w, VF11w")
    op("madd.xyz VF13, VF11, VF01", "fmand VI14, VI15")     # behind the eye? clipw takes w without its sign
    op("addaz.x ACC, VF00, VF03z")
    op("addaw.y ACC, VF00, VF03w")
    op("madd.xy VF12, VF12, VF03")
    op("clipw.xyz VF13xyz, VF11w")
    op("addw.z VF12, VF00, VF00w")              # 1, which becomes 1/w
    op(low="waitq")
    op("mulq.xyz VF14, VF11, Q")
    op("mulq.xyz VF12, VF12, Q")
    op(low="fcget VI05")
    op(low="iaddiu VI06, VI00, 0x3F")
    op("ftoi4.xyz VF14, VF14", "iand VI05, VI05, VI06")
    op(low="sq VF12, 1(VI04)")
    op(low="iaddi VI02, VI02, -1")
    op(low="ior VI05, VI05, VI14")
    op(low="sq.xyz VF14, 0(VI04)")
    op(low="isw.w VI05, 0(VI04)")
    op(low="ibne VI02, VI00, %s_vertex" % name)
    op(low="iaddiu VI04, VI04, %d" % stride)
    # the triangles: VI04 is at the first one's addresses
    op(low="iadd VI07, VI04, VI03")             # the output
    op(low="iadd VI12, VI07, VI00")
    op(low="iaddiu VI01, VI01, 1")
    op(low="lq VF15, 3(VI00)")
    op(low="iadd VI08, VI03, VI03")
    op(low="iadd VI08, VI08, VI03")             # three vertices each
    op(low="iaddiu VI08, VI08, 0x7FFF")         # and the mark of the last tag, bit 15
    op(low="iaddiu VI08, VI08, 1")
    op(low="sq VF15, 0(VI07)")
    op(low="isw.x VI08, 0(VI07)")
    op(low="iaddiu VI07, VI07, 1")
    label(name + "_triangle")
    op(low="ilw.x VI09, 0(VI04)")
    op(low="ilw.y VI10, 0(VI04)")
    op(low="ilw.z VI11, 0(VI04)")
    op(low="iadd VI09, VI09, VI01")
    op(low="iadd VI10, VI10, VI01")
    op(low="iadd VI11, VI11, VI01")
    for v, reg in enumerate(("VI09", "VI10", "VI11")):
        a = 16 + v * 3
        op(low="lq VF%02d, 1(%s)" % (a, reg)); op(low="lq VF%02d, 2(%s)" % (a + 1, reg)); op(low="lq VF%02d, 0(%s)" % (a + 2, reg))
    op("itof0.xy VF25, VF18", "ilw.w VI09, 0(VI09)")
    op("itof0.xy VF26, VF21", "ilw.w VI10, 0(VI10)")
    op("itof0.xy VF27, VF24", "ilw.w VI11, 0(VI11)")
    op(low="iaddi VI03, VI03, -1")
    op(low="iaddiu VI04, VI04, 1")
    op("sub.xy VF26, VF26, VF25", "ior VI09, VI09, VI10")
    op("sub.xy VF27, VF27, VF25", "ior VI09, VI09, VI11")
    op(low="iaddiu VI13, VI00, 0x20")          # the sign of z
    for i in range(2): op(low="sq VF%02d, %d(VI07)" % (16 + i, i))
    op("opmula.xyz ACC, VF26, VF27", "sq VF18, 2(VI07)")
    op("opmsub.xyz VF28, VF27, VF26", "sq VF19, 3(VI07)")
    for i in range(4, 7): op(low="sq VF%02d, %d(VI07)" % (16 + i, i))
    op("mulaw.z ACC, VF28, VF02w", "sq VF23, 7(VI07)")
    op("maddw.z VF28, VF02, VF01w", "sq.xyz VF24, 8(VI07)")     # 1 more if none is culled: -0 has the sign of less than nothing
    for i in range(3): op()
    op(low="fmand VI13, VI13")
    op(low="ior VI09, VI09, VI13")
    op(low="iaddiu VI09, VI09, 0x7FFF")         # bit 15: not to be drawn
    op(low="isw.w VI09, 8(VI07)")
    op(low="ibne VI03, VI00, %s_triangle" % name)
    op(low="iaddiu VI07, VI07, 9")
    op(low="xgkick VI12")
    op("nop[e]")
    op()

L += ["; Made by console/ps2/vu.py.", "         .vu", "         .align 4", "         .global VU_code, VU_end", "VU_code:"]
program("plain", 3, False)
program("bones", 5, True)
L += ["         .align 4", "VU_end:"]
print("\n".join(L))
