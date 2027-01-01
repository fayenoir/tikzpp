# TikZ++ 0.4.1

See `CHANGELOG.md` for what is new, `examples/demo04.tex` for a tour of the 0.4 features and `examples/demo041.tex` for the 0.4.1 3D scene.

Fast vector graphics for LuaLaTeX. A small C++ engine does the work; LuaTeX only places the result.
Package file: `tikzpp.sty` (the `+` is not allowed in file names).

## Install

Download the zip for your system from the repo's Releases page (or build from source), then put these files in your document folder (or a texmf folder):

`tikzpp.sty`, `tikzpp.lua`, and the engine for your system:

| System | Files |
|---|---|
| Windows | `tikzpp_core.dll` (in-process, fastest), `tikzpp.exe` (fallback) |
| Linux | `tikzpp_core.so`, `tikzpp` |

Compile with **`lualatex --shell-escape`**. In TeXstudio: Options > Configure > Commands > LuaLaTeX, add `--shell-escape`.
Without it TikZ++ cannot load its engine and tells you so.
Build from source: `./build.sh` (Linux/macOS), `build.bat` (Windows, MinGW), `./build.sh --windows` (cross-compile). Output goes to `tex/`.

## Package options

| Option | Meaning |
|---|---|
| *(none)* or `default` | PDF compression level 1 |
| `compact` | level 9, smallest file |
| `uncompressed` | level 0, fastest |
| `nocache`, `noforms`, `exe`, `stats`, `cachedir=dir` | no cache; no reusable forms; use the program, not the library; print timing; cache folder |

## In LaTeX

```latex
\usepackage{tikzpp}
\tikzppset{n=5, w=\textwidth, title=Results}     % values for drawings (grouping works)
\begin{tikzpp}[baseline=0.2, n=8]                % per-drawing values and options
  default n = 3          // 8 here; \tikzppset values win over defaults
  size 10 4
  circle (2,2) 1
  text (5,2) "#{title}, w = #{w:.1f} cm"          // lengths arrive in cm
\end{tikzpp}
\tikzppfile[n=4]{drawing.fd}                      % draw an external file
\tikzppinfo  \tikzppclearcache
```

Start the drawing on the line after `\begin{tikzpp}`. `\fdset` still works (old name of `\tikzppset`).
Built-in values: `textwidth`, `linewidth`, `columnwidth`, `textheight` (cm).

## The language

Comments: `// ...` and `/* ... */`. Numbers are in drawing units (default 1 cm; `unit 1mm` changes it).

**Basics (as before):** `size w h`, `view x0 y0 x1 y1`, `margin`, `line`, `poly`, `spline`, `rect`, `circle`, `ellipse`, `arc`, `bezier`, `ngon`, `star`, `dot`, `text`, `grid`, `axes`, `plot f(x) from a to b`, `param (x(t),y(t)) t=a..b`, `clip`, `move`, `turn`, `zoom`, `with`, `style`, `repeat i = 0..9 {}`, `repeat p in pts {}`, `if/else`, `def f(x)=...`, `let`, arrays `[f(i) for i in 0..9 if ...]`, `linspace`, `range`, point lists `pts[i].x`.
Options: `color= fill= lw= opacity= dashed dotted -> <-> r= step= font= above below left right rot=`; colours like `red!40`, `hsv(h,s,v)`, `viridis(t)`, `grad(a,b)`.

**New in the language**

| Statement | Meaning |
|---|---|
| `proc name(a, b=1) { ... }` | reusable code. Call `name((0,0), 2)` or `name (0,0) 2 color=red` |
| `include "style.fd"` | read another file (found in the folder or the TeX path; changes are noticed by the cache) |
| `default n = 5` | set `n` only if LaTeX did not |
| `let s = "text"`, `let names = ["a","b"]` | text values and lists; use as `"#{s}"`, `"#{names[i]}"`, `text p s` |
| `print "a = #{a}"` | write to the `.log` file |
| `while c { }`, `break`, `continue`, `seed 7` | loops and random seed |
| `csv("f.csv","col")`, `csv("f.csv","x","y")`, `csvs("f.csv","name")` | data; header optional, `,` `;` tab or spaces |

Procedures read and write your variables; variables first created inside a proc stay inside it. Arguments can be numbers, points, lists, nodes or text.
A proc that does not call itself and has no `return` is expanded where you call it and costs nothing at run time. A proc that calls itself, or uses `return`,
runs with its own frame (its parameters and local variables are saved and restored around each call), up to 20000 calls deep.
Number formats in `#{x:.2f}`, `#{i:03d}`.

