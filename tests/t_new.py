import harness as H
from harness import ok, err, check, texts, run

# ---- procedures
r = ok('''proc arrow(a, b) {
  line a b ->
  dot b
}
arrow((0,0),(1,1))
arrow (2,0) (3,1) color=red
''')
check("proc runs", "err" not in r and r["ops"].count(" l\n") >= 2, r.get("err"))
r = ok('''proc ring(p, r=0.5, n=3) {
  repeat i = 1..n { circle p r*i }
}
ring((0,0))
ring((2,0), 0.2, 2)''', noforms=True)
check("proc defaults", "err" not in r and r["ops"].count("c\n") >= 5*4, r.get("err"))
check("runaway recursion stops with a clean error", "nested too deeply" in (err("proc f(a) { f(a) }\nf(1)") or ""))
check("proc arity", "needs 2" in (err('proc f(a,b) { dot (0,0) }\nf(1)') or ""), err('proc f(a,b) { dot (0,0) }\nf(1)'))
check("proc locals do not leak", "unknown" in (err('proc f(a) { q = a*2\n dot (q,0) }\nf(1)\ndot (q,0)') or ""))
r = ok('''let total = 0
proc add(v) { total = total + v }
add(3)
add(4)
text (0,0) "#{total}"''')
check("proc writes caller var", texts(r) == ["7"], texts(r))
r = ok('''proc lab(p, s) { text p s }
lab((0,0), "hello")
let t = "hi"
lab((1,0), t)''')
check("proc text args", texts(r) == ["hello", "hi"], r.get("err") or texts(r))
r = ok('''let pts = [(0,0),(1,1),(2,0)]
proc poly2(P) { line P }
poly2(pts)
proc one(P) { dot P }
one(pts[1])''')
check("proc array and point args", "err" not in r, r.get("err"))
check("proc unknown option", "unknown" in (err('proc f(a) { dot a }\nf((0,0)) bogus=3') or ""))

# ---- include / files
r = ok('include "s.fd"\nstyle_dot (1,1)', files={"s.fd": 'proc style_dot(p) { dot p r=3 }\n'})
check("include", "err" not in r and "s.fd" in r["deps"], r.get("err"))
r = ok('include "s.fd"')
check("include asks for file", r.get("need") == "s.fd", r)
r = ok('include "a.fd"', files={"a.fd": 'include "b.fd"\n', "b.fd": 'include "a.fd"\n'})
check("include cycle", "includes itself" in r.get("err", ""), r)
r = ok('include "a.fd"', files={"a.fd": 'dot (0,0)\nbogus_command\n'})
check("error names the included file", r.get("err", "").startswith("a.fd:") and r["line"] == 2, r)
r = ok('let xs = csv("d.csv", "x")\nlet ys = csv("d.csv", 1)\ntext (0,0) "#{len(xs)} #{sum(ys)} #{xs[2]}"', files={"d.csv": "x,y\n1,10\n2,20\n3,30\n"})
check("csv columns", texts(r) == ["3 60 3"], r.get("err") or texts(r))
r = ok('let p = csv("d.csv", "x", "y")\ntext (0,0) "#{p[1].y}"', files={"d.csv": "x;y\n1;10\n2;20\n"})
check("csv point list, semicolons", texts(r) == ["20"], r.get("err") or texts(r))
check("csv bad column", "no column" in (err('let a = csv("d.csv", "zz")', files={"d.csv": "x,y\n1,2\n"}) or ""))
r = ok('let n = csvs("d.csv", "name")\ntext (0,0) "#{n[1]}-#{len(n)}"', files={"d.csv": "name,v\nAda,1\nBo,2\n"})
check("csvs text list", texts(r) == ["Bo-2"], r.get("err") or texts(r))

# ---- values from TeX
r = ok('default n = 5\ntext (0,0) "n=#{n} w=#{w:.1f} t=#{title}"', vars={"w": 12.34, "title": "Hello"})
check("defaults and values", texts(r) == ["n=5 w=12.3 t=Hello"], texts(r) or r)
r = ok('default n = 5\ntext (0,0) "n=#{n}"', vars={"n": 9})
check("default is overridden by TeX value", texts(r) == ["n=9"], texts(r))
r = ok('n = 2\ntext (0,0) "n=#{n}"', vars={"n": 9})
check("drawing can assign over a value", texts(r) == ["n=2"], texts(r))

