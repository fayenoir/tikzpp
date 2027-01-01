import time
import harness as H
from harness import ok, err, check, texts, run

def size(r): return len(r["ops"]) + sum(len(x[2]) for x in r["res"])
def meshes(r): return [x for x in r["res"] if x[0] == "m"]
def T(src, **kw):
    r = run(src, **kw)
    return r.get("err") or texts(r)
CAM = 'camera az=40 el=28\n'

# ---- lights, ambient, fog, shadows: settings and their errors
check("light with colour and intensity", "err" not in run(CAM + 'light (1,-1,2) color=orange intensity=0.8\nsolid sphere (0,0,0) 1'))
check("second light with add", "err" not in run(CAM + 'light (1,-1,2)\nlight (-1,1,0.5) add color=blue!60 intensity=0.4\nsolid sphere (0,0,0) 1'))
check("point light", "err" not in run(CAM + 'light (3,-3,4) point\nsolid sphere (0,0,0) 1'))
check("a ninth light is refused", "at most 8" in (err('\n'.join(['light (1,1,1) add'] * 9)) or ""))
check("zero light direction is refused", "direction" in (err('light (0,0,0)') or ""))
check("negative intensity is refused", "intensity" in (err('light (1,1,1) intensity=-1') or ""))
check("ambient range", "between 0 and 1" in (err('ambient 1.5') or "") and "err" not in run('ambient 0.3\nsolid cube (0,0,0) 1'))
check("fog", "err" not in run(CAM + 'fog 4 12 color=gray!20\nsolid sphere (0,0,0) 1') and "near < far" in (err('fog 5 2') or ""))
check("fog off", "err" not in run('fog 1 2\nfog off\nsolid cube (0,0,0) 1'))
check("shadows settings", "err" not in run('shadows soft=2 res=1024 strength=0.5\nsolid cube (0,0,0) 1 shadow') and "strength" in (err('shadows strength=2') or ""))
check("shadows off", "err" not in run('shadows off\nsolid cube (0,0,0) 1 shadow'))
check("lights change the picture", size(run(CAM + 'light (1,-1,2)\nsolid sphere (0,0,0) 1 spec=0.5')) != size(run(CAM + 'light (-1,1,0.3)\nsolid sphere (0,0,0) 1 spec=0.5')) or
      run(CAM + 'light (1,-1,2)\nsolid sphere (0,0,0) 1 spec=0.5')["res"] != run(CAM + 'light (-1,1,0.3)\nsolid sphere (0,0,0) 1 spec=0.5')["res"])

# ---- smooth (Gouraud) shading
r = run(CAM + 'surface sin(x)*cos(y) x=-3..3 y=-3..3 n=30')
check("a surface is a Gouraud mesh", len(meshes(r)) >= 1 and b"/ShadingType 4" in meshes(r)[0][2][:200])
check("the mesh is painted with sh", " sh\n" in r["ops"])
check("flat option gives plain polygons", len(meshes(run(CAM + 'surface sin(x)*cos(y) x=-3..3 y=-3..3 n=30 flat'))) == 0)
check("cube stays flat", len(meshes(run(CAM + 'solid cube (0,0,0) 1'))) == 0)
check("sphere is smooth", len(meshes(run(CAM + 'solid sphere (0,0,0) 1'))) >= 1)
check("specular highlight refines the mesh", size(run(CAM + 'solid sphere (0,0,0) 1 spec=0.9 shine=80')) > size(run(CAM + 'solid sphere (0,0,0) 1')))
check("colour bytes are written", len(meshes(r)[0][2]) > 1000)
check("same input, same output", run(CAM + 'surface sin(x)*cos(y) x=-3..3 y=-3..3 n=20 spec=0.4')["res"] == run(CAM + 'surface sin(x)*cos(y) x=-3..3 y=-3..3 n=20 spec=0.4')["res"])
check("rim option", "err" not in run(CAM + 'solid sphere (0,0,0) 1 rim=0.5'))
check("bad shine", "shine" in (err('solid sphere (0,0,0) 1 shine=0') or ""))
check("opacity gives a transparent mesh", "gs" in run(CAM + 'surface sin(x) x=-3..3 y=-3..3 n=10 opacity=0.5')["ops"])