**Recursion, return values, matrices (0.4)**
```
proc fact(n) {                                                              // value procs work inside expressions
  if n <= 1 { return 1 }
  return n * fact(n - 1)
}
proc tree(x, y, a, len, d) {                                              // drawing procs can recurse too
  if d == 0 { return 0 }
  line (x,y) (x + len*cos(a), y + len*sin(a))
  tree(x + len*cos(a), y + len*sin(a), a + 0.4, len*0.7, d - 1)
  tree(x + len*cos(a), y + len*sin(a), a - 0.4, len*0.7, d - 1)
}
let M = [[1,2],[3,4]]   M[i][j]   M[0][1] = 9   M[1][1] += 1            // matrices; rows(M) cols(M) det(M) trace(M)
let T = transpose(M)  let P = matmul(M, T)  let I = inverse(M)  let x = solve(M, b)
let Z = zeros(2,3)  ones(r,c)  identity(n)  reshape(a,r,c)  row(M,i)  col(M,j)  flatten(M)
let G = [[i*j for j in 0..3] for i in 0..3]      [f(i,j) for i in 0..n for j in 0..m if i != j]      // nested comprehensions
push list value   list[i] = v   list[i].x = v   (assigning to index len(list) appends)
sort(a) reverse(a) cumsum(a) diff(a) concat(a,b)   median(a) variance(a) stddev(a) prod(a) norm(a) dot(a,b)
c ? a : b                                         // lazy conditional
```
Array functions take the *names* of lists and matrices as arguments. A call from inside the proc must pass the same lists and nodes as the first call (they are shared, not copied).
Value procs take numbers and lists in expressions (`fact(5)`); points, text and nodes are passed when the proc is called as a statement.
The standard library is written in this language and loads on first use: `pie (cx,cy) r values names [donut]` (donut is the hole size as a fraction of the radius, e.g. `pie (4,4) 2 v n 0.5`), `polargrid (cx,cy) R rmax [rings] [spokes]`.

**Nodes and connectors**
```
node A (1,2) "text" box            shapes: box rounded circle ellipse diamond none
node B right of A "more" circle dist=1       (also left, above, below, above right ...)
node N[i] (i*2,0) "#{i}"                      node arrays
line A -> B                                   stops at the borders; chains: A -> B -> C
line A -> B bend=25   line A -> C hv   label="yes" pos=0.5 above sloped
A.east  A.north  A.sw  A.x  A.y  A.w  A.h     anchors and sizes
```
Node options: `pad= minw= minh= width= (wrapped text) fill= color= textcolor= font= corner=`. TeX measures the labels first, so text can be any LaTeX.

**Charts**
```
chart (0,0) 8 5 xlabel="t" ylabel="v" title="T" grid xlog ylog xlim=0..10 ylim=0..5 {
  series xs ys label="a" mark="o" smooth      scatter xs ys zs cmap=viridis
  bars vals label="b"   (chart option: cats=names stacked)     hist data bins=20 density
  area xs ys   errbars xs ys es   fn sin(x) from 0 to 6 label="sin"
  hline 0   vline 3   note (2,1) "peak" above
}
```
Twin axes, subplot grids and colour bars (0.4.1):
```
chart (0,0) 8 5 ylabel="T" y2label="p" y2lim=900..1100 y2log {  series xs t   series xs p y2 dashed  }     a series with y2 uses the right-hand axis
layout 2 3 (1,1) 16 8 gapx=2.4 gapy=1.6        a grid of cells (row 1 is the top row) ...
chart cell 1 2 title="b" { ... }                ... and a chart in cell row 1, column 2
colorbar (8,1) 0 1 len=4 width=0.35 cmap=viridis clabel="z"        a stand-alone colour bar at (x,y) for 3D surfaces and images
```
More plot types (0.4):
```
implicit x^2 + y^2 = 1 xlim=-2..2 ylim=-2..2        zero set of f(x,y) (marching squares; the chart's xlim/ylim are used if omitted)
contour sin(x)*cos(y) levels=8 cmap=viridis         or  contour f at levelsList        chart option colorbar adds the bar
slope x - y n=15      quiver (-y, x) n=12           slope field of y' = f(x,y); vector field
ode y*(1-y) from 0 to 10 y0=0.1 [steps=400]         dy/dt = f(t,y), classical RK4 (x is accepted for t)
ode2 (y, -x) from 0 to 20 at (1, 0)                 plane system, plotted y(t) against x(t)
between xs low high      between sin(x) cos(x) from 0 to 6          fill between two curves
box a b c [cats=names]                              quartiles, whiskers at 1.5 IQR, outliers
heatmap M | heatmap f(x,y) xlim=.. ylim=.. [n=120] [cmap= vmin= vmax=]     row i of a matrix is y = i
```
Ticks, limits, legend and number formats are automatic. Options: `xticks= yticks= xfmt="%.1f" legendpos=topleft nolegend noaxes labelfont=`.
Markers: `o O s S ^ v d D x + *`. Colour maps: `viridis magma plasma inferno turbo gray ...` (`_r` reverses).

