import harness as H
from harness import *
# arithmetic, precedence, functions
r = ok('text (0,0) "#{1+2*3} #{2^3^2} #{-2^2} #{7 % 3} #{-1 % 3} #{sqrt(16)} #{max(2,5)} #{pi:.3f} #{abs(-4)}"')
check("arith", texts(r) == ["7 512 -4 1 2 4 5 3.142 4"], texts(r))
# comparisons and logic with select
r = ok('text (0,0) "#{select(3>2,10,20)} #{select(3<=2,10,20)} #{(1==1)&&(2!=2)} #{(1==1)||(2!=2)} #{!0} #{select(0.1+0.2==0.3,1,0)}"')
check("logic", texts(r) == ["10 20 0 1 1 1"], texts(r))
# variables, user functions
r = ok('let a = 4\nb = a*2\ndef f(x,y) = x*y + a\ndef g(x) = f(x,x) - 1\ntext (0,0) "#{b} #{f(2,3)} #{g(3)}"')
check("vars/defs", texts(r) == ["8 10 12"], texts(r))
# arrays
r = ok('let a = [1,2,3,4]\nlet sq = [i*i for i in 0..4]\nlet ev = [i for i in 0..9 if i % 2 == 0]\nlet lin = linspace(0,1,5)\nlet rg = [2..8 step 3]\ntext (0,0) "#{len(a)} #{sum(a)} #{a[0]} #{a[-1]} #{sum(sq)} #{len(ev)} #{lin[2]} #{len(rg)} #{amax(sq)} #{mean(a)}"')
check("arrays", texts(r) == ["4 10 1 4 30 5 0.5 3 16 2.5"], texts(r))
# point arrays, fields, foreach, point var
r = ok('let pts = [(0,0),(1,2),(3,1)]\nlet P = (5,6)\nlet cube = [(i, i*i) for i in 0..3]\ntext (0,0) "#{pts[1].y} #{P.x+P.y} #{len(pts)} #{cube[3].y} #{pts[-1].x}"')
check("points", texts(r) == ["2 11 3 9 3"], texts(r))
r = ok('let pts = [(0,0),(1,2),(3,1)]\nrepeat p in pts { text (p.x, p.y) "#{p.x}/#{p.y}" }')
check("foreach pts", texts(r) == ["0/0", "1/2", "3/1"], texts(r))
r = ok('let a = [3,1,2]\nrepeat v in a { text (0,0) "v#{v}" }')
check("foreach nums", texts(r) == ["v3", "v1", "v2"], texts(r))
# comprehension over array
r = ok('let a = [1,2,3]\nlet b = [2*v for v in a]\nlet c = [(v, v+1) for v in a]\ntext (0,0) "#{sum(b)} #{c[2].y}"')
check("comp over array", texts(r) == ["12 4"], texts(r))
# if / else / modulo in loops
r = ok('repeat i = 0..5 { if i % 3 == 0 { text (i,0) "A#{i}" } else if i % 3 == 1 { text (i,0) "B#{i}" } else { text (i,0) "C#{i}" } }')
check("if/else", texts(r) == ["A0", "B1", "C2", "A3", "B4", "C5"], texts(r))
# loops: step, descending (empty), nested scoping
r = ok('repeat i = 0..1 step 0.5 { text (0,0) "#{i}" }\nrepeat i = 5..1 { text (0,0) "bad" }\nrepeat i = 1..2 { repeat j = 1..2 { text (0,0) "#{i*10+j}" } }')
check("loops", texts(r) == ["0", "0.5", "1", "11", "12", "21", "22"], texts(r))
# string formats
r = ok('text (0,0) "#{3.14159:.2f}|#{2.5:d}|#{1234.5:g}|#{0.000123:e}|#{-0.001:.1f}|#{255:d} a_{1} \\frac{1}{2} #"')
check("formats", texts(r) == ["3.14|3|1234.5|1.230000e-04|-0.0|255 a_{1} \\frac{1}{2} #"], texts(r))
# colour maps, mixing, hex, rgb
r = ok('line (0,0) (1,1) color=viridis(0)\nline (0,0) (1,1) color=viridis_r(0)\nline (0,0) (1,1) color=#ff8000\nline (0,0) (1,1) color=red!50\nline (0,0) (1,1) color=rgb(0.1,0.2,0.3)!50!blue')
check("colors parse", "err" not in r and "crash" not in r, r)
check("viridis(0) is dark purple", "0.267 0.004 0.329 RG" in r["ops"] or "0.267 0.005 0.329 RG" in r["ops"], r["ops"][:300])
check("viridis_r(0) is yellow", "0.992 0.906 0.145 RG" in r["ops"], r["ops"][:600])
# gradient + opacity resources
r = ok('rect (0,0) (2,1) fill=grad(red,blue) angle=30\nrect (0,0) (2,1) fill=grad(viridis)\ncircle (1,1) 1 fill=red opacity=0.5\ncircle (1,1) 1 fill=blue opacity=0.5')
kinds = sorted(set(x[0] for x in r["res"])); 
check("resources", kinds == ["g", "s"] and len(r["res"]) == 3, [x[:2] for x in r["res"]])
# style defs and with/set
r = ok('style fat = lw=2 color=red\nline (0,0) (1,1) fat\nwith lw=3 { line (0,0) (1,0) }\nset color=blue\nline (0,0) (0,1)')
check("styles", "1.993 w" in r["ops"], r["ops"][:200])
# auto bbox grows with margin and labels flag
r = ok('rect (0,0) (2,1)\nmargin 0.5')
check("bbox", abs(r["w"] - (2*28.3465+28.3465+0.4*0.99626)) < 0.5 and r["auto"] == 1, (r["w"], r["h"]))
r = ok('size 4 3\nrect (0,0) (9,9)')
check("size", abs(r["w"]-4*28.3465)<0.01 and r["auto"]==0)
# transforms
r = ok('move (1,1) { turn 90 { text (1,0) "t" } }')
check("transform label pos", abs(r["labels"][0]["rot"]-90)<1e-6 , r["labels"])
# clip
r = ok('clip rect (0,0) (1,1) { circle (0,0) 5 }\ncircle (10,10) 1')
check("clip", "W n" in r["ops"] and r["ops"].count("\nQ\n") >= 2, r["ops"][:300])
# shapes
for name, src in [("ngon","ngon (0,0) 1 5"),("star","star (0,0) 1 0.4 5 rot=0"),("spline","spline (0,0) (1,1) (2,0) (3,1)"),("splineclosed","spline (0,0) (1,1) (2,0) closed"),
                  ("arc","arc (0,0) 1 0 270 pie fill=gray"),("bezier","bezier (0,0) (1,2) (2,2) (3,0) <->"),("ellipse","ellipse (0,0) 2 1"),("rrect","rect (0,0) (3,2) r=0.4 fill=red"),
                  ("dots","dot (0,0) (1,1) r=3"),("poly","poly (0,0) (1,0) (0,1) evenodd fill=red"),("grid","grid 0 0 4 4 step=1"),("axes","axes -2 -2 2 2"),
                  ("plot","plot sin(x) from 0 to 6 area fill=blue!20"),("param","param (cos(t), sin(t)) t=0..2*pi"),("dashcustom","line (0,0) (3,0) dash=[3,1,1,1]"),
                  ("caps","line (0,0) (3,0) cap=round join=bevel dashed"),("polar","line (0,0) (2:45) +(1,0)")]:
    r = ok(src); check("shape "+name, "err" not in r and "crash" not in r and r["w"] > 0, r)
# batching: 500 same-style circles become one reusable form (or, with forms off, one fill/stroke batch)
r = ok('repeat i = 0..499 { circle (i*0.01, 0) 0.1 color=blue }')
check("circles become a form", len(r["res"]) == 1 and r["res"][0][0] == "f" and r["ops"].count("/F1 Do") == 500 and len(r["ops"]) < 20000, (len(r["res"]), len(r["ops"])))
r = ok('repeat i = 0..499 { circle (i*0.01, 0) 0.1 color=blue }', noforms=True)
check("batch", r["ops"].count(" S\n") + r["ops"].count("\nS\n") == 1, r["ops"].count("S\n"))
# precision & size sanity
r = ok('precision 3\nline (0,0) (1.23456,0)')
check("precision3", "35.0" in r["ops"] or "34.99" in r["ops"] or "35" in r["ops"])
print(f"{H.total-H.fails}/{H.total} language tests passed")
sys.exit(1 if H.fails else 0)