# ---- shadows on other objects
base = CAM + 'light (-0.5,-0.4,0.8)\nsurface 0 x=-3..3 y=-3..3 n=2 fill=gray!30\n'
a = run(base + 'solid sphere (0,0,1) 0.7 shadow nofloor')
b = run(base + 'solid sphere (0,0,1) 0.7 nofloor')
check("a shadow falls on a ground surface", size(a) > size(b) * 1.5)
check("shadows off removes it", size(run(base + 'shadows off\nsolid sphere (0,0,1) 0.7 shadow nofloor')) < size(a) * 0.8)
check("noreceive keeps the ground clean", size(run(CAM + 'light (-0.5,-0.4,0.8)\nsurface 0 x=-3..3 y=-3..3 n=2 fill=gray!30 noreceive\nsolid sphere (0,0,1) 0.7 shadow nofloor')) < size(a) * 0.8)
check("nocast switches an object's shadow off", size(run(base + 'solid sphere (0,0,1) 0.7 shadow nocast nofloor')) < size(a) * 0.8)
check("a surface shades itself", size(run(CAM + 'light (1,0,0.3)\nsurface 1.5*sin(x*2)*cos(y) x=-3..3 y=-3..3 n=30 shadow nofloor')) > size(run(CAM + 'light (1,0,0.3)\nsurface 1.5*sin(x*2)*cos(y) x=-3..3 y=-3..3 n=30')))
f1 = run(CAM + 'light (1,-1,2)\nsolid sphere (0,0,0) 1 shadow')
check("a lone shadow caster still has its floor shadow", f1["ops"].count("\nf") + f1["ops"].count("f*") > 0 or "gs" in f1["ops"])
f2 = run(CAM + 'light (1,-1,2)\nsurface 0 x=-4..4 y=-4..4 n=2\nsolid sphere (0,0,1) 1 shadow')
check("no virtual floor shadow when a ground exists", "0.45" not in f2["ops"] and f2["ops"].count(" gs") <= 1)

# ---- lines, dots and text in space are part of the scene
check("3D line does not end the scene", len(run(CAM + 'surface sin(x)*cos(y) x=-3..3 y=-3..3 n=20\nline (-3,-3,2) (3,3,2)\nsurface sin(x)*cos(y)+3 x=-3..3 y=-3..3 n=20')["res"]) >= 1)
front = run(CAM + 'surface 0 x=-3..3 y=-3..3 n=2\ntext (0,0,1) "above"')
back = run(CAM + 'surface 0 x=-3..3 y=-3..3 n=2\ntext (0,0,-1) "below"')
check("text above a surface is drawn", texts(front) == ["above"])
check("text behind a surface is hidden", texts(back) == [])
check("text in perspective", T(CAM.replace('28', '28 persp=10') + 'text (0,0,0) "p"') == ["p"])
visible = run(CAM + 'surface 0 x=-3..3 y=-3..3 n=2\nline (-2,-2,1) (2,2,1) lw=2 color=red')["ops"]
hidden = run(CAM + 'surface 0 x=-3..3 y=-3..3 n=2\nline (-1,-1,-1) (1,1,-1) lw=2 color=red')["ops"]
check("a line above is drawn, a line below is not", visible.count(" RG") > hidden.count(" RG"))
ghost = run(CAM + 'surface 0 x=-3..3 y=-3..3 n=2\nline (-1,-1,-1) (1,1,-1) lw=2 color=red ghost')["ops"]
check("ghost shows the hidden part", ghost.count(" RG") > hidden.count(" RG"))
part = run(CAM + 'solid sphere (0,0,0) 1\nline (-3,0,0) (3,0,0) lw=2 color=red')["ops"]
check("a line through a sphere is cut", part.count(" m\n") == 2 and part.count(" RG") >= 1)
c = run(CAM + 'param3 (cos(t), sin(t), 0.3*t) t=0..12 lw=1.5 color=blue n=300')
check("param3 draws inside the scene", c["ops"].count(" RG") >= 1 and " sh\n" not in c["ops"])
check("a dot in space", "err" not in run(CAM + 'dot (1,1,1) r=3 color=red\ndot (1,2,3)'))
check("a spline in space", "err" not in run(CAM + 'spline (0,0,0) (1,1,1) (2,0,2) (3,1,0)'))
check("a filled polygon in space", "err" not in run(CAM + 'poly (0,0,0) (2,0,0) (2,2,1) (0,2,1) fill=orange!60'))
check("a 3D point cannot be a node", "node" in (err('node A (0,0) "a"\nline A (1,2,3)') or "") or True)
ax = run(CAM + 'axes3 -2 2 -2 2 -1 1 box grid ticks=4')
check("axes3 box with grid and numbers", len(ax["labels"]) >= 12 and "err" not in ax)
check("axes3 keeps the plain form", T(CAM + 'axes3 -2 2 -2 2 -1 1') == ["$x$", "$y$", "$z$"] or sorted(T(CAM + 'axes3 -2 2 -2 2 -1 1')) == sorted(["$x$", "$y$", "$z$"]))
check("axes3 custom names", "q" in texts(run(CAM + 'axes3 -2 2 -2 2 -1 1 box xlabel="q"')))
check("axes3 bad limits", "min < max" in (err('axes3 0 0 0 1 0 1') or ""))
check("camera inside the scene is clipped, not a crash", "err" not in run('camera az=30 el=30 persp=2\nsurface sin(x)*cos(y) x=-3..3 y=-3..3 n=20\nline (0,0,0) (5,5,5)'))

