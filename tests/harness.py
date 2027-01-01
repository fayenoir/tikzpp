import subprocess, sys, os, re, tempfile
BIN = os.environ.get("TPBIN", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tex", "tikzpp"))

def request(src, vars=None, files=None, sizes=None, noforms=False):
    """Build a TPQ1 request (the format tikzpp.lua sends)."""
    vars = vars or {}; files = files or {}
    b = bytearray()
    sb = src.encode()
    flags = (1 if noforms else 0) | (2 if sizes is not None else 0)
    sizes = sizes or []
    b += f"TPQ1 {len(vars)} {len(files)} {len(sizes)} {flags} {len(sb)}\n".encode()
    for k, v in vars.items():
        kind = "n" if isinstance(v, (int, float)) else "s"
        vb = (repr(float(v)) if kind == "n" else v).encode(); kb = k.encode()
        b += f"{kind} {len(kb)} {len(vb)}\n".encode() + kb + vb + b"\n"
    for k, v in files.items():
        kb = k.encode(); vb = v.encode() if isinstance(v, str) else v
        b += f"{len(kb)} {len(vb)}\n".encode() + kb + vb + b"\n"
    for z in sizes:
        b += f"{z[0]} {z[1]} {z[2]}\n".encode()
    b += sb
    return bytes(b)

def run(src, timeout=20, **kw):
    with tempfile.TemporaryDirectory() as d:
        i, o = os.path.join(d, "i.txt"), os.path.join(d, "o.txt")
        open(i, "wb").write(request(src, **kw))
        p = subprocess.run([BIN, i, o], capture_output=True, timeout=timeout)
        if p.returncode != 0:
            return {"crash": p.returncode, "stderr": p.stderr.decode(errors="replace")[:300]}
        data = open(o, "rb").read()
    return parse(data)

def parse(data):
    nl = data.index(b"\n"); head = data[:nl].decode(); pos = nl + 1
    if head.startswith("NEED"):
        return {"need": head[5:]}
    if head.startswith("ERR"):
        m = re.match(r"ERR (\d+) (.*)", head)
        return {"err": m.group(2), "line": int(m.group(1))}
    f = head.split()
    assert f[0] == "TP3", head
    w, h, auto = float(f[1]), float(f[2]), int(f[3])
    nlab, oplen, nres, wl, nmeas, ndeps, pl, needm = [int(x) for x in f[4:12]]
    ops = data[pos:pos+oplen].decode(); pos += oplen + 1
    warn = data[pos:pos+wl].decode(); pos += wl + 1
    prn = data[pos:pos+pl].decode(); pos += pl + 1
    labels = []
    for _ in range(nlab):
        e = data.index(b"\n", pos); x = data[pos:e].decode().split(); pos = e + 1
        lc, lf, lt = int(x[7]), int(x[8]), int(x[9])
        col = data[pos:pos+lc].decode(); pos += lc
        font = data[pos:pos+lf].decode(); pos += lf
        text = data[pos:pos+lt].decode(); pos += lt + 1
        labels.append({"x": float(x[0]), "y": float(x[1]), "fx": int(x[2]), "fy": int(x[3]), "rot": float(x[4]),
                       "width": float(x[5]), "meas": int(x[6]), "color": col, "font": font, "text": text,
                       "hasM": int(x[10]), "m": [float(v) for v in x[11:15]]})
    res = []
    for _ in range(nres):
        e = data.index(b"\n", pos); x = data[pos:e].decode().split(); pos = e + 1
        ln, lg, lb = int(x[1]), int(x[2]), int(x[3]); name = data[pos:pos+ln].decode(); pos += ln
        gid = data[pos:pos+lg].decode(); pos += lg
        body = data[pos:pos+lb]; pos += lb + 1
        res.append((x[0], name, body))
    meas = []
    for _ in range(nmeas):
        e = data.index(b"\n", pos); x = data[pos:e].decode().split(); pos = e + 1
        lf, lt = int(x[0]), int(x[1])
        font = data[pos:pos+lf].decode(); pos += lf
        text = data[pos:pos+lt].decode(); pos += lt + 1
        meas.append({"font": font, "text": text, "width": float(x[2])})
    deps = []
    for _ in range(ndeps):
        e = data.index(b"\n", pos); ln = int(data[pos:e]); pos = e + 1
        deps.append(data[pos:pos+ln].decode()); pos += ln + 1
    return {"w": w, "h": h, "auto": auto, "ops": ops, "warn": warn, "print": prn, "labels": labels, "res": res,
            "meas": meas, "deps": deps, "needmeasure": needm}

fails = 0; total = 0
def check(name, cond, info=""):
    global fails, total; total += 1
    if not cond: fails += 1; print("FAIL:", name, info)
def texts(r): return [l["text"] for l in r.get("labels", [])]
def ok(src, **kw): return run(src, **kw)
def err(src, **kw): return run(src, **kw).get("err")
def summary(name):
    print(f"{total - fails}/{total} {name} passed")
    sys.exit(1 if fails else 0)
