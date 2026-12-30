import harness as H
from harness import ok, err, check, texts, run

def T(src, **kw):
    r = run(src, **kw)
    return r.get("err") or texts(r)

# ---- procedures: recursion, return values, frames
check("factorial", T('proc fact(n) {\n if n <= 1 { return 1 }\n return n * fact(n-1)\n}\ntext (0,0) "#{fact(10):.0f}"') == ["3628800"])
check("fibonacci (two recursive calls)", T('proc fib(n) {\n if n < 2 { return n }\n return fib(n-1) + fib(n-2)\n}\ntext (0,0) "#{fib(15)}"') == ["610"])
check("ackermann (nested recursive call as argument)", T('proc ack(m, n) {\n if m == 0 { return n + 1 }\n if n == 0 { return ack(m-1, 1) }\n return ack(m-1, ack(m, n-1))\n}\ntext (0,0) "#{ack(2,3)}"') == ["9"])
check("arguments see the caller's values", T('proc f(a, b) {\n if a == 0 { return b }\n return f(a-1, a)\n}\ntext (0,0) "#{f(3, 100)}"') == ["1"])
check("recursion 15000 deep", T('proc down(n) { if n == 0 { return 0 }\n return 1 + down(n-1) }\ntext (0,0) "#{down(15000)}"') == ["15000"])
check("runaway recursion is a clean error", "nested too deeply" in (err('proc f(a) { f(a) }\nf(1)') or ""))
check("recursive drawing proc (tree)", "err" not in ok('let cnt = 0\nproc tree(x, y, a, len, d) {\n if d == 0 { return 0 }\n let x2 = x + len*cos(a)\n let y2 = y + len*sin(a)\n line (x,y) (x2,y2)\n cnt = cnt + 1\n tree(x2, y2, a+0.4, len*0.7, d-1)\n tree(x2, y2, a-0.4, len*0.7, d-1)\n return 0\n}\ntree(0,0,1.57,2,8)\ntext (0,0) "#{cnt}"'))
check("tree draws 255 branches", T('let cnt = 0\nproc tree(x, y, a, len, d) {\n if d == 0 { return 0 }\n cnt = cnt + 1\n tree(x, y, a+0.4, len*0.7, d-1)\n tree(x, y, a-0.4, len*0.7, d-1)\n return 0\n}\ntree(0,0,1,2,8)\ntext (0,0) "#{cnt}"') == ["255"])
check("list parameter of a value proc", T('proc total(v) {\n let s = 0\n repeat i = 0..len(v)-1 { s = s + v[i] }\n return s\n}\nlet w = [1,2,3,4]\ntext (0,0) "#{total(w)}"') == ["10"])
check("proc without return in an expression", "does not return a value" in (err('proc g(a) { let q = a }\nlet z = g(1)') or ""))
check("return outside a proc", "inside a proc" in (err('return 1') or ""))
check("break inside a proc needs its own loop", err('proc f() { break }\nrepeat i = 1..3 { f() }') is not None)
check("ternary", T('text (0,0) "#{3 > 2 ? 10 : 20} #{1 > 2 ? 10 : 20}"') == ["10 20"])
check("ternary is lazy (no division by zero)", T('let x = 0\ntext (0,0) "#{x == 0 ? 7 : 1 / x}"') == ["7"])

