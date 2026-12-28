# TikZ++ 0.3.0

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

Procedures are expanded where you call them: they read and write your variables, cost nothing at run time, and cannot call themselves.
Arguments can be numbers, points, arrays, nodes, or text. Variables first created inside a proc stay inside it.
Number formats in `#{x:.2f}`, `#{i:03d}`.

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
Ticks, limits, legend and number formats are automatic. Options: `xticks= yticks= xfmt="%.1f" legendpos=topleft nolegend noaxes labelfont=`.
Markers: `o O s S ^ v d D x + *`. Colour maps: `viridis magma plasma inferno turbo gray ...` (`_r` reverses).

**Images** (8-bit indexed, pixels computed in C++)
```
image (0,0) (4,3) 400 300 sin(3*x)*cos(2*y) cmap=magma vmin=-1 vmax=1 interpolate
image (0,0) (4,3) data grid 20 cmap=turbo          row-major list, 20 columns
image (0,0) (4,3) 800 600 mandelbrot iter=300 xlim=-2.1..0.7 ylim=-1.2..1.2
image (0,0) (4,3) 800 600 julia (-0.8,0.156)
```

**3D (basic)**
```
camera az=35 el=25 persp=12 scale=1 at=(3,2)      persp omitted = orthographic; at = where the origin lands
line (0,0,0) (1,2,3)   dot (x,y,z)   text (0,0,1) "z"      3D points work anywhere a point does
surface sin(x)*cos(y) x=-3..3 y=-3..3 n=36 cmap=viridis [wire]
solid sphere|cube|cylinder|cone (0,0,0) r [h]   param3 (cos(t),sin(t),t/4) t=0..12   axes3 -2 2 -2 2 -2 2   light (1,-1,2)
```
Faces are sorted back to front and shaded per statement. Objects that cut through each other are not resolved.

## Why files are small and fast

* **Forms.** Shapes that look the same (circles, dots, rectangles, polygons, stars, node boxes, chart markers) become one PDF form; each copy is `dx dy cm /F1 Do` (about 25 bytes). Colour and line settings stay outside, so different colours share the form.
  50 000 scatter markers: 8.9 MB of stream becomes 1.5 MB.
* Colour, width, cap, join and dash operators are written only when they change.
* Points closer than 0.05 bp on a curve are dropped.
* Answers are cached in memory and in `tikzpp-cache/` (keyed by source, values and sizes; include/csv files are checked by content).
* Measured on 90 drawings (60 charts + 30 flowcharts): 0.89 s cold, 0.37 s cached, an empty document takes 0.25 s.

## TeXstudio

`editors/texstudio/tikzpp.cwl` gives completion for the commands and package options (copy to TeXstudio's `completion/user` folder).
`editors/texstudio/tikzpp.txsMacro` has snippets for the environment and every statement (Macros > Edit Macros > Import); type the short name such as `tpp`, `chart`, `node`, then complete.

## Limits

* Needs `--shell-escape` (to load the library). A failing drawing becomes a red box in the PDF and a normal TeX error.
* Picture limit 16000 bp; 20 s run time per drawing; 25 million pixels per image.
* Node and legend labels are measured by TeX, so such drawings take two quick engine runs when not cached.
* A rotated chart keeps axis labels unrotated (offsets are in page space).
* Not tested here: the Windows files were cross-compiled but never run, the `exe` fallback was only tested through its command-line protocol, and the TeXstudio files were not loaded into TeXstudio.

## Tests

`tests/` : `t_lang.py`, `t_err.py`, `t_new.py` (150 checks), `fuzz.py` (needs `./build.sh --asan`). Run `./build.sh`, then `python3 tests/t_new.py` (same for the others); `TPBIN` overrides the engine path.

## Repository

* `src/` engine, `tex/` the files LaTeX loads (`tikzpp.sty`, `tikzpp.lua`; the build puts the engine here), `tests/`, `examples/`, `editors/texstudio/`.
* Demo: from `examples/`, `TEXINPUTS=../tex//: lualatex --shell-escape demo.tex`.
* Release: update `VERSION`, `tex/tikzpp.sty`, the README title and `CHANGELOG.md`, then tag `vX.Y.Z` and push the tag. CI builds Linux, macOS and Windows zips and attaches them with `demo.pdf`.
