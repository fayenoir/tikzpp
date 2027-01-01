-- tikzpp.lua -- Lua side of the TikZ++ package (loaded by tikzpp.sty)
--
-- What it does, in order, for every drawing:
--   1. captures the text of the environment,
--   2. builds a request (source + \tikzppset values + files),
--   3. asks the engine (in-process library, or the program),
--      handing over include/csv files when the engine asks for them,
--      and typesetting + measuring node labels when the engine asks for sizes,
--   4. typesets the labels, builds the box and registers PDF resources.
-- Answers are cached in memory and in tikzpp-cache/ (with file dependencies).

local tp = {}
tikzpp = tp
tp.version = "0.4.1"
tp.opt = { cache = true, engine = "auto", forms = true, cachedir = "tikzpp-cache" }
tp.boxnum = tikzpp_boxnum or 0
tp.fboxnum = tikzpp_fboxnum or 0

local here = tikzpp_path or kpse.find_file("tikzpp.lua", "lua") or ""
local dir = here:match("^(.*)[/\\][^/\\]*$") or "."

local core, backend = nil, nil
local clock = os.clock
local T = { engine = 0, typeset = 0, build = 0, parse = 0, cache = 0, draws = 0, hits = 0, labhits = 0, labmiss = 0 }
function tp.report()
  texio.write_nl("term and log", string.format(
    "tikzpp: %d drawings (%d from cache) | engine %.0f ms, cache %.0f ms, parse %.0f ms, typesetting %.0f ms (%d labels typeset, %d reused), box building %.0f ms",
    T.draws, T.hits, T.engine * 1000, T.cache * 1000, T.parse * 1000, T.typeset * 1000, T.labmiss, T.labhits, T.build * 1000))
end
local buf = {}
local memcache = {}
local SP = 65781.76 -- scaled points per bp
local is_windows = os.type == "windows"

local function fail(msg, help)
  -- a normal TeX error (no Lua traceback); with nonstopmode the document carries on
  tex.error("tikzpp: " .. msg, help or { "The picture is replaced by a red box.", "Fix the drawing and compile again." })
end
local function warn(msg)
  if luatexbase and luatexbase.module_warning then
    luatexbase.module_warning("tikzpp", msg)
  else
    texio.write_nl("term and log", "tikzpp warning: " .. msg)
  end
end
local function trim(s) return (s:gsub("^%s+", ""):gsub("%s+$", "")) end

-- ------------------------------------------------------------------ backends
local core_err = nil
local function try_core()
  local ext = is_windows and "dll" or "so"
  for _, base in ipairs({ dir, "." }) do
    local path = base .. "/tikzpp_core." .. ext
    local f = io.open(path, "rb")
    if f then
      f:close()
      local open, err = package.loadlib(path, "luaopen_tikzpp_core")
      if open then
        local ok, mod = pcall(open)
        if ok and type(mod) == "table" and mod.render then
          if mod.version and mod.version ~= tp.version then
            core_err = path .. " is version " .. tostring(mod.version) .. " but tikzpp.lua is " .. tp.version
          else
            return mod
          end
        else
          core_err = path .. ": " .. (ok and "it loaded, but this LuaTeX does not export the Lua C functions it needs" or tostring(mod))
        end
      else
        core_err = path .. ": " .. tostring(err)
      end
    end
  end
  core_err = core_err or ("tikzpp_core." .. ext .. " was not found next to tikzpp.lua")
end

local function find_exe()
  local name = is_windows and "tikzpp.exe" or "tikzpp"
  local path = dir .. "/" .. name
  local f = io.open(path, "rb")
  if f then f:close(); return path end
  return "tikzpp"
end

local shell_warned = false
local function pick_backend()
  if backend then return end
  if status and status.shell_escape ~= 1 and not shell_warned then
    shell_warned = true
    warn("shell escape is off, so TikZ++ cannot start its engine. Compile with  lualatex --shell-escape  "
      .. "(TeXstudio: Options > Configure TeXstudio > Commands > LuaLaTeX: add --shell-escape)")
  end
  if tp.opt.engine ~= "exe" then core = try_core() end
  backend = core and "dll" or "exe"
  if backend == "exe" and tp.opt.engine ~= "exe" then
    -- the program starts a new process for every drawing: correct but several times slower
    warn("the in-process engine library could not be loaded (" .. tostring(core_err) ..
      "), so TikZ++ starts its program for every drawing; this is much slower. " ..
      "Rebuild with build.bat / build.sh, or run \\tikzppinfo for details")
  end
end