**Images** (8-bit indexed, pixels computed in C++)
```
image (0,0) (4,3) 400 300 sin(3*x)*cos(2*y) cmap=magma vmin=-1 vmax=1 interpolate
image (0,0) (4,3) data grid 20 cmap=turbo          row-major list, 20 columns
image (0,0) (4,3) 800 600 mandelbrot iter=300 xlim=-2.1..0.7 ylim=-1.2..1.2
image (0,0) (4,3) 800 600 julia (-0.8,0.156)
```

**Pictures and accessibility (0.4)**
```
picture "photo.jpg" (3,2) 4 [height]  rot=10 alt="a gradient"     true-colour PNG (with transparency), JPEG or PDF, loaded by LuaTeX
alt "A bar chart of sales per quarter"                           alternative text for the whole drawing (also: \begin{tikzpp}[alt={...}])
```
Alt text is written as `/Figure <</Alt ...>> BDC ... EMC` marked content. It does not create a tagged-PDF structure tree; combine with `tagpdf` for full PDF/UA.

**Beamer overlays (0.4)**
```
\begin{frame}[fragile]
\begin{tikzpp}[steps=3]          % the frame runs 3 overlays
  circle (1.5,1.5) 1
  step 2 { rect (3,0.5) (5,2.5) }       // from overlay 2 on          (step 2..3 { } : overlays 2 and 3 only)
  text (4,3) "overlay #{slide}"         // `slide` is the current overlay (large outside Beamer, so every step shows)
\end{tikzpp}
\end{frame}
```
Beamer needs `[fragile]` for frames that contain a `tikzpp` environment.

**Diagrams: graph layout (0.4)**
```
graph layout=layered dir=down gap=2.4 sep=2 at (0,0) nodes=rounded {
  Start -> Parse -> Check            chains; also <-> <- and -- ; B -> C : "label" color=red dashed
  Check -> Check                     self-loop
  node Start "Begin here" fill=green!30
}
```
Layouts: `layered` (also `tree`; cycles are broken, long edges bend through waypoints, crossings are reduced), `force`, `circle`. `dir=down|up|left|right`.
The graph writes ordinary `node` and `line` statements, so `Check.east` and friends work afterwards.
Arrowheads: `-> latex`, `stealth`, `openhead`, `diamondhead`, `dothead`, `barhead` (default is the notched triangle).

**3D**
```
camera az=35 el=25 persp=12 scale=1 at=(3,2)      persp omitted = orthographic; at = where the origin lands
surface sin(x)*cos(y) x=-3..3 y=-3..3 n=40 cmap=viridis      surface M [x=a..b y=c..d]  (M a matrix of heights; row = y)
surface (cos(u)*cos(v), sin(u)*cos(v), sin(v)) u=0..6.2832 v=-1.5708..1.5708 n=48        a parametric surface: any two variables
solid sphere|cube (0,0,0) r   solid cylinder|cone (0,0,0) r h   solid torus (0,0,0) R tube
mesh V F      V = list of 3D points, F = matrix of faces (3 or 4 vertex numbers per row, counter-clockwise from outside)
param3 (cos(t),sin(t),t/4) t=0..12 [n=200] [ghost]       axes3 -2 2 -2 2 -2 2 [box] [grid] [ticks=5] [xlabel="x" ylabel= zlabel=] [nolabels]
line (0,0,0) (1,2,3)  spline ...  poly (0,0,0) (1,0,0) (1,1,1) fill=red!40  dot (x,y,z)  text (0,0,1) "z" above       3D points work in every one of them
```
**Light and material**
```
light (1,-1,2) [color=orange] [intensity=1] [point] [add]      a direction (towards the light) or, with point, a position. Without add it replaces
                                                              the lights; with add it joins them (up to 8). The first light also casts the shadows.
ambient 0.35          fog 6 16 [color=white]   (distances behind the origin along the view)   fog off
shadows [soft=1.5] [res=2048] [strength=0.6] [off]       shadow map settings (soft: blur in map texels)
object options: spec=0.5 (highlight strength)  shine=40 (highlight tightness)  rim=0.3 (edge glow)  ambient=0.4  opacity=0.6  flat (faceted)  crease=40 (angle kept sharp)
                shadow (casts)  nocast  noreceive  nofloor  ground=z0   wire  hidden  unlit  edges (silhouette, crease and border lines)   exact   name=hill
                by=z|x|y|u|v (what the colour map follows)   cmap=viridis zlo= zhi=
```
* **Shading is smooth.** Every corner has a normal; lighting is computed per corner (ambient, diffuse, specular, rim, fog from all lights) and the faces are
  drawn as PDF Gouraud meshes. Faces are split where the colour is not linear (a highlight, a shadow edge), so highlights stay round and shadows stay soft.
  Curved solids and surfaces are smooth by default, a cube stays flat, `flat` turns smoothing off, `crease=` keeps edges sharp on meshes.