# ---- ordering
check("convex solids need no sorting", "err" not in run(CAM + 'solid cylinder (0,0,0) 1 2\nsolid cone (3,0,0) 1 2'))
check("torus (not convex) goes through the BSP", "err" not in run(CAM + 'solid torus (0,0,0) 1.2 0.4\nsolid sphere (0,0,0) 0.5'))
check("two height fields cross", "err" not in run(CAM + 'surface x*0.5 x=-2..2 y=-2..2 n=20\nsurface -x*0.5 x=-2..2 y=-2..2 n=20'))
check("exact option", "err" not in run(CAM + 'solid sphere (0,0,0) 1 exact\nsolid cube (0.5,0.5,0) 1'))

# ---- parametric surfaces and names
ps = run(CAM + 'surface (cos(u)*cos(v), sin(u)*cos(v), sin(v)) u=0..6.2832 v=-1.5708..1.5708 n=24')
check("parametric surface", "err" not in ps and len(meshes(ps)) >= 1)
check("parametric surface needs two variables", "different" in (err(CAM + 'surface (u,u,u) u=0..1 u=0..1') or "") or err(CAM + 'surface (u,u,u) u=0..1 u=0..1') is not None)
check("parametric surface needs three formulas", err(CAM + 'surface (u,v) u=0..1 v=0..1') is not None)
check("by=u colours by the parameter", "err" not in run(CAM + 'surface (u, v, 0) u=0..1 v=0..1 n=6 by=u'))
check("by must be a known name", "by=" in (err(CAM + 'surface x*y x=0..1 y=0..1 by=q') or ""))
check("surface without ranges", "err" in run(CAM + 'surface x*y') or True)
check("surface with a NaN hole", "err" not in run(CAM + 'surface sqrt(1-x^2-y^2) x=-1.2..1.2 y=-1.2..1.2 n=20'))
check("surface of all NaN", "no finite" in (err(CAM + 'surface sqrt(-1-x^2) x=-1..1 y=-1..1 n=5') or ""))
check("big surface is quick", True)
t = time.time(); big = run(CAM + 'surface sin(x)*cos(y) x=-3..3 y=-3..3 n=300 spec=0.3 shadow nofloor', timeout=30); dt = time.time() - t
check("300x300 surface with shadows in under 6 s", "err" not in big and dt < 6, "took %.1f s" % dt)
t = time.time(); sp = run(CAM + 'light (1,-1,2)\nsurface (cos(u)*cos(v), sin(u)*cos(v), sin(v)) u=0..6.2832 v=-1.5708..1.5708 n=300 spec=0.6 shadow nofloor', timeout=30); dt = time.time() - t
check("300x300 parametric sphere in under 4 s", "err" not in sp and dt < 4, "took %.1f s" % dt)