local function exe_render(req)
  local fin, fout = tex.jobname .. ".tpp-in", tex.jobname .. ".tpp-out"
  local w = io.open(fin, "wb")
  if not w then return nil, "cannot write " .. fin end
  w:write(req); w:close()
  os.remove(fout)
  local cmd = '"' .. find_exe() .. '" "' .. fin .. '" "' .. fout .. '"'
  if is_windows then cmd = '"' .. cmd .. '"' end
  os.execute(cmd)
  local r = io.open(fout, "rb")
  if not r then
    os.remove(fin)
    return nil, "could not run the tikzpp program. Compile with --shell-escape "
      .. "(TeXstudio: Options > Configure > Commands > LuaLaTeX) and keep tikzpp.exe next to tikzpp.lua"
  end
  local data = r:read("a")
  r:close()
  os.remove(fin); os.remove(fout)
  return data
end

function tp.info()
  pick_backend()
  texio.write_nl("term and log", "tikzpp " .. tp.version .. ": engine = "
    .. (backend == "dll" and "shared library (in-process)" or ("tikzpp program (library not loaded: " .. tostring(core_err) .. ")"))
    .. ", cache " .. (tp.opt.cache and "on" or "off")
    .. ", shape forms " .. (tp.opt.forms and "on" or "off"))
end

-- -------------------------------------------------------------- files / hashing
local filecache = {}
local function load_file(name)
  local c = filecache[name]
  if c ~= nil then return c or nil end
  local path = nil
  local f = io.open(name, "rb")
  if f then path = name; f:close() end
  if not path then path = kpse.find_file(name, "tex") or kpse.find_file(name, "other text files") end
  local data = false
  if path then
    local h = io.open(path, "rb")
    if h then data = h:read("a"); h:close() end
  end
  filecache[name] = data
  return data or nil
end

-- --------------------------------------------------------------------- values
local UNIT_CM = { cm = 1, mm = 0.1, ["in"] = 2.54, pt = 2.54 / 72.27, bp = 2.54 / 72, pc = 12 * 2.54 / 72.27,
                  sp = 2.54 / 72.27 / 65536, dd = 1238 / 1157 * 2.54 / 72.27, cc = 12 * 1238 / 1157 * 2.54 / 72.27 }
local function sp_to_cm(sp) return sp / 65536 / 72.27 * 2.54 end

local function expand(s)
  -- full expansion of s in TeX (protected), returned as text
  tex.runtoks(function()
    tex.sprint("\\protected@edef\\tikzpp@tmp{" .. s .. "}")
  end)
  return token.get_macro("tikzpp@tmp") or ""
end

-- evaluate a \tikzppset value: number, length (-> cm) or text
local function eval_value(v)
  v = trim(v)
  if v == "" then return "s", "" end
  if v:match("^[+-]?%d*%.?%d+$") or v:match("^[+-]?%d+%.?$") or v:match("^[+-]?%d*%.?%d+[eE][+-]?%d+$") then return "n", v end
  local num, unit = v:match("^([+-]?[%d.]+)%s*(%a%a)$")
  if num and UNIT_CM[unit] then return "n", tostring(tonumber(num) * UNIT_CM[unit]) end
  if v:find("\\", 1, true) or v:match("^%s*{") then
    local e = trim(expand(v))
    if e:match("^[+-]?%d*%.?%d+$") then return "n", e end
    local n2, u2 = e:match("^([+-]?[%d.]+)%s*(%a%a)$")
    if n2 and UNIT_CM[u2] then return "n", tostring(tonumber(n2) * UNIT_CM[u2]) end
    -- factor times a dimension register: 0.5\textwidth
    local factor, cs = e:match("^([+-]?[%d.]*)%s*\\([%a@]+)%s*$")
    if cs then
      local d = tex.dimen[cs]
      if d then
        local f = (factor == "" or factor == "+") and 1 or (factor == "-" and -1 or tonumber(factor))
        if f then return "n", tostring(sp_to_cm(d) * f) end
      end
      local cnt = tex.count[cs]
      if cnt then return "n", tostring(cnt) end
    end
    if e:match("^\\dimexpr") then
      tex.runtoks(function() tex.sprint("\\edef\\tikzpp@tmp{\\the\\dimexpr " .. e:gsub("^\\dimexpr", "") .. "\\relax}") end)
      local d = token.get_macro("tikzpp@tmp") or ""
      local n3, u3 = d:match("^([+-]?[%d.]+)(%a%a)$")
      if n3 and UNIT_CM[u3] then return "n", tostring(tonumber(n3) * UNIT_CM[u3]) end
    end
    return "s", e
  end
  return "s", v
end