* **Shadows fall on everything.** An object with `shadow` casts onto the ground, onto other objects and onto itself (a hill shades its valley). The map is rendered from the
  first light; a lone caster with nothing below it still gets the old flat floor shadow at `ground`. `nocast`, `noreceive` and `nofloor` switch parts off.
* **Lines, dots and text live in the scene.** `param3`, `axes3`, `line`, `spline`, `poly`, `dot` and `text` with (x,y,z) points are tested against a depth buffer of the surfaces,
  so a curve that passes behind a surface is cut where it disappears (`ghost` draws the hidden part faint and dashed). Arrows and dashes work as in 2D.
* **Order.** Height fields are ordered by their grid, closed convex solids by dropping back faces, everything else by a BSP tree that splits faces where objects cut each other.

**Draping: 2D on 3D**
```
surface sin(x)*cos(y) x=-3..3 y=-3..3 name=hill
drape hill [unlit] { circle (0,0) 1 fill=red!50    line (-3,-3) (3,3) lw=1.4 dashed ->    text (1,1) "$f$" ... }
```
The block is ordinary 2D drawing in the surface's own coordinates: x and y of `z=f(x,y)` and matrices, u and v of a parametric surface, longitude 0..360 and latitude -90..90 (degrees) on
`solid sphere ... name=g`, angle (degrees) and height on a cylinder, both angles on a torus. Filled shapes are cut along the triangles of the surface and lie exactly on it, so they follow every bend,
are lit like the surface (shadows and highlights included) and are hidden where the surface is; lines stay one line (dashes and arrowheads run along the surface) and are hidden
only where something is in front; text is laid on the surface with the local stretch and tilt. `unlit` keeps the colours exactly as written. Drape right after the surface, before a 2D statement or a camera/light change.

## Limits

* Needs `--shell-escape` (to load the library). A failing drawing becomes a red box in the PDF and a normal TeX error.
* Picture limit 16000 bp; 20 s run time per drawing; 25 million pixels per image.
* Node and legend labels are measured by TeX, so such drawings take two quick engine runs when not cached.
* A rotated chart keeps axis labels unrotated (offsets are in page space).
* If the in-process library cannot be loaded, TikZ++ warns once and starts its program for every drawing, which is several times slower. `\tikzppinfo` shows the reason.
* The engine runs on its own thread with a large stack, so recursion can go 20000 calls deep even inside LuaTeX; a deeper one stops with an error.
* Not done yet: polar *charts with axes* (use `polargrid` and `param`), text-string functions for L-systems (use recursive procs), graph routing around node groups,
  `tikz-cd` style commutative diagrams. Draped drawings take fills, lines, circles and text; nodes, images and heat maps inside a `drape` block are not draped.
* Not tested here: the Windows files were cross-compiled but never run (no Windows or working Wine available), the `exe` fallback was only tested through its command-line protocol,
  the Beamer overlay example was tested on one frame, and the TeXstudio files were not loaded into TeXstudio.

## Tests

`tests/` : `t_lang.py`, `t_err.py`, `t_new.py` (150 checks), `t_v04.py` (73 checks for 0.4), `fuzz.py` (needs `./build.sh --asan`). Run `./build.sh`, then `python3 tests/t_v041.py` (same for the others); `TPBIN` overrides the engine path.

## Repository

* `src/` engine, `tex/` the files LaTeX loads (`tikzpp.sty`, `tikzpp.lua`; the build puts the engine here), `tests/`, `examples/`, `editors/texstudio/`.
* Demos: from `examples/`, `TEXINPUTS=../tex//: lualatex --shell-escape demo041.tex` (also `demo04.tex`, `demo.tex`).
* Release: update `VERSION`, `tex/tikzpp.sty`, the README title and `CHANGELOG.md`, then tag `vX.Y.Z` and push the tag. CI builds Linux, macOS and Windows zips and attaches them with the demo PDFs.