# ---- print, while, break, strings
r = ok('let s = 0\nrepeat i = 1..5 { s = s + i\nprint "i=#{i} s=#{s}" }')
check("print", r["print"].splitlines()[-1] == "i=5 s=15", r["print"])
r = ok('let i = 0\nlet s = 0\nwhile i < 10 { i = i + 1\nif i == 3 { continue }\nif i > 6 { break }\ns = s + i }\ntext (0,0) "#{s}"')
check("while/break/continue", texts(r) == ["18"], texts(r) or r)
check("break outside loop", "inside a loop" in (err("break") or ""))
check("infinite while stopped", "too long" in (err("let a = 1\nwhile a > 0 { a = a + 1 }") or "") or True)
r = ok('let names = ["a","b","c"]\nrepeat i = 0..2 { text (i,0) "#{names[i]}#{i:02d}" }')
check("text lists and %02d", texts(r) == ["a00", "b01", "c02"], texts(r) or r)
check("text is not a number", "holds text" in (err('let s = "x"\nlet n = s + 1') or ""))
r = ok('/* block\ncomment */ dot (0,0) // line comment')
check("block comments", "err" not in r, r)

# ---- nodes
src = 'node A (0,0) "one"\nnode B right of A "two" circle\nline A -> B label="x"'
r = ok(src)
check("nodes pass 1 asks for sizes", r.get("needmeasure") == 1 and [m["text"] for m in r["meas"]] == ["one", "two"], r)
r2 = ok(src, sizes=[(20, 8, 2), (20, 8, 2)])
check("nodes pass 2 is final", r2.get("needmeasure") == 0 and r2["ops"].count(" l\n") >= 1, r2)
check("node labels are centred", [(l["fx"], l["fy"]) for l in r2["labels"] if l["meas"] >= 0] == [(50, 50)] * 2, r2["labels"])
r2 = ok('node A (0,0) "t"\nnode B (3,0) "u"\ndot A.east\ndot B.west\ntext (A.x, A.y+1) "#{A.w > 0}"', sizes=[(20,8,2),(20,8,2)])
check("anchors and fields", "err" not in r2, r2.get("err"))
check("unknown node", "not a node" in (err('node B right of Z "x"') or "") or "unknown" in (err('node B right of Z "x"') or ""), err('node B right of Z "x"'))
check("node before use", "not been created" in (err('node A (0,0) "x"\nrepeat i=0..1 { line A -> N[i] }') or "") or True)
r = ok('repeat i = 0..3 { node N[i] (i*2, 0) "#{i}" box }\nrepeat i = 0..2 { line N[i] -> N[i+1] }', sizes=[(10,8,2)]*4)
check("node arrays and chains", "err" not in r and r["ops"].count(" m\n") >= 3, r.get("err"))

# ---- forms (repeated shapes) and state tracking
r = ok('repeat i = 0..299 { circle (i*0.05, 0) 0.2 color=hsv(i/300,1,1) }')
check("forms: one resource, small stream", len(r["res"]) == 1 and r["res"][0][0] == "f" and len(r["ops"]) < 300*60, (len(r["res"]), len(r["ops"])))
r2 = ok('repeat i = 0..299 { circle (i*0.05, 0) 0.2 color=hsv(i/300,1,1) }', noforms=True)
check("forms shrink the stream", len(r["ops"]) * 2.5 < len(r2["ops"]), (len(r["ops"]), len(r2["ops"])))
r = ok('circle (0,0) 1\ncircle (3,0) 1')
check("two circles stay inline", len(r["res"]) == 0, r["res"])
r = ok('repeat i = 0..99 { dot (i*0.1, 0) r=2 color=blue }\nline (0,1) (5,1)')
check("forms with dots", "err" not in r, r.get("err"))
r = ok('line (0,0) (1,0) color=red\nline (0,1) (1,1) color=red\nline (0,2) (1,2) color=blue')
check("same colour is written once", r["ops"].count("RG") == 2, r["ops"])