# ---- matrices, 2D arrays, comprehensions
check("matrix literal and element", T('let M = [[1,2],[3,4]]\ntext (0,0) "#{M[1][0]} #{rows(M)}x#{cols(M)}"') == ["3 2x2"])
check("det, trace, transpose, matmul", T('let M = [[1,2],[3,4]]\nlet T = transpose(M)\nlet P = matmul(M, T)\ntext (0,0) "#{det(M)} #{trace(M)} #{T[0][1]} #{P[0][0]} #{P[1][1]}"') == ["-2 5 3 5 25"])
check("inverse and solve", T('let A = [[2,1],[1,3]]\nlet I = inverse(A)\nlet b = [3,5]\nlet x = solve(A, b)\ntext (0,0) "#{I[0][0]:.2f} #{x[0]:.2f} #{x[1]:.2f}"') == ["0.60 0.80 1.40"])
check("singular matrix error", "singular" in (err('let A = [[1,2],[2,4]]\nlet B = inverse(A)') or ""))
check("matmul shape error", "cannot multiply" in (err('let A = [[1,2,3]]\nlet B = matmul(A, A)') or ""))
check("ragged rows error", "same length" in (err('let M = [[1,2],[3]]') or ""))
check("zeros ones identity", T('let Z = zeros(2,3)\nlet O = ones(2,2)\nlet I = identity(3)\ntext (0,0) "#{cols(Z)} #{sum(O)} #{I[2][2]} #{trace(I)}"') == ["3 4 1 3"])
check("matrix element assignment", T('let M = [[1,2],[3,4]]\nM[0][1] = 9\nM[1][1] += 1\ntext (0,0) "#{M[0][1]} #{M[1][1]}"') == ["9 5"])
check("matrix index out of range", "out of range" in (err('let M = [[1,2],[3,4]]\nlet q = M[2][0]') or ""))
check("matrix needs two indices", "is a matrix" in (err('let M = [[1,2],[3,4]]\nlet q = M[1]') or ""))
check("nested comprehension, flat", T('let a = [i*10+j for i in 0..2 for j in 0..1]\ntext (0,0) "#{len(a)} #{a[0]} #{a[5]}"') == ["6 0 21"])
check("nested comprehension with filter", T('let F = [i+j for i in 0..3 for j in 0..3 if i != j]\ntext (0,0) "#{len(F)}"') == ["12"])
check("2D comprehension", T('let G = [[i*j for j in 0..3] for i in 0..2]\ntext (0,0) "#{rows(G)}x#{cols(G)} #{G[2][3]}"') == ["3x4 6"])
check("list element assign, push, append by index", T('let a = [1,2]\npush a 7\na[0] = 5\na[3] = 9\na[1] += 10\ntext (0,0) "#{len(a)} #{a[0]} #{a[1]} #{a[2]} #{a[3]}"') == ["4 5 12 7 9"])
check("point list assign", T('let P = [(0,0)]\npush P (1,2)\nP[0].x = 4\ntext (0,0) "#{len(P)} #{P[0].x} #{P[1].y}"') == ["2 4 2"])
check("statistics", T('let u = [3,1,2]\ntext (0,0) "#{median(u)} #{dot(u,u)} #{norm(u):.3f} #{prod(u)}"') == ["2 14 3.742 6"])
check("sort reverse cumsum diff concat", T('let a = [3,1,2]\nlet s = sort(a)\nlet c = cumsum(s)\nlet d = diff(c)\nlet r = reverse(s)\nlet k = concat(s, r)\ntext (0,0) "#{s[0]} #{c[2]} #{d[1]} #{r[0]} #{len(k)}"') == ["1 6 3 3 6"])
check("batched comprehension equals the scalar one", T('let a = [sin(x)*x+x^2 for x in 0..199]\nlet b = [sin(i)*i+i^2 for i in 0..199 if i >= 0]\nlet s = 0\nrepeat k = 0..199 { s = s + abs(a[k] - b[k]) }\ntext (0,0) "#{s}"') == ["0"])

# ---- plots
def chart(body, head="chart (0,0) 6 4"): return run(head + " {\n" + body + "\n}")
r = chart("implicit x^2+y^2 = 1 xlim=-2..2 ylim=-2..2")
check("implicit circle", "err" not in r and r["ops"].count(" l\n") + r["ops"].count(" l ") > 20, r.get("err"))
check("implicit needs a region", "needs the region" in (chart("implicit x^2+y^2 = 1").get("err") or ""))
check("implicit uses the chart limits", "err" not in chart("implicit x^2+y^2 = 1", "chart (0,0) 6 4 xlim=-2..2 ylim=-2..2"))
r = chart("contour sin(x)*cos(y) xlim=-3..3 ylim=-3..3 levels=6 cmap=viridis", "chart (0,0) 6 4 colorbar")
check("contour with colour bar", "err" not in r and any(x[0] == "i" for x in r["res"]), r.get("err"))
check("contour at explicit levels", "err" not in run('let lv = [-0.5,0,0.5]\nchart (0,0) 6 4 {\n contour x*y at lv xlim=-2..2 ylim=-2..2\n}'))
check("slope field", "err" not in chart("slope x - y n=10", "chart (0,0) 6 4 xlim=-3..3 ylim=-3..3"))
check("vector field", "err" not in chart("quiver (-y, x) n=8", "chart (0,0) 6 4 xlim=-2..2 ylim=-2..2"))
check("ode (RK4)", "err" not in chart("ode y*(1-y) from 0 to 10 y0=0.1 label=\"y\""))
check("ode system", "err" not in chart("ode2 (y, -x) from 0 to 6.28 at (1, 0)"))
check("ode needs from/to", "expected 'from'" in (chart("ode y").get("err") or ""))
check("between formulas", "err" not in chart("between sin(x) cos(x) from 0 to 6"))
check("between lists", "err" not in run('let xs = linspace(0,6,20)\nlet lo = [x-1 for x in xs]\nlet hi = [x+1 for x in xs]\nchart (0,0) 6 4 { between xs lo hi }'))
check("box plot", "err" not in run('let names = ["a","b"]\nlet p = [1,2,3,4,50]\nlet q = [2,3,4]\nchart (0,0) 5 4 cats=names { box p q }'))
check("heatmap from a matrix", "err" not in run('let M = [[i*j for j in 0..4] for i in 0..3]\nchart (0,0) 5 4 colorbar { heatmap M cmap=magma }'))
check("heatmap from a formula", "err" not in chart("heatmap sin(x)*cos(y) xlim=-3..3 ylim=-3..3 n=60", "chart (0,0) 5 4 colorbar"))
check("pie chart (library)", texts(run('let v=[30,20,50]\nlet nm=["a","b","c"]\npie (4,4) 2 v nm')) == ["a (30%)", "b (20%)", "c (50%)"])
def _ops(src):
    o = run(src)["ops"]
    return o.decode() if isinstance(o, bytes) else o
