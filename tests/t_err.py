import harness as H
from harness import *
cases = [
 ('line (0,0) (1,1)\ncircle (1,1) 2 fil=red', "unknown option 'fil'", 2),
 ('foo 3', "unknown command 'foo'", 1),
 ('circle (0,0) b', "unknown option or name 'b'", 1),
 ('let a = [1,2]\ntext (0,0) "#{a[5]}"', "out of range", 2),
 ('let a = [1,2]\ntext (0,0) "#{a}"', "needs an index", 2),
 ('let a = [(1,2)]\ntext (0,0) "#{a[0]}"', "is a point", 2),
 ('text (0,0) "#{1+}"', "expected a number", 1),
 ('text (0,0) "#{1+2"', "missing '}'", 1),
 ('line (0,0) (1,1', "expected ')'", 1),
 ('repeat i = 0..3 {\n line (0,0) (1,1)', "missing '}'", 2),
 ('}', "unexpected '}'", 1),
 ('else { }', "'else' without", 1),
 ('plot sin(x) 0 to 1', "expected 'from'", 1),
 ('circle (0,0) 1 color=nosuch', "unknown colour", 1),
 ('circle (0,0) 1 color=viridis', "needs a value", 1),
 ('line (0,0) (1,1) fill=grad(red)', "two or more colours", 1),
 ('line (0,0) (1,1) color=grad(red,blue)', "fill only", 1),
 ('repeat i = 0..9 step 0 { }', "step must not be 0", 1),
 ('repeat i = 0..1e9 { }', "too many iterations", 1),
 ('text (0,0) "x" above=1', "unknown option 'above'", 1),
 ('def sin(x) = x', "cannot define function", 1),
 ('def f(x) = f(x)', "unknown function 'f'", 1),
 ('let a = 1\nlet a = [1]\nline (0,0) a', "unknown option or name 'a'", 3),
 ('line (0,0) (1,1) cap=weird', "bad value", 1),
 ('unit 3', "needs a unit", 1),
 ('unit 1furlong', "unknown unit", 1),
 ('clip line (0,0) (1,1) { }', "clip needs a shape", 1),
 ('text (0,0) "a" "b"', "unexpected", 1),
 ('text "a"', "needs one point", 1),
 ('"abc', "unterminated string", 1),
 ('line (0,0) (1,1) @', "unexpected character", 1),
 ('circle (0,0) 1 color=#12', "bad hex", 1),
 ('let x = 1/0\ncircle (0,0) x', None, None),
 ('line (0,0) (1/0, 2)', None, None),
 ('plot 1/x from -1 to 1', None, None),
 ('plot tan(x) from -6 to 6 ymin=-5 ymax=5', None, None),
 ('arc (0,0) 1 0 1e12', None, None),
 ('zoom 0 { circle (0,0) 1 }', None, None),
 ('turn 1e300 { line (0,0) (1,1) }', None, None),
 ('circle (0,0) 1e300', None, None),
 ('repeat i = 0..10 { repeat j = 0..10 { repeat k = 0..10 { dot (i,j) } } }', None, None),
 ('def f(a) = a+1\ntext (0,0) "#{f(1,2)}"', "takes 1 argument", 2),
 ('let a = [1,2,3]\ntext (0,0) "#{sum(b)}"', "is not an array", 2),
]
for src, want, line in cases:
    r = run(src)
    if want is None:
        H.check("no crash: "+src[:40].replace("\n","\\n"), "crash" not in r and "err" not in r, r)
    else:
        H.check("error '"+want+"'", "err" in r and want in r["err"] and (line is None or r["line"]==line), r)
# deep nesting must give an error, not a stack overflow
r = run("line (0,0) (" + "("*5000 + "1" + ")"*5000 + ",1)")
H.check("deep parens", "err" in r or "ops" in r, r)
r = run("let a = " + "-"*100000 + "1")
H.check("deep unary", "err" in r, str(r)[:100])
r = run("if 1 { "*200 + "dot (0,0)" + " }"*200)
H.check("deep blocks", "err" in r and "nested" in r["err"], str(r)[:100])
r = run("let a = [i for i in 0..30000000]")
H.check("huge array refused", "err" in r, str(r)[:100])
r = run("repeat i = 0..40000000 { dot (0,0) }")
H.check("work limit", "err" in r, str(r)[:100])
r = run("text (0,0) \"" + "x"*1000000 + "\"")
H.check("long string", "labels" in r)
# non-finite handling: nothing NaN/inf may reach the PDF
r = run('line (0,0) (1/0, 2)\ncircle (0,0) 1e300\nplot 1/x from -1 to 1\nrect (0,0) (1,1)')
H.check("no nan in ops", "nan" not in r["ops"].lower() and "inf" not in r["ops"].lower(), r["ops"][:200])
H.check("warn on skipped", "skipped" in r["warn"], r["warn"])
print(f"{H.total-H.fails}/{H.total} error/robustness tests passed")
import sys; sys.exit(1 if H.fails else 0)
