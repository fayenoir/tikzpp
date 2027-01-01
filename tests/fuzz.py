"""Mutation fuzzer: random edits of valid drawings must never crash, hang or trip a sanitizer.
usage: python3 fuzz.py [seed] [iterations]   (needs the sanitizer build, see build.sh --asan)"""
import random, subprocess, os, sys, tempfile, time
BIN = os.environ.get("TPASAN", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build", "tikzpp_asan"))
corpus = [

 'camera az=35 el=25 persp=12\nlight (1,-1,2) intensity=1.2\nlight (-1,1,0.3) add color=orange point\nambient 0.3\nfog 3 12\nshadows soft=2 res=512\nsurface sin(x)*cos(y) x=-3..3 y=-3..3 n=12 name=h spec=0.5 shadow\ndrape h { circle (0,0) 1 fill=red!50\\nline (-3,-3) (3,3) dashed ->\\ntext (1,1) \"a\" }\nsolid sphere (0,0,1.5) 0.6 shadow\nparam3 (cos(t), sin(t), t/5) t=0..6 ghost\nline (0,0,0) (1,2,3)\ndot (1,1,1)\ntext (0,0,2) \"z\"\naxes3 -3 3 -3 3 -1 3 box grid ticks=3\ncolorbar (9,1) 0 1 len=3 clabel=\"c\"',
 'surface (cos(u)*cos(v), sin(u)*cos(v), sin(v)) u=0..6.2832 v=-1.5708..1.5708 n=16 name=g by=u\ndrape g { repeat k = 0..5 { line (k,-1.5) (k,1.5) }\\npoly (0,0) (1,0) (1,1) fill=blue }\nsolid torus (3,0,0) 1 0.3\nsolid cone (-3,0,0) 1 2\nsolid cylinder (0,3,0) 1 2 name=c\ndrape c { rect (0,0) (90,1) fill=red }',
 'proc fact(n) {\n if n <= 1 { return 1 }\n return n * fact(n-1)\n}\nlet M = [[1,2],[3,4]]\nM[0][1] = fact(4)\nlet T = transpose(M)\nlet G = [[i*j for j in 0..3] for i in 0..3]\nlet a = [i+j for i in 0..3 for j in 0..2]\npush a 7\ntext (0,0) \"#{det(M)} #{T[1][0]} #{G[2][3]} #{len(a) > 3 ? 1 : 2}\"',
 'chart (0,0) 6 4 xlim=-2..2 ylim=-2..2 colorbar {\n implicit x^2+y^2 = 1\n contour sin(x)*cos(y) levels=5\n slope x - y n=8\n quiver (-y, x) n=6\n ode y*(1-y) from 0 to 5 y0=0.1\n ode2 (y, -x) from 0 to 6 at (1, 0)\n between sin(x) cos(x) from 0 to 6\n heatmap sin(x)*y xlim=-2..2 ylim=-2..2 n=20\n}',
 'graph layout=layered dir=right { A -> B -> C\n A -> C : \"x\"\n C -> A\n C -> C\n node A \"Start\" }\ngraph layout=force at (9,0) { a -- b -- c\n c -> a }',
 'light (1,-1,2)\ncamera az=40 el=28\nsolid sphere (0,0,0) 1 shadow ground=-1\nsolid cube (0.7,0.5,0.1) 1.4 hidden\nlet V = [(0,0,0),(1,0,0),(0,1,0),(0,0,1)]\nlet F = [[0,2,1],[0,1,3],[1,2,3]]\nmesh V F wire\nlet H = [[i*j for j in 0..3] for i in 0..3]\nsurface H\nsolid torus (0,0,0) 1 0.3',
 'pie (3,3) 2 v n\nlet v = [1,2,3]\nlet n = [\"a\",\"b\",\"c\"]\npie (3,3) 2 v n donut=0.4\npolargrid (8,3) 2 1\npicture \"x.png\" (1,1) 2\nalt \"hello\"\nstep 2..3 { circle (1,1) 1 }\nline (0,0) (1,1) -> stealth',
 'size 8 5\ngrid 0 0 8 5 step=1\naxes 0 0 8 5\nline (0,0) (3,2) (6,1) -> color=red lw=1\ncircle (4,2.5) 1 fill=yellow!60\nrect (1,3) (3,4.5) r=0.2 fill=blue!15\nplot 2.5+sin(x) from 0 to 8 color=blue samples=100\nparam (6+cos(t), 3.5+sin(t)) t=0..2*pi color=green\nrepeat i = 0..4 { dot (i+1, 0.5) r=2 color=orange }\ntext (4,2.5) "$\\pi r^2$ #{1+2:.2f}" above',
 'let pts = [(0,0),(1,2),(3,1)]\nlet sq = [i*i for i in 0..9 if i % 2 == 0]\nrepeat p in pts { circle p 0.2 fill=viridis(p.x/3) }\nif len(pts) > 2 { spline pts closed } else { line pts }\ndef f(a,b) = a*b+1\ntext (0,0) "#{f(2,3)} #{sum(sq)} #{pts[-1].y}"',
 'style fat = lw=2 color=red dashed\nwith opacity=0.5 { rect (0,0) (2,2) fill=grad(red,blue) angle=45 fat }\nclip circle (1,1) 1 { grid 0 0 2 2 step=0.25 }\nmove (3,3) { turn 30 (1,1) { zoom 2 { star (0,0) 1 0.4 5 evenodd fill=gold } } }\nbezier (0,0) (1,2) (2,2) (3,0) <->\nngon (5,5) 1 6 rot=0 fill=teal!50\narc (0,0) 2 10 200 pie fill=gray!30',
 'proc arrow(a, b, w=1) { line a b -> lw=w\n dot b }\narrow((0,0),(1,1))\narrow (2,0) (3,1) color=red\nlet names = ["a","b"]\nprint "n=#{names[1]} #{len(names)}"\ndefault k = 3\nlet i = 0\nwhile i < k { i = i + 1\nif i == 2 { continue }\ncircle (i,0) 0.3 }',
 'node A (0,0) "start" rounded fill=gray!10\nnode B right of A "check" diamond dist=1\nnode C below B "end" circle\nline A -> B label="go" above\nline B -> C bend=20 sloped label="x"\nline A.south (A.x,-2) C.west ->\nline A -> B -> C hv',
 'let xs = linspace(0,6,30)\nlet ys = [sin(x) for x in xs]\nchart (0,0) 6 4 xlabel="x" ylabel="y" title="t" grid xlim=0..6 {\n series xs ys label="s" mark="o" smooth\n scatter xs ys xs cmap=viridis\n bars [1,2,3] label="b"\n hist ys bins=8\n area xs ys\n errbars xs ys ys\n fn cos(x) from 0 to 6 label="c"\n hline 0\n vline 3\n note (2,0.5) "p" above\n}',
 'image (0,0) (3,2) 60 40 sin(x*4)*cos(y*4) cmap=magma\nimage (3,0) (6,2) 50 30 mandelbrot iter=40\nimage (0,2) (2,3) 40 20 julia (-0.7,0.27) xlim=-1.5..1.5\nlet g = [i*0.1 for i in 0..11]\nimage (2,2) (4,3) data g 4 cmap=turbo_r',
 'camera az=30 el=20 persp=9\nsurface sin(x)*cos(y) x=-2..2 y=-2..2 n=10 wire\nsolid sphere (0,0,0) 1 n=8\nsolid cube (2,0,0) 1\nsolid cylinder (0,2,0) 1 2\nsolid cone (3,2,0) 1 2\nparam3 (cos(t),sin(t),t) t=0..6\naxes3 -1 1 -1 1 -1 1\nline (0,0,0) (1,1,1)\nlight (1,1,1)',
]
toks = ['(', ')', '[', ']', '{', '}', ',', ':', '=', '..', '+', '-', '*', '/', '%', '^', '!', '<', '>', '<=', '==', '&&', '||', '->', '<->', '"', '#{', '}', 'let', 'repeat', 'if', 'else', 'for', 'in', 'def', 'plot', 'param', 'line', 'circle', 'rect', 'text', 'clip', 'with', 'move', 'turn', 'zoom', 'x', 'i', 't', '0', '1', '1e308', '-1', '1/0', 'pi', 'sin(', 'rand()', 'color=', 'fill=', 'viridis(', 'grad(', 'dash=[', '\n', ';', ' ', '.x', '.y', '.z', 'len(', 'sum(', 'pts', '[0]', '[-1]', 'step', 'from', 'to', 'samples=', '1e6', '99999999',
        'proc', 'include', 'default', 'print', 'while', 'break', 'continue', 'node', 'chart', 'image', 'camera', 'surface', 'solid', 'param3', 'axes3', 'drape', 'light', 'ambient', 'fog', 'shadows', 'colorbar', 'name=', 'ghost', 'add', 'point', 'spec=', 'shine=', 'series', 'scatter', 'bars', 'hist', 'area', 'fn', 'errbars', 'hline', 'vline', 'note', 'csv(', 'csvs(', 'of', 'right', 'below', 'diamond', 'circle', 'bend=', 'hv', 'label=', 'cmap=', 'mandelbrot', 'julia', 'data', 'az=', 'el=', 'persp=', 'xlog', 'ylog', 'n=', 'bins=', '(0,0,1)', 'A.east', 'A', 'B', 'N[', 'names[', 'seed']
def mutate(s, rnd):
    for _ in range(rnd.randint(1, 6)):
        k = rnd.random()
        if k < 0.3 and len(s) > 2:
            a = rnd.randrange(len(s)); b = min(len(s), a + rnd.randint(1, 12)); s = s[:a] + s[b:]
        elif k < 0.7:
            a = rnd.randrange(len(s) + 1); s = s[:a] + rnd.choice(toks) + s[a:]
        elif k < 0.85 and len(s) > 4:
            a = rnd.randrange(len(s)); b = min(len(s), a + rnd.randint(2, 30)); s = s[:b] + s[a:b] + s[b:]
        else:
            a = rnd.randrange(len(s) + 1); s = s[:a] + chr(rnd.randint(1, 255)) + s[a:]
    return s
import re
ODD = ['0', '-1', '1e308', '1e-308', '0.5', '3', '100', '99999', '-0', '1e9', '2.5', '1e-9', '12345678', '0.0001']
def mutate_values(s, rnd):
    """swap a few numbers for awkward ones, keeping the syntax valid"""
    nums = list(re.finditer(r'(?<![\w.])\d+(\.\d+)?', s))
    if not nums: return s
    for m in sorted(rnd.sample(nums, min(len(nums), rnd.randint(1, 3))), key=lambda m: -m.start()):
        s = s[:m.start()] + rnd.choice(ODD) + s[m.end():]
    return s
rnd = random.Random(int(sys.argv[1]) if len(sys.argv) > 1 else 1)
N = int(sys.argv[2]) if len(sys.argv) > 2 else 1500
bad = slow = errs = oks = 0
t0 = time.time()
d = tempfile.mkdtemp(); i_, o_ = os.path.join(d, "i.fd"), os.path.join(d, "o")
env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0:allocator_may_return_null=1", UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1")
for n in range(N):
    if rnd.random() < 0.15:
        src = "".join(rnd.choice(toks) + rnd.choice(["", " "]) for _ in range(rnd.randint(1, 60)))
    else:
        src = mutate_values(rnd.choice(corpus), rnd) if rnd.random() < 0.6 else mutate(rnd.choice(corpus), rnd)
    open(i_, "w", errors="replace").write(src)
    t1 = time.time()
    try:
        p = subprocess.run([BIN, i_, o_], capture_output=True, timeout=60, env=env)
    except subprocess.TimeoutExpired:
        print("TIMEOUT", repr(src)); bad += 1; continue
    dt = time.time() - t1
    if p.returncode != 0 or b"runtime error" in p.stderr or b"AddressSanitizer" in p.stderr:
        print("CRASH", p.returncode, repr(src)); print(p.stderr.decode(errors="replace")[:600]); bad += 1; continue
    if dt > 12: slow += 1; print("SLOW %.1fs" % dt, repr(src)[:200])
    head = open(o_, "rb").read(4)
    if head.startswith(b"ERR") or head.startswith(b"NEED"): errs += 1
    else: oks += 1
print(f"{N} runs, {oks} drawn, {errs} rejected with a message, {bad} failures, {slow} slow, {time.time()-t0:.0f}s")
sys.exit(1 if bad else 0)