_pie = 'let v=[30,20,50]\nlet n=["a","b","c"]\nsize 8 8\n'
check("pie donut (positional) draws a hole", _ops(_pie + "pie (4,4) 2 v n 0.5").count("1 1 1 rg") == 1 and _ops(_pie + "pie (4,4) 2 v n").count("1 1 1 rg") == 0)
check("unknown options are errors, not ignored (donut=, y2)", all("unknown option" in (err(_pie + c) or "") for c in ("pie (4,4) 2 v n donut=0.5", 'chart (0,0) 4 3 { between sin(x) cos(x) from 0 to 3 y2 }')))
check("polar grid (library)", "err" not in run('size 8 8\npolargrid (4,4) 3 2'))

# ---- diagrams
r = run('graph layout=layered { A -> B -> C\n A -> C : "skip"\n C -> C }')
check("graph with edge label and self-loop", "err" not in r and {"A", "B", "C", "skip"} <= set(texts(r)), r.get("err"))
check("graph cycle", "err" not in run('graph { A -> B -> C -> A }'))
check("graph force layout", "err" not in run('graph layout=force { a -- b -- c -- a\n c -> d }'))
check("graph circle layout", "err" not in run('graph layout=circle { a -> b -> c -> a }'))
check("graph directions", all("err" not in run(f'graph dir={d} {{ a -> b -> c }}') for d in ("down", "up", "left", "right")))
check("graph node labels", "Start here" in texts(run('graph { node S "Start here"\n S -> T }')))
check("graph bad layout", "layout" in (err('graph layout=zigzag { a -> b }') or ""))
check("graph missing brace", "'}'" in (err('graph { a -> b') or ""))
check("arrowhead styles", all("err" not in run(f'line (0,0) (3,0) -> {h}') for h in ("latex", "stealth", "openhead", "diamondhead", "dothead", "barhead")))

# ---- media
r = run('picture "photo.png" (2,2) 3 alt="a photo"')
check("picture label", "err" not in r and r["labels"][0]["text"].startswith("\x01P") and r["labels"][0]["text"].endswith("photo.png"), r.get("err"))
check("picture needs a width", "width" in (err('picture "x.png" (1,1)') or ""))
r = run('alt "A chart of things"\ncircle (1,1) 1')
check("alt text", "err" not in r and any(l["text"] == "\x01AA chart of things" for l in r["labels"]), r.get("err"))
r = run('circle (0,0) 1\nstep 2 { rect (2,0) (3,1) }\nstep 3..4 { dot (5,5) }', vars={"slide": 1})
check("step hidden on overlay 1", "err" not in r and r["ops"].count(" re") == 0 and r["ops"].count(" l") <= 12, r.get("err"))
r2 = run('circle (0,0) 1\nstep 2 { rect (2,0) (3,1) }', vars={"slide": 2})
check("step visible on overlay 2", len(r2["ops"]) > len(run('circle (0,0) 1', vars={"slide": 2})["ops"]))
check("steps all visible without Beamer", len(run('circle (0,0) 1\nstep 5 { rect (2,0) (3,1) }')["ops"]) > len(run('circle (0,0) 1')["ops"]))

# ---- 3D
check("solids intersect (BSP)", "err" not in run('camera az=40 el=28\nsolid sphere (0,0,0) 1\nsolid cube (0.7,0.5,0.1) 1.4'))
check("hidden-line wireframe", "err" not in run('solid cube (0,0,0) 1 hidden'))
check("shadow", "err" not in run('light (1,-1,2)\nsolid sphere (0,0,0) 1 shadow ground=-1'))
check("torus", "err" not in run('solid torus (0,0,0) 1 0.3'))
check("surface from a matrix", "err" not in run('let H = [[i*j for j in 0..4] for i in 0..4]\nsurface H cmap=magma'))
check("mesh", "err" not in run('let V = [(0,0,0),(1,0,0),(0,1,0),(0,0,1)]\nlet F = [[0,2,1],[0,1,3],[1,2,3],[0,3,2]]\nmesh V F'))
check("mesh bad vertex", "vertex" in (err('let V = [(0,0,0),(1,0,0),(0,1,0)]\nlet F = [[0,1,7]]\nmesh V F') or ""))
check("light with or without brackets", all("err" not in run(f'light {a}\nsolid cube (0,0,0) 1') for a in ("(1,-1,2)", "1 -1 2")))
a = run('camera az=40 el=28\nsolid sphere (0,0,0) 1\nsolid cube (0.7,0.5,0.1) 1.4')["ops"]
b = run('camera az=40 el=28\nsolid sphere (0,0,0) 1')["ops"]
check("BSP splits faces where solids cross", len(a) > len(b) * 1.2)

H.summary("0.4 feature tests")