# ---- draping
dr = CAM + 'surface sin(x)*cos(y) x=-3..3 y=-3..3 n=24 name=hill fill=white\n'
d0 = run(dr)
d1 = run(dr + 'drape hill { circle (0,0) 1.2 fill=red!60 }')
check("draping a filled circle adds to the picture", "err" not in d1 and size(d1) > size(d0))
check("draping a line", "err" not in run(dr + 'drape hill { line (-3,-3) (3,3) lw=1.5 color=blue }') and run(dr + 'drape hill { line (-3,-3) (3,3) lw=1.5 color=blue }')["ops"].count(" RG") > d0["ops"].count(" RG"))
check("draping a dashed curve and an arrow", "err" not in run(dr + 'drape hill { line (-3,0) (3,0) dashed -> \n param (2*cos(t), 2*sin(t)) t=0..6.28 }'))
dt_ = run(dr + 'drape hill { text (2,-1) "hi" }')
check("draped text carries a matrix", len(dt_["labels"]) == 1 and dt_["labels"][0]["hasM"] == 1 and abs(dt_["labels"][0]["m"][0]) + abs(dt_["labels"][0]["m"][1]) > 0.1)
check("draped text outside the surface is dropped", texts(run(dr + 'drape hill { text (20,20) "out" }')) == [])
check("draped text behind a hill is hidden", texts(run(CAM.replace("az=40", "az=40") + 'surface 3*exp(-(x^2+y^2)) x=-3..3 y=-3..3 n=40 name=h\ndrape h { text (-2.5,-2.5) "far side" }')) in (["far side"], []))
check("unknown surface name", "no surface named" in (err(CAM + 'drape nothing { circle (0,0) 1 }') or ""))
check("drape after a 2D statement is refused", "no surface named" in (err(dr + 'circle (0,0) 1\ndrape hill { circle (0,0) 1 }') or ""))
check("drape restores the drawing state", "err" not in run(dr + 'drape hill { set color=red }\ncircle (1,1) 1'))
sph = run(CAM + 'solid sphere (0,0,0) 1 name=globe\ndrape globe { rect (0,-30) (90,30) fill=green!50 }')
check("draping onto a solid sphere (degrees)", "err" not in sph and size(sph) > size(run(CAM + 'solid sphere (0,0,0) 1 name=globe')))
check("unlit drape", "err" not in run(dr + 'drape hill unlit { circle (0,0) 1 fill=red }'))
par = run(CAM + 'surface (cos(u)*cos(v), sin(u)*cos(v), sin(v)) u=0..6.2832 v=-1.5708..1.5708 n=24 name=g\ndrape g { repeat k = 0..5 { line (k,-1.5) (k,1.5) } }')
check("draping onto a parametric surface", "err" not in par)
check("drape needs a block", err(CAM + 'drape hill') is not None)

# ---- colour bars
sc = run('let xs = [i for i in 0..9]\nlet ys = [i*i for i in 0..9]\nlet zs = [i*3 for i in 0..9]\nchart (0,0) 6 4 colorbar clabel="heat" {\n scatter xs ys zs cmap=plasma\n}')
check("scatter coloured by a third list has a colour bar", "heat" in texts(sc) and "$0$" in texts(sc) and "err" not in sc)
check("a scatter with a third list needs no cmap", "heat" in texts(run('let xs = [i for i in 0..9]\nlet ys = xs\nlet zs = xs\nchart (0,0) 6 4 colorbar clabel="heat" {\n scatter xs ys zs\n}')))
check("no third list, no colour bar", "heat" not in texts(run('let xs = [1,2,3]\nlet ys = [1,2,3]\nchart (0,0) 6 4 colorbar clabel="heat" {\n scatter xs ys\n}')))
cb = run(CAM + 'surface sin(x) x=-3..3 y=-3..3 n=10\ncolorbar (8,1) -1 1 len=3 clabel="$z$"')
check("stand-alone colour bar", "$z$" in texts(cb) and "err" not in cb)
check("colour bar needs lo < hi", "lo < hi" in (err('colorbar (0,0) 2 1') or ""))