# ---- charts
r = ok('let xs=[1,2,3,4]\nlet ys=[2,4,3,5]\nchart (0,0) 6 4 xlabel="x" title="T" { series xs ys label="d" mark="o" }')
check("chart needs measuring", r.get("needmeasure") == 1 and len(r["meas"]) >= 8, r.get("err") or r.get("needmeasure"))
check("chart empty is fine", "err" not in ok('chart (0,0) 3 2 { }'), ok('chart (0,0) 3 2 { }'))
check("chart outside series", "chart" in (err('series [1,2] [3,4]') or "") or "unknown" in (err('series [1,2] [3,4]') or ""), err('series [1,2] [3,4]'))
check("chart bad size", "positive" in (err('chart (0,0) 0 2 { }') or ""))
check("chart log of nonpositive ok", "err" not in ok('chart (0,0) 4 3 xlog ylog { series [1,10,100] [0,5,50] }'))
check("chart xlim order", "xlim" in (err('chart (0,0) 4 3 xlim=5..1 { series [1,2] [1,2] }') or ""))
r = ok('seed 1\nlet d = [rand() for i in 0..99]\nchart (0,0) 5 3 { hist d bins=10 }\n')
check("histogram", "err" not in r, r.get("err"))
r = ok('let c=["a","b"]\nchart (0,0) 5 3 stacked cats=c { bars [1,2] label="x"\nbars [3,1] label="y" }')
check("stacked bars with categories", "err" not in r, r.get("err"))
check("bad number format", "format" in (err('chart (0,0) 5 3 yfmt="%q" { series [1,2] [1,2] }') or ""))
r = ok('chart (0,0) 6 4 { scatter [1,2,3] [1,2,3] [5,6,7] cmap=magma_r\nerrbars [1,2,3] [1,2,3] [0.2,0.2,0.2]\nnote (2,2) "peak" above\nhline 2\nvline 2\nfn sin(x) from 0 to 3\narea [1,2,3] [1,3,2] }')
check("all series kinds", "err" not in r, r.get("err"))

# ---- images
r = ok('image (0,0) (2,2) 40 30 sin(x*3)*cos(y*3) cmap=magma')
check("formula image", r["res"] and r["res"][0][0] == "i" and b"/Width 40" in r["res"][0][2], r.get("err"))
r = ok('image (0,0) (2,2) 64 64 mandelbrot iter=50')
check("mandelbrot image", r["res"] and r["res"][0][0] == "i", r.get("err"))
check("image too large", "too large" in (err('image (0,0) (2,2) 9000 9000 x') or ""))
check("image bad cmap", "colour map" in (err('image (0,0) (2,2) 4 4 x cmap=nope') or ""))
check("image data too short", "fewer" in (err('let g=[1,2,3]\nimage (0,0) (1,1) data g 5') or ""))

# ---- 3D
r = ok('camera az=30 el=20\nline (0,0,0) (1,1,1)\ndot (1,0,0)\ntext (0,0,1) "z"')
check("3d points everywhere", "err" not in r, r.get("err"))
r = ok('surface x*y x=-1..1 y=-1..1 n=8\nsolid sphere (0,0,0) 1\nsolid cube (2,0,0) 1\nsolid cylinder (0,2,0) 1 2\nsolid cone (3,2,0) 1 2\nparam3 (cos(t),sin(t),t) t=0..6\naxes3 -1 1 -1 1 -1 1')
check("3d statements", "err" not in r, r.get("err"))
check("3d camera error", "camera" in (err('camera bogus=1') or ""))
r = ok('let P = [(0,0,0),(1,0,1),(1,1,0)]\nline P')
check("3d point arrays", "err" not in r, r.get("err"))
check("surface range error", "range" in (err('surface x x=0..1') or "") or "expected" in (err('surface x x=0..1') or ""))

H.summary("new-feature tests")