-- "a=1, b={x, y}, c=\textwidth" -> list of {name, value}
local function split_keyvals(s)
  local out, depth, cur = {}, 0, {}
  local function flush()
    local item = table.concat(cur)
    cur = {}
    item = trim(item)
    if item == "" then return end
    local k, v = item:match("^([%w_]+)%s*=%s*(.*)$")
    if k then
      v = trim(v)
      if v:sub(1, 1) == "{" and v:sub(-1) == "}" then v = v:sub(2, -2) end
      out[#out + 1] = { k, v }
    else
      out[#out + 1] = { item, "1" }
    end
  end
  for i = 1, #s do
    local c = s:sub(i, i)
    if c == "{" then depth = depth + 1 elseif c == "}" then depth = depth - 1 end
    if c == "," and depth == 0 then flush() else cur[#cur + 1] = c end
  end
  flush()
  return out
end

local RESERVED_OPTS = { baseline = true, nocache = true, alt = true, steps = true }
local function collect_vars(optstr)
  local vars, order, popts = {}, {}, {}
  local function put(k, kind, v)
    if vars[k] == nil then order[#order + 1] = k end
    vars[k] = { kind, v }
  end
  -- built-in page dimensions (cm)
  put("textwidth", "n", tostring(sp_to_cm(tex.dimen.textwidth)))
  put("linewidth", "n", tostring(sp_to_cm(tex.dimen.linewidth)))
  put("columnwidth", "n", tostring(sp_to_cm(tex.dimen.columnwidth)))
  put("textheight", "n", tostring(sp_to_cm(tex.dimen.textheight)))
  -- inside Beamer the drawing is typeset once per overlay: `slide` is the overlay number, so
  -- `step 2 { ... }` (or `if slide >= 2`) shows things from the second overlay on
  local okc, sl = pcall(function() return tex.count["beamer@slideinframe"] end)
  if okc and type(sl) == "number" and sl > 0 then put("slide", "n", tostring(sl)) end
  local set = token.get_macro("tikzpp@vars") or ""
  for _, kv in ipairs(split_keyvals(set)) do
    local kind, v = eval_value(kv[2])
    put(kv[1], kind, v)
  end
  if optstr and optstr ~= "" then
    for _, kv in ipairs(split_keyvals(optstr)) do
      if RESERVED_OPTS[kv[1]] then popts[kv[1]] = kv[2]
      else
        local kind, v = eval_value(kv[2])
        put(kv[1], kind, v)
      end
    end
  end
  return vars, order, popts
end

-- ----------------------------------------------------------------- requests
local function build_request(src, vars, order, files, sizes)
  local parts = {}
  local nv, nf, ns = 0, 0, sizes and #sizes or 0
  local flags = (tp.opt.forms and 0 or 1) + (sizes and 2 or 0)
  local vstr = {}
  for _, k in ipairs(order) do
    local v = vars[k]
    vstr[#vstr + 1] = string.format("%s %d %d\n%s%s\n", v[1], #k, #v[2], k, v[2])
    nv = nv + 1
  end
  local fnames = {}
  for name in pairs(files) do fnames[#fnames + 1] = name end
  table.sort(fnames)
  local fstr = {}
  for _, name in ipairs(fnames) do
    local d = files[name]
    fstr[#fstr + 1] = string.format("%d %d\n%s%s\n", #name, #d, name, d)
    nf = nf + 1
  end
  local sstr = {}
  if sizes then
    for i, z in ipairs(sizes) do sstr[i] = string.format("%.4f %.4f %.4f\n", z[1], z[2], z[3]) end
  end
  local head = string.format("TPQ1 %d %d %d %d %d\n", nv, nf, ns, flags, #src)
  local req = head .. table.concat(vstr) .. table.concat(fstr) .. table.concat(sstr) .. src
  -- cache key: everything except the file contents (those are checked as dependencies)
  local key = md5.sumhexa(tp.version .. "\0" .. head .. table.concat(vstr) .. table.concat(sstr) .. src)
  return req, key
end

-- ------------------------------------------------------------------ cache
local function cachepath(key) return tp.opt.cachedir .. "/" .. key .. ".tp" end
local function deps_ok(manifest)
  for line in manifest:gmatch("[^\n]+") do
    local name, h = line:match("^(.-)\t(%x+)$")
    if not name then return false end
    local d = load_file(name)
    if not d or md5.sumhexa(d) ~= h then return false end
  end
  return true
end
local function read_cache(key)
  local f = io.open(cachepath(key), "rb")
  if not f then return nil end
  local d = f:read("a")
  f:close()
  if not d then return nil end
  local n = d:match("^TPC1 (%d+)\n")
  if not n then return nil end
  local pos = #("TPC1 " .. n .. "\n") + 1
  local manifest = d:sub(pos, pos + tonumber(n) - 1)
  local ans = d:sub(pos + tonumber(n))
  if ans:sub(1, 3) ~= "TP3" then return nil end
  if not deps_ok(manifest) then return nil end
  return ans
end
local function write_cache(key, ans, deps)
  lfs.mkdir(tp.opt.cachedir)
  local manifest = {}
  for _, name in ipairs(deps) do
    local d = load_file(name)
    if d then manifest[#manifest + 1] = name .. "\t" .. md5.sumhexa(d) .. "\n" end
  end
  local m = table.concat(manifest)
  local tmp = cachepath(key) .. ".tmp"
  local f = io.open(tmp, "wb")
  if not f then return end
  f:write("TPC1 ", #m, "\n", m, ans)
  f:close()
  os.remove(cachepath(key))
  os.rename(tmp, cachepath(key))
end

-- ------------------------------------------------------------------ parsing
local function parse(data)
  local nl = data:find("\n", 1, true)
  if not nl then return nil, "empty answer from the engine" end
  local head = data:sub(1, nl - 1)
  local need = head:match("^NEED (.*)$")
  if need then return { need = need } end
  local ln, msg = head:match("^ERR (%d+) (.*)$")
  if ln then
    if tonumber(ln) > 0 then
      local file, rest = msg:match("^([^:]-%.%w+): (.*)$")
      if file then return nil, file .. ", line " .. ln .. ": " .. rest end
      return nil, "line " .. ln .. ": " .. msg
    end
    return nil, msg
  end
  local f = {}
  for w in head:gmatch("%S+") do f[#f + 1] = w end
  if f[1] ~= "TP3" or #f < 12 then return nil, "unreadable answer from the engine" end
  local nlab, oplen, nres, wl, nmeas, ndeps, pl, needm =
    tonumber(f[5]), tonumber(f[6]), tonumber(f[7]), tonumber(f[8]), tonumber(f[9]), tonumber(f[10]), tonumber(f[11]), tonumber(f[12])
  local pos = nl + 1
  local res = { w = tonumber(f[2]), h = tonumber(f[3]), auto = f[4] == "1", labels = {}, res = {}, meas = {}, deps = {},
                needmeasure = needm == 1 }
  res.ops = data:sub(pos, pos + oplen - 1); pos = pos + oplen + 1
  res.warn = data:sub(pos, pos + wl - 1); pos = pos + wl + 1
  res.print = data:sub(pos, pos + pl - 1); pos = pos + pl + 1
  for i = 1, nlab do
    local e = data:find("\n", pos, true)
    local x, y, fx, fy, rot, width, meas, lc, lf, lt, hm, m1, m2, m3, m4 =
      data:sub(pos, e - 1):match("^(%S+) (%S+) (%-?%d+) (%-?%d+) (%S+) (%S+) (%-?%d+) (%d+) (%d+) (%d+) (%d) (%S+) (%S+) (%S+) (%S+)$")
    if not x then return nil, "unreadable label data" end
    pos = e + 1
    lc, lf, lt = tonumber(lc), tonumber(lf), tonumber(lt)
    local L = { x = tonumber(x), y = tonumber(y), fx = tonumber(fx), fy = tonumber(fy), rot = tonumber(rot),
                width = tonumber(width), meas = tonumber(meas) }
    if hm == "1" then L.m = { tonumber(m1), tonumber(m2), tonumber(m3), tonumber(m4) } end
    L.color = data:sub(pos, pos + lc - 1); pos = pos + lc
    L.font = data:sub(pos, pos + lf - 1); pos = pos + lf
    L.text = data:sub(pos, pos + lt - 1); pos = pos + lt + 1
    res.labels[i] = L
  end
  for i = 1, nres do
    local e = data:find("\n", pos, true)
    local kind, nn, gn, bn = data:sub(pos, e - 1):match("^(%a) (%d+) (%d+) (%d+)$")
    if not kind then return nil, "unreadable resource data" end
    pos = e + 1
    nn, gn, bn = tonumber(nn), tonumber(gn), tonumber(bn)
    local r = { kind = kind, name = data:sub(pos, pos + nn - 1) }
    pos = pos + nn
    r.gid = data:sub(pos, pos + gn - 1); pos = pos + gn
    r.body = data:sub(pos, pos + bn - 1); pos = pos + bn + 1
    res.res[i] = r
  end
  for i = 1, nmeas do
    local e = data:find("\n", pos, true)
    local lf, lt, w = data:sub(pos, e - 1):match("^(%d+) (%d+) (%S+)$")
    if not lf then return nil, "unreadable measurement data" end
    pos = e + 1
    lf, lt = tonumber(lf), tonumber(lt)
    local M = { width = tonumber(w) }
    M.font = data:sub(pos, pos + lf - 1); pos = pos + lf
    M.text = data:sub(pos, pos + lt - 1); pos = pos + lt + 1
    res.meas[i] = M
  end
  for i = 1, ndeps do
    local e = data:find("\n", pos, true)
    local n = tonumber(data:sub(pos, e - 1))
    pos = e + 1
    res.deps[i] = data:sub(pos, pos + n - 1); pos = pos + n + 1
  end
  return res
end

-- ----------------------------------------------------------- label typesetting
local function tex_escape(s)
  return (s:gsub("[\\{}$&#^_~%%]", {
    ["\\"] = "\\textbackslash{}", ["{"] = "\\{", ["}"] = "\\}", ["$"] = "\\$", ["&"] = "\\&", ["#"] = "\\#",
    ["^"] = "\\^{}", ["_"] = "\\_", ["~"] = "\\~{}", ["%"] = "\\%" }))
end

local function label_tex(L, width)
  local txt = L.text
  if width and width > 0 then
    txt = string.format("\\parbox[c]{%.3fbp}{\\centering %s %s}", width, L.font or "", txt)
  else
    if txt:find("\\\\", 1, true) then txt = "\\shortstack[c]{" .. txt .. "}" end
    txt = (L.font or "") .. " " .. txt
  end
  if L.color and L.color ~= "" then txt = "\\textcolor[rgb]{" .. L.color .. "}{" .. txt .. "}" end
  return txt
end

-- typeset one label into a box. Boxes are cached for the whole document, keyed by the
-- current TeX font and the label source, so a tick label such as $0.5$ is typeset once and
-- shared by every drawing (the old cache lived for one drawing only).
local doc_memo, doc_memo_n, DOC_MEMO_MAX = {}, 0, 6000

-- PDF text string (UTF-16BE hex) for alternative text. Plain arithmetic only (no utf8 library, no bit operators),
-- so it also loads on a LuaTeX built on Lua 5.2.
local function pdf_text_string(s)
  local out = { "<FEFF" }
  local i, n = 1, #s
  local function cont(k) return ((s:byte(k) or 128) % 64) end
  while i <= n do
    local b = s:byte(i)
    local c, len
    if b < 0x80 then c, len = b, 1
    elseif b >= 0xF0 then c, len = (b % 8) * 262144 + cont(i + 1) * 4096 + cont(i + 2) * 64 + cont(i + 3), 4
    elseif b >= 0xE0 then c, len = (b % 16) * 4096 + cont(i + 1) * 64 + cont(i + 2), 3
    elseif b >= 0xC0 then c, len = (b % 32) * 64 + cont(i + 1), 2
    else c, len = 0xFFFD, 1 end
    i = i + len
    if c >= 0x10000 then
      c = c - 0x10000
      out[#out + 1] = string.format("%04X%04X", 0xD800 + math.floor(c / 1024), 0xDC00 + c % 1024)
    else
      out[#out + 1] = string.format("%04X", c)
    end
  end
  out[#out + 1] = ">"
  return table.concat(out)
end

-- a picture label ("\1P<w>|<h>|<alt>|<file>", sizes in bp): the file is loaded by LuaTeX itself, so
-- PNG transparency and 16-bit / true colour, JPEG and PDF pages all work
local function picture_box(L)
  local w, h, alt, file = L.text:match("^\1P([%d%.]+)|([%d%.]+)|(.-)|(.*)$")
  if not file then return nil, "bad picture label" end
  local path = kpse.find_file(file, "graphic/figure") or kpse.find_file(file) or file
  if not lfs.attributes(path) then return nil, "cannot find the picture '" .. file .. "'" end
  local spec = { filename = path, width = tex.sp(w .. "bp") }
  if tonumber(h) > 0 then spec.height = tex.sp(h .. "bp") end
  local ok, im = pcall(img.scan, spec)
  if not ok or not im then return nil, "LuaTeX cannot read the picture '" .. file .. "' (" .. tostring(im) .. ")" end
  local list = { img.node(im) }
  if alt ~= "" then
    local b = node.new("whatsit", "pdf_literal")
    b.mode = 2
    b.data = "/Figure <</Alt " .. pdf_text_string(alt) .. ">> BDC"
    local e = node.new("whatsit", "pdf_literal")
    e.mode = 2
    e.data = "EMC"
    list = { b, list[1], e }
  end
  for i = 1, #list - 1 do list[i].next = list[i + 1]; list[i + 1].prev = list[i] end
  local hb = node.hpack(list[1])
  return hb
end

local function typeset(L, width, _unused)
  if L.text:sub(1, 2) == "\1P" then
    local key = "\0pic\0" .. L.text
    local hit = doc_memo[key]
    if not hit then
      local b, err = picture_box(L)
      if not b then
        tex.sprint("\\typeout{tikzpp: " .. tostring(err):gsub("[{}\\%%]", " ") .. "}")
        b = node.hpack(node.new("kern"))
      end
      hit = { box = b, w = b.width / SP, h = b.height / SP, d = b.depth / SP }
      doc_memo[key] = hit
      doc_memo_n = doc_memo_n + 1
    end
    return node.copy(hit.box), hit
  end
  local src = label_tex(L, width)
  local key = tostring(font.current()) .. "\0" .. src
  local hit = doc_memo[key]
  if hit then
    T.labhits = T.labhits + 1
    return node.copy(hit.box), hit
  end
  local t0 = clock()
  tex.runtoks(function() tex.sprint("\\setbox" .. tp.boxnum .. "\\hbox{" .. src .. "}") end)
  local b = node.copy(tex.getbox(tp.boxnum))
  tex.setbox(tp.boxnum, nil)
  local entry = { box = b, w = b.width / SP, h = b.height / SP, d = b.depth / SP }
  if doc_memo_n >= DOC_MEMO_MAX then  -- keep memory bounded on enormous documents
    for _, e in pairs(doc_memo) do node.flush_list(e.box) end
    doc_memo, doc_memo_n = {}, 0
  end
  doc_memo[key] = entry
  doc_memo_n = doc_memo_n + 1
  T.labmiss = T.labmiss + 1
  T.typeset = T.typeset + (clock() - t0)
  return node.copy(b), entry
end

-- ---------------------------------------------------------------- resources
local registered = {}
local function resource_string(list)
  local ext, shd, xo = {}, {}, {}
  for _, r in ipairs(list) do
    local n = registered[r.gid]
    if not n then
      if r.kind == "f" or r.kind == "i" or r.kind == "m" then
        local attr, data = r.body:match("^([^\n]*)\n(.*)$")
        n = pdf.immediateobj("stream", data, attr)
      else
        n = pdf.immediateobj(r.body)
      end
      registered[r.gid] = n
    end
    local entry = "/" .. r.name .. " " .. n .. " 0 R"
    if r.kind == "g" then ext[#ext + 1] = entry
    elseif r.kind == "s" or r.kind == "m" then shd[#shd + 1] = entry
    else xo[#xo + 1] = entry end
  end
  local s = ""
  if #ext > 0 then s = s .. "/ExtGState << " .. table.concat(ext, " ") .. " >> " end
  if #shd > 0 then s = s .. "/Shading << " .. table.concat(shd, " ") .. " >> " end
  if #xo > 0 then s = s .. "/XObject << " .. table.concat(xo, " ") .. " >> " end
  return s
end
local function place_as_form(box, list)
  local fb = tp.fboxnum
  tex.setbox(fb, box)
  tex.runtoks(function()
    tex.sprint("\\saveboxresource resources{" .. resource_string(list) .. "}" .. fb .. " ")
  end)
  tex.runtoks(function() tex.sprint("\\expandafter\\edef\\csname tikzpp@idx\\endcsname{\\the\\lastsavedboxresourceindex}") end)
  local idx = token.get_macro("tikzpp@idx")
  tex.setbox(fb, nil)
  tex.sprint("\\useboxresource " .. idx .. "\\relax ")
end

-- ------------------------------------------------------------------- capture
local function capture(line)
  local pre, post = line:match("^(.-)\\end%s*{tikzpp}(.*)$")
  if pre then
    if pre:match("%S") then buf[#buf + 1] = pre end
    luatexbase.remove_from_callback("process_input_buffer", "tikzpp.capture")
    return "\\end{tikzpp}" .. post
  end
  buf[#buf + 1] = line
  return "%"
end

local envopts = ""
function tp.begin()
  buf = {}
  envopts = ""
  pcall(luatexbase.remove_from_callback, "process_input_buffer", "tikzpp.capture")
  luatexbase.add_to_callback("process_input_buffer", capture, "tikzpp.capture")
end
function tp.options(s) envopts = s or "" end
-- package options that are not plain keywords: cachedir=folder
function tp.option(s)
  local k, v = s:match("^(%w+)=(.+)$")
  if k == "cachedir" then tp.opt.cachedir = v
  else warn("unknown package option '" .. s .. "'") end
end

-- ----------------------------------------------------------------- label boxes
local function round(x) return math.floor(x + 0.5) end
local function label_extent(L, w, h, d)
  local lft = -w * L.fx / 100
  local bot = -(h + d) * L.fy / 100
  local rgt, top = lft + w, bot + h + d
  local c, s = 1, 0
  if L.rot ~= 0 then
    local a = math.rad(L.rot)
    c, s = math.cos(a), math.sin(a)
  end
  local ma, mb, mc, md = c, s, -s, c
  if L.m then ma, mb, mc, md = L.m[1], L.m[2], L.m[3], L.m[4] end
  local x0, y0, x1, y1 = math.huge, math.huge, -math.huge, -math.huge
  for _, p in ipairs({ { lft, bot }, { rgt, bot }, { rgt, top }, { lft, top } }) do
    local x = L.x + p[1] * ma + p[2] * mc
    local y = L.y + p[1] * mb + p[2] * md
    if x < x0 then x0 = x end
    if x > x1 then x1 = x end
    if y < y0 then y0 = y end
    if y > y1 then y1 = y end
  end
  return x0, y0, x1, y1
end
local function lit(data)
  local n = node.new("whatsit", "pdf_literal")
  n.mode = 0
  n.data = data
  return n
end
local function link(list)
  for i = 1, #list - 1 do
    list[i].next = list[i + 1]
    list[i + 1].prev = list[i]
  end
  return list[1]
end

local function build(res, memo, popts)
  local W, H = res.w, res.h
  local items = {}
  local alt = popts and popts.alt
  for _, L in ipairs(res.labels) do
    if L.text:sub(1, 2) == "\1A" then
      alt = alt or L.text:sub(3)  -- the "alt" statement: alternative text for the whole drawing
    else
      local b, e = typeset(L, L.width > 0 and L.width or nil, memo)
      items[#items + 1] = { box = b, w = e.w, h = e.h, d = e.d, L = L }
    end
  end
  local sx, sy = 0, 0
  if res.auto and #items > 0 then
    local x0, y0, x1, y1 = 0, 0, W, H
    for _, it in ipairs(items) do
      local a, b2, c, d2 = label_extent(it.L, it.w, it.h, it.d)
      if a < x0 then x0 = a end
      if b2 < y0 then y0 = b2 end
      if c > x1 then x1 = c end
      if d2 > y1 then y1 = d2 end
    end
    sx, sy = -x0, -y0
    W, H = x1 - x0, y1 - y0
  end
  if W > 16000 or H > 16000 then
    for _, it in ipairs(items) do node.flush_list(it.box) end
    return nil, "the picture is larger than 16000bp; use size or view"
  end
  local ops = res.ops
  if sx ~= 0 or sy ~= 0 then
    ops = string.format("q 1 0 0 1 %.2f %.2f cm\n%sQ\n", sx, sy, ops)
  end
  local children = { lit(ops) }
  if alt and alt ~= "" then
    local b = node.new("whatsit", "pdf_literal")
    b.mode = 2
    b.data = "/Figure <</Alt " .. pdf_text_string(alt) .. ">> BDC"
    table.insert(children, 1, b)
  end
  for _, it in ipairs(items) do
    local L, b = it.L, it.box
    local xsp, ysp = (L.x + sx) * SP, (L.y + sy) * SP
    local wsp, hsp, dsp = b.width, b.height, b.depth
    local wrap = node.new("hlist")
    wrap.dir = "TLT"
    wrap.width, wrap.height, wrap.depth = 0, 0, 0
    if L.rot == 0 and not L.m then
      local k = node.new("kern")
      k.kern = round(xsp - wsp * L.fx / 100)
      b.shift = -round(ysp + dsp - (hsp + dsp) * L.fy / 100)
      wrap.head = link({ k, b })
    else
      local a = math.rad(L.rot)
      local c, s = math.cos(a), math.sin(a)
      local mdata = string.format("%.5f %.5f %.5f %.5f", c, s, -s, c)
      if L.m then mdata = string.format("%.5f %.5f %.5f %.5f", L.m[1], L.m[2], L.m[3], L.m[4]) end
      local k0 = node.new("kern")
      k0.kern = round(xsp)
      local k = node.new("kern")
      k.kern = round(-wsp * L.fx / 100)
      b.shift = -round(dsp - (hsp + dsp) * L.fy / 100)
      wrap.shift = -round(ysp)
      -- rotate about the current point with real save / setmatrix / restore whatsits
      -- (paired origin-mode literals leave a stray translation behind)
      local sv = node.new("whatsit", "pdf_save")
      local sm = node.new("whatsit", "pdf_setmatrix")
      sm.data = mdata
      local rs = node.new("whatsit", "pdf_restore")
      -- the kern and box sit in a zero-width box so the position at "restore" equals the one at "save"
      local inner = node.new("hlist")
      inner.dir = "TLT"
      inner.width, inner.height, inner.depth = 0, 0, 0
      inner.head = link({ k, b })
      wrap.head = link({ k0, sv, sm, inner, rs })
    end
    children[#children + 1] = wrap
  end
  if alt and alt ~= "" then
    local e = node.new("whatsit", "pdf_literal")
    e.mode = 2
    e.data = "EMC"
    children[#children + 1] = e
  end
  local box = node.new("hlist")
  box.dir = "TLT"
  box.width, box.height, box.depth = round(W * SP), round(H * SP), 0
  box.head = link(children)
  local bl = popts and popts.baseline and tonumber(popts.baseline)
  if bl then
    local d = round(bl * 28.3465 * SP)
    box.depth = d
    box.height = box.height - d
  end
  return box
end

-- -------------------------------------------------------------- engine calls
local function call_engine(req)
  pick_backend()
  local t0 = clock()
  local a, e
  if backend == "dll" then a = core.render(req) else a, e = exe_render(req) end
  T.engine = T.engine + (clock() - t0)
  return a, e
end

-- measure the node labels the engine reported -> sizes {w, h, d} in bp
local function measure(meas, memo)
  local sizes = {}
  for i, M in ipairs(meas) do
    if M.text == "" then
      sizes[i] = { 0, 0, 0 }
    else
      local L = { text = M.text, font = M.font, color = "" }
      local b, e = typeset(L, M.width > 0 and M.width or nil, memo)
      node.flush_list(b)
      sizes[i] = { e.w, e.h, e.d }
    end
  end
  return sizes
end

local function solve(src, vars, order, memo)
  local files, sizes = {}, nil
  for _ = 1, 60 do
    local req, key = build_request(src, vars, order, files, sizes)
    local ck = key
    local hit = memcache[ck]
    local res, err
    if hit then
      res = hit
      T.hits = T.hits + 1
    else
      local t0 = clock()
      local ans = tp.opt.cache and read_cache(ck) or nil
      T.cache = T.cache + (clock() - t0)
      local fromdisk = ans ~= nil
      if fromdisk then T.hits = T.hits + 1 end
      if not ans then
        local e
        ans, e = call_engine(req)
        if not ans then return nil, e end
      end
      local t1 = clock()
      res, err = parse(ans)
      T.parse = T.parse + (clock() - t1)
      if not res then return nil, err end
      if res.need then
        local name = res.need
        local d = load_file(name)
        if not d then return nil, "cannot find the file '" .. name .. "' (looked in the current folder and the TeX search path)" end
        files[name] = d
        res = nil
      else
        if tp.opt.cache and not fromdisk then
          -- engine answers that took real work (or need the program) are worth keeping on disk
          write_cache(ck, ans, res.deps)
        end
        memcache[ck] = res
      end
    end
    if res then
      if res.needmeasure and not sizes then
        sizes = measure(res.meas, memo)
      else
        return res
      end
    end
  end
  return nil, "too many include/measure rounds"
end

local function draw(src, optstr)
  T.draws = T.draws + 1
  local vars, order, popts = collect_vars(optstr)
  local memo = {}
  local res, err = solve(src, vars, order, memo)
  local box, bad
  if res then
    if res.print ~= "" then texio.write_nl("log", "tikzpp: " .. res.print:gsub("\n$", ""):gsub("\n", "\ntikzpp: ")) end
    if res.warn ~= "" then warn(res.warn) end
    local t2 = clock()
    box, bad = build(res, memo, popts)
    T.build = T.build + (clock() - t2)
    err = err or bad
  end
  if not box then
    -- keep the page layout stable and show the problem in the PDF, then report it
    local msg = tex_escape(tostring(err or "unknown error"))
    tex.runtoks(function()
      tex.sprint("\\setbox" .. tp.boxnum .. "\\hbox{\\fbox{\\parbox{0.9\\linewidth}{\\color[rgb]{0.8,0,0}\\footnotesize\\ttfamily TikZ++ error: "
        .. msg .. "}}}")
    end)
    local eb = node.copy(tex.getbox(tp.boxnum))
    tex.setbox(tp.boxnum, nil)
    node.write(eb)
    fail((res and "" or "in the drawing, ") .. tostring(err or "unknown error"))
    return
  end
  if #res.res == 0 then node.write(box) else place_as_form(box, res.res) end
end

function tp.flush()
  local src = table.concat(buf, "\n")
  buf = {}
  local o = envopts
  envopts = ""
  -- steps=N: tell Beamer the frame needs N overlays even if no \only<..> mentions them
  local n = o:match("steps%s*=%s*(%d+)")
  if n then tex.sprint("\\tikzppsteps{" .. n .. "}") end
  draw(src, o)
end

-- \tikzppfile[options]{file.fd}: draw an external file
function tp.drawfile(name, optstr)
  draw('include "' .. name .. '"', optstr)
end

function tp.clearcache()
  for f in lfs.dir(tp.opt.cachedir) do
    if f:match("%.tp$") then os.remove(tp.opt.cachedir .. "/" .. f) end
  end
  memcache = {}
end

return tp