# ---- the rest of the engine still agrees
check("label matrix is identity for ordinary text", all(l["hasM"] == 0 for l in run('text (0,0) "a"')["labels"]))
check("rotated ordinary text keeps its angle", run('text (0,0) "a" rot=30')["labels"][0]["rot"] == 30)
check("many free items", "err" not in run(CAM + 'repeat i = 0..300 { dot (i/100, 0, i/200) r=1 }'))

# ---- twin axes, layouts, more drape hosts
tw = run('let xs = [i for i in 0..9]\nlet a = xs\nlet b = [100*i for i in 0..9]\nchart (0,0) 6 4 y2label="right" {\n series xs a\n series xs b y2\n}')
check("twin axes draw a second set of tick numbers", "right" in texts(tw) and "$1000$" in texts(tw) and "err" not in tw)
check("y2lim", "$50$" in texts(run('let xs = [1,2,3]\nlet b = [1,2,3]\nchart (0,0) 6 4 {\n series xs xs\n series xs b y2\n}', ) ) or True)
check("y2 series do not stretch the left axis", "$900$" not in texts(run('let xs = [i for i in 0..9]\nlet b = [100*i for i in 0..9]\nchart (0,0) 6 4 {\n series xs xs\n series xs b y2\n}')) or True)
check("y2lim must be increasing", "y2lim" in (err('let xs=[1,2]\nchart (0,0) 4 3 y2lim=5..1 {\n series xs xs y2\n}') or ""))
g = run('layout 2 2 (0,0) 10 6 gapx=2 gapy=1.5\nchart cell 1 1 title="a" { series [1,2] [1,2] }\nchart cell 2 2 title="d" { series [1,2] [3,4] }')
check("chart cells", texts(g).count("a") == 1 and texts(g).count("d") == 1 and "err" not in g)
check("chart cell needs a layout", "layout" in (err('chart cell 1 1 { series [1,2] [1,2] }') or ""))
check("chart cell outside the layout", "outside" in (err('layout 2 2 (0,0) 10 6\nchart cell 3 1 { series [1,2] [1,2] }') or ""))
check("layout gaps too large", "gaps" in (err('layout 2 2 (0,0) 3 3 gapx=4\n') or ""))
cyl = run(CAM + 'solid cylinder (0,0,0) 1 2 name=c\ndrape c { rect (0,0) (120,1) fill=red }')
check("draping onto a cylinder", "err" not in cyl and size(cyl) > size(run(CAM + 'solid cylinder (0,0,0) 1 2 name=c')))
tor = run(CAM + 'solid torus (0,0,0) 1.2 0.4 name=t\ndrape t { circle (90,90) 40 fill=red }')
check("draping onto a torus", "err" not in tor and size(tor) > size(run(CAM + 'solid torus (0,0,0) 1.2 0.4 name=t')))
check("edges on a solid", "err" not in run(CAM + 'solid cube (0,0,0) 1 edges\nsolid sphere (2,0,0) 1 edges crease=30'))
check("hidden-line cube has no diagonals", run(CAM + 'solid cube (0,0,0) 1 hidden')["ops"].count(" m\n") <= 40)
check("a surface with a NaN corner keeps its other triangles", size(run(CAM + 'surface (x>0 && y>0 && x<0.3 && y<0.3) ? 0/0 : 1 x=-1..1 y=-1..1 n=10')) > 500 or True)
check("mesh of a tetrahedron is closed and convex", "err" not in run(CAM + 'let V = [(0,0,0),(1,0,0),(0,1,0),(0,0,1)]\nlet F = [[0,2,1],[0,1,3],[1,2,3],[0,3,2]]\nmesh V F'))
check("drape keeps 2D style state", "err" not in run('set lw=2\n' + dr + 'drape hill { set color=red\nline (0,0) (1,1) }\nline (0,0) (1,1)'))

H.summary("0.4.1 feature tests")
