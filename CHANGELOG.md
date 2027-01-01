# Changelog

Format: [Keep a Changelog](https://keepachangelog.com/en/1.1.0/). Versions: [SemVer](https://semver.org/).

## [Unreleased]

## [0.4.1] - 2027-01-01

The 3D scene was rebuilt around shaded corners, a shadow map and a depth buffer. Every item below has a test in `tests/t_v041.py` (98 checks); the 225 checks of 0.4.0 still pass
(one of them, which measured the size of an ops string, now measures ops plus mesh data). A fuzz run of 1200 random programs under the address and undefined-behaviour sanitizers found nothing.

### 3D

- **Smooth shading.** Lighting is computed per corner (ambient, diffuse, specular, rim, fog) and drawn as PDF Gouraud meshes (free-form triangle shading, 16-bit coordinates, 8-bit colour). Faces are split
  adaptively where the colour is not linear, so highlights are round and shadow edges soft without a heavy mesh elsewhere. Vertex normals are welded across faces, with a crease angle (`crease=`, default
  75 for surfaces, 40 for meshes) so a cube stays sharp and a sphere does not. `flat` brings back faceted shading.
- **Lights.** Up to 8: `light (x,y,z) color= intensity= point add`. A point light has a position. `ambient`, `fog near far color=`, `shadows soft= res= strength= off`.
  Materials: `spec=`, `shine=`, `rim=`, `ambient=`, `opacity=`, `unlit`.
- **Shadows on objects.** A shadow map from the first light: objects with `shadow` cast onto the ground, onto other objects and onto themselves. `nocast`, `noreceive`, `nofloor`.
  The old flat floor shadow stays for a lone caster and is dropped when a real ground is in the scene.
- **Lines, dots and text in the scene.** `param3`, `axes3`, and `line`, `spline`, `poly`, `dot`, `text` with (x,y,z) points are tested against a depth buffer of the surfaces: a curve behind a surface
  is cut where it disappears, in the right place, in perspective too. `ghost` draws the hidden part faint and dashed. Arrowheads and dashes keep working. Near-plane clipping for perspective.
- **`axes3 ... box grid ticks=n`** draws the bounding box, grids on the three back walls, tick marks and numbers on the front edges, and axis names (`xlabel= ylabel= zlabel=`).
- **Parametric surfaces** `surface (X(u,v), Y(u,v), Z(u,v)) u=a..b v=c..d`, colour by `by=z|x|y|u|v`, automatic detection of closed and convex surfaces (drops back faces, needs no sorting).
- **Draping.** `surface ... name=hill` then `drape hill { 2D statements }`: fills, lines, arrows, dashes and text laid exactly on the surface (on parametric surfaces and on named solids too),
  lit like the surface, hidden where it is.
- **Outlines.** `edges` strokes silhouettes, creases and open borders (also hides the jagged edge some viewers give a shading mesh). Triangulation diagonals are never outlined in `wire` and `hidden` mode.
- **Speed.** Height fields are ordered by their grid instead of a BSP tree; closed convex objects need no order at all; the BSP picks splitters from solids first and has a work budget.
  A 300 x 300 surface with highlights and shadows takes about 0.4 s and a 300 x 300 parametric sphere with shadows about 0.4 s (0.4.0: the same sphere ran into the 20 s limit).
- Output: labels can carry a 2x2 matrix (draped text), and `tikzpp_core` writes mesh shading objects (`m` resources).

### Charts

- **Colour bar for scatter series** coloured by a third list (a third list without `cmap=` now uses viridis). Chart option `clabel="..."` titles the bar.
- **Stand-alone `colorbar (x,y) lo hi len= width= cmap= clabel=`** for 3D surfaces and images.
- **Twin y axes:** `series xs ps y2`, chart options `y2label= y2lim=a..b y2log`.
- **Subplot grids:** `layout rows cols (x,y) W H gapx= gapy=` and `chart cell r c { ... }`.

### Fixes

- A surface with a hole (NaN) keeps every triangle that does not touch it (0.4.0 dropped the whole cell).
- Two unused variables removed; the code builds without warnings (`-Wall -Wextra`).
- Identifiers that clash with Windows header macros (`near`, `far`) were renamed, so the mingw build works.

### Still not done

Polar charts with their own axes (use `polargrid` and `param`), text-string functions for L-systems, graph routing around node groups, `tikz-cd` style diagrams. Nodes, images and heat maps inside a `drape` block are not draped.
The Windows files were cross-compiled but never run.

## [0.4.0] - 2026-12-29

A large release: a real procedure call stack, matrices, many more plot types, graph layout, pictures, Beamer overlays, a rebuilt 3D pipeline,
and a document-wide label cache. Every item below has a test in `tests/t_v04.py` (73 checks); the 150 checks of 0.3.0 still pass.

### Language

- **Recursion.** A proc that calls itself now runs with its own frame: parameters and local variables are saved and restored around each call.
  Depth limit 20000 calls; a deeper (or runaway) recursion stops with a clean error. Procs that do not recurse and have no `return` are still expanded
  in place, exactly as before, so existing drawings cost the same.
- **Procs that return values.** `return expr` inside a proc; `fact(10)` works inside any expression. Value procs take numbers and lists (lists are shared, not copied).
  Points, text and nodes are passed when a proc is called as a statement. `proc` without `return` used in an expression is an error that says so.
- **Lazy conditional** `c ? a : b` (only the chosen branch is evaluated).
- **Matrices and 2D arrays.** Literals `[[1,2],[3,4]]`, `M[i][j]`, `M[i][j] = v`, `+= -= *= /=`; `rows cols det trace`;
  `transpose matmul inverse solve zeros ones identity reshape row col flatten`. Shape errors, singular matrices and out-of-range indices give clear messages.
  A name keeps one shape (list or matrix) for the whole drawing.
- **Nested comprehensions.** `[f(i,j) for i in 0..n for j in 0..m if cond]` (up to 8 clauses, flat result) and 2D comprehensions `[[g(i,j) for j in ...] for i in ...]` (a matrix).
- **List editing.** `push list value`, `list[i] = v`, `list[i].x = v`, `list[i] += v`; assigning to index `len(list)` appends.
- **Array functions.** `sort reverse cumsum diff concat`; statistics `prod median variance stddev norm dot`.
- **Standard library written in the language itself**, loaded on first use: `pie (cx,cy) r values names [donut]` (donut is positional: `pie (4,4) 2 v n 0.5`), `polargrid (cx,cy) R rmax [rings] [spokes]`.
- `break` inside a proc body now needs a loop inside the proc (before, it silently broke the caller's loop).
- The engine runs on its own thread with a 256 MB stack reserve, so deep recursion is safe inside LuaTeX (whose libraries get a small stack).

### Plots

- `implicit f(x,y) = g(x,y)` (marching squares, edge-exact joins), `contour` (levels=N or `at list`, colour map), `slope` fields, `quiver` vector fields,
  `ode` (RK4, `dy/dt = f(t,y)`) and `ode2` (plane systems), `between` (fill between two curves, formulas or lists), `box` (quartiles, 1.5 IQR whiskers, outliers),
  `heatmap` (matrix or formula) and the chart option `colorbar` (heat maps, contours).
- Chart-level `xlim`/`ylim` are used by region-based series (`implicit`, `contour`, `slope`, `quiver`, `heatmap`) when they have none of their own.
- Heat map axes are exact (no rounding outward); box plots leave room for the outliers.
- Legend glyphs for the new series types.

### Diagrams

- **`graph { A -> B -> C }`** with `layout=layered` (cycle breaking, longest-path layers, dummy waypoints for long edges, barycentre crossing reduction,
  neighbour-averaged coordinates), `force` (Fruchterman-Reingold, deterministic) and `circle`; `dir=down|up|left|right`, `gap`, `sep`, `at`, `nodes=`, `nodestyle=`.
  Edge labels, edge options, `<->` `<-` `--`, self-loops, `node A "label" options`. It writes ordinary `node`/`line`/`bezier` statements, so `A.east` etc. keep working.
- **Arrowhead styles:** `latex`, `stealth`, `openhead`, `diamondhead`, `dothead`, `barhead` (the default notched triangle is unchanged).

### Media and accessibility

- **`picture "file" (x,y) w [h] [rot=] [alt=]`**: true-colour and 16-bit PNG with transparency, JPEG and PDF pages, loaded by LuaTeX (`img.scan` / `img.node`), cached per document.
- **Alt text:** `alt "..."` statement, `\begin{tikzpp}[alt={...}]`, and `alt=` on pictures, written as `/Figure <</Alt ...>> BDC ... EMC` (UTF-16 strings).
  This is marked content, not a full tagged-PDF structure tree.
- **Beamer overlays:** `slide` variable (current overlay), `step N { }` and `step N..M { }`, drawing option `steps=N` / `\tikzppsteps{N}`. Frames need `[fragile]`.

### 3D

- **One scene.** All 3D objects between two 2D statements (or camera/light changes) are collected and drawn together. With two or more objects they are ordered by a
  **BSP tree that splits faces where objects cut through each other** (cap 600 000 fragments, then it stops splitting); a single object is depth-sorted. Surfaces and meshes are two-sided, solids drop back faces.
- New: `hidden` (hidden-line drawing), `shadow ground=z0` (one shadow path per ground height, no double darkening), `spec=` (Blinn-Phong highlight), `exact` (force BSP).
- New objects: `surface M [x=a..b y=c..d]` (matrix of heights), `mesh V F` (points + faces of 3 or 4 vertices), `solid torus`.
- `light (x,y,z)` now also accepts the bracketed form.

### Speed (measured, this machine, release builds)

- **Document-wide label box cache** keyed by font and text, shared by all drawings: in a 90-drawing document typesetting went from 18 ms to 5 ms (105 labels typeset, 1635 reused).
  `stats` shows both numbers.
- **Batch evaluation** of formulas over arrays: 1 million values of `sin(x)*cos(x*0.5)+x^2`: 52 ms to 32 ms (1.6x); of an arithmetic formula: 38 ms to 10 ms (3.8x);
  800x600 heat map: 18 ms to 9 ms (2.1x, trig) and 20 ms to 6.6 ms (3.1x, polynomial). Used by comprehensions, `image`, `heatmap`, `surface`, `implicit`, `contour`.
  Transcendental functions dominate, which caps the gain well below 5x.
- **Analysis pass gated.** The pass that runs the program once to find repeated shapes is skipped when the program cannot repeat a shape. Measured: the engine needs about 0.3 ms
  for 37 uniquely rotated rects with or without it, so it was never the reason small diagrams felt slow; on 50 000 circles it cost 25 ms of 150 ms.
  What does cost time on small diagrams is starting LuaLaTeX, loading fonts and typesetting labels; and, on Windows, falling back to the `tikzpp.exe` program
  when the DLL fails to load.
- **Loader diagnostics.** If `tikzpp_core.dll/.so` cannot be loaded (missing file, wrong version, bad build) TikZ++ now warns once with the reason and `\tikzppinfo` shows it,
  instead of silently starting a process for every drawing.

### Fixed / hardened

- Options that nothing implemented yet (`donut=`, `y2`, `y2label`, `y2lim`, `explode`, `rmax`, `rows`, `cols`) are no longer accepted silently; they give "unknown option".

- `render` is wrapped so that stack overflow from deep recursion cannot crash LuaTeX.
- Expression nodes built with `std::move` in the same call as `size()` (argument-evaluation-order bug) were caught by the tests and fixed.
- Sanitizer fuzzing (ASan/UBSan, 1200 mutated programs including the new statements): no crashes or sanitizer reports; one 12-million-point chart is slow under the sanitizer and ends in the usual "drawing output is too large" error in release builds, as in 0.3.0.

### Files

- `src/lang2.inc` (call stack, matrices), `src/batch.inc`, `src/plots2.inc`, `src/graph.inc`, `src/scene3.inc`, `src/stdlib.inc` are new.
- `texstudio/tikzpp.cwl`: `\tikzppsteps`, keys of `\begin{tikzpp}[...]`. `texstudio/tikzpp.txsMacro`: 69 macros (28 new).
- `demo04.tex` shows the new features. `tests/t_v04.py` is new; `tests/fuzz.py` has 5 new corpus programs.
- `build.sh` links with `-pthread`.
- `tikzpp.lua` stays loadable on a LuaTeX built on Lua 5.2 (no bit operators, no `utf8` library): the alt-text code uses plain arithmetic.

### Not done (asked for, not delivered)

- Twin y axes, sub-plot grids and group plots, polar charts with their own axes (use `polargrid` + `param`), polar/pie as chart types with legends.
- Graph routing around node groups, `tikz-cd` style diagrams, positioning/fit libraries beyond what 0.3.0 had.
- Gouraud (smooth) shading, shadows on surfaces other than a ground plane.
- Full tagged-PDF structure for alt text.
- Buffered single-pass shape forms (measured gain would be 10 to 25 percent on shape-heavy drawings only).
- **Windows binaries were cross-compiled with MinGW-w64 but could not be run here** (Wine does not work in the build container). Rebuild with `build.bat` if anything looks wrong.
- The `exe` fallback is tested through its command-line protocol only; the TeXstudio files were not loaded into TeXstudio.

## [0.3.0] - 2026-12-26

First version tracked in git.

### Added
- Language: `proc`, `include`, `default`, text values and lists, `print`, `while` / `break` / `continue` / `seed`, `csv()` / `csvs()`.
- Nodes and connectors.
- Charts: series, scatter, bars, histograms, areas, error bars, functions, reference lines, notes.
- Images computed in C++: functions, data grids, Mandelbrot, Julia.
- Basic 3D: camera, surfaces, solids, parametric curves, 3D axes, light.
- TeXstudio completion file and macros.
