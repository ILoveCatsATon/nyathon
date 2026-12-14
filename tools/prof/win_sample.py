"""Sampling profiler for a Windows x64 exe that has symbols (Nyathon built with -g, not stripped).

Usage (from the repo root, nothing else may be using the CPU):
    py -3 tools/prof/win_sample.py build/nyathon.exe bench/fib.nya [TOPN]

Runs the program with stdin from the null device and no window, then prints a Markdown table of
the TOPN (default 10) functions by self time. It suspends the interpreter thread about every
0.5 ms (a real period near 3 ms), reads its instruction pointer, and looks the address up in
`nm -n` output (nm must be on PATH, as with MSYS2 UCRT64 gcc). It exists because gprof samples
only the thread that started it, and the interpreter runs on its own big-stack thread.

Known limits: no inline-frame resolution, so inlined helpers are charged to their callers;
.cold/.part clones show as separate names; a ~3 ms real period can alias with periodic work such
as GC. Warm-up sweeps (all threads) only choose the hot thread and count nothing; after that only
the hot thread is sampled. The table is % of exe samples; the header also gives the exe share of ALL
samples, and samples outside the exe are attributed to a module (EnumProcessModulesEx) and, for
exported names, to the nearest preceding export read from the DLL on disk (no PDB: internal ntdll
functions show as the previous export, so read symbol names as 'at or after'). Standard library only.
"""
import ctypes, ctypes.wintypes as W, subprocess, sys, time, bisect, collections, os, struct
k = ctypes.WinDLL("kernel32", use_last_error=True)
if len(sys.argv) < 3:
    sys.exit("usage: py -3 tools/prof/win_sample.py EXE PROGRAM.nya [TOPN]")
exe = os.path.abspath(sys.argv[1]); prog = sys.argv[2]
for n, rt in (("OpenThread", W.HANDLE), ("SuspendThread", W.DWORD), ("ResumeThread", W.DWORD),
              ("GetThreadContext", W.BOOL), ("CreateToolhelp32Snapshot", W.HANDLE),
              ("CloseHandle", W.BOOL), ("GetExitCodeProcess", W.BOOL)):
    getattr(k, n).restype = rt
k.OpenThread.argtypes = [W.DWORD, W.BOOL, W.DWORD]
k.SuspendThread.argtypes = [W.HANDLE]; k.ResumeThread.argtypes = [W.HANDLE]
k.GetThreadContext.argtypes = [W.HANDLE, ctypes.c_void_p]
k.Thread32First.argtypes=k.Thread32Next.argtypes=[W.HANDLE, ctypes.c_void_p]
k.Module32FirstW.argtypes=[W.HANDLE, ctypes.c_void_p]
k.CloseHandle.argtypes = [W.HANDLE]
k.CreateToolhelp32Snapshot.argtypes = [W.DWORD, W.DWORD]
class TE(ctypes.Structure):
    _fields_ = [("dwSize", W.DWORD), ("cntUsage", W.DWORD), ("th32ThreadID", W.DWORD),
                ("th32OwnerProcessID", W.DWORD), ("tpBasePri", W.LONG), ("tpDeltaPri", W.LONG), ("dwFlags", W.DWORD)]
class ME(ctypes.Structure):
    _fields_ = [("dwSize", W.DWORD), ("th32ModuleID", W.DWORD), ("th32ProcessID", W.DWORD), ("GlblcntUsage", W.DWORD),
                ("ProccntUsage", W.DWORD), ("modBaseAddr", ctypes.c_void_p), ("modBaseSize", W.DWORD),
                ("hModule", W.HANDLE), ("szModule", ctypes.c_wchar * 256), ("szExePath", ctypes.c_wchar * 260)]
ps = ctypes.WinDLL("psapi", use_last_error=True)
ps.EnumProcessModulesEx.argtypes = [ctypes.c_void_p, ctypes.c_void_p, W.DWORD, ctypes.c_void_p, W.DWORD]
ps.GetModuleFileNameExW.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_wchar_p, W.DWORD]
class MI(ctypes.Structure):
    _fields_ = [("base", ctypes.c_void_p), ("size", W.DWORD), ("entry", ctypes.c_void_p)]
ps.GetModuleInformation.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, W.DWORD]
mods = {}  # base -> (size, path); union over refreshes, DLLs loaded late are still seen
def refresh_mods(ph):
    arr = (ctypes.c_void_p * 1024)(); need = W.DWORD()
    if not ps.EnumProcessModulesEx(ph, arr, ctypes.sizeof(arr), ctypes.byref(need), 3):
        if not mods: print("warning: module enumeration failed; outside samples will be unattributed", file=sys.stderr)
        return
    for i in range(min(need.value // 8, 1024)):
        mi = MI(); nm_ = ctypes.create_unicode_buffer(520)
        if ps.GetModuleInformation(ph, arr[i], ctypes.byref(mi), ctypes.sizeof(mi)) and ps.GetModuleFileNameExW(ph, arr[i], nm_, 520):
            mods[mi.base] = (mi.size, nm_.value)
def exports(path):  # any parse failure (odd/truncated/PE32 DLL) falls back to module+rva only
    try: return _exports(path)
    except Exception: return []
def _exports(path):  # sorted [(rva, name)] from the PE export table on disk
    d = open(path, "rb").read()
    pe = struct.unpack_from("<I", d, 0x3c)[0]; ns = struct.unpack_from("<H", d, pe + 6)[0]
    opt = pe + 24; ex = struct.unpack_from("<I", d, opt + 112)[0]
    so = opt + struct.unpack_from("<H", d, pe + 20)[0]
    secs = [struct.unpack_from("<IIII", d, so + 40 * i + 8) for i in range(ns)]  # vsize, va, rawsize, rawptr
    def off(rva):
        for vs, va, rs, rp in secs:
            if va <= rva < va + max(vs, rs): return rva - va + rp
    if not ex or off(ex) is None: return []
    e = off(ex); nn, af, an, ao = struct.unpack_from("<IIII", d, e + 24)
    out = []
    for i in range(nn):
        nrva = struct.unpack_from("<I", d, off(an) + 4 * i)[0]; o = struct.unpack_from("<H", d, off(ao) + 2 * i)[0]
        fr = struct.unpack_from("<I", d, off(af) + 4 * o)[0]
        out.append((fr, d[off(nrva):d.index(b"\0", off(nrva))].decode("ascii", "replace")))
    return sorted(out)
def threads(pid):
    s = k.CreateToolhelp32Snapshot(4, 0); te = TE(); te.dwSize = ctypes.sizeof(te); out = []
    ok = k.Thread32First(s, ctypes.byref(te))
    while ok:
        if te.th32OwnerProcessID == pid: out.append(te.th32ThreadID)
        ok = k.Thread32Next(s, ctypes.byref(te))
    k.CloseHandle(s); return out
def base(pid):
    s = k.CreateToolhelp32Snapshot(8, pid)
    if s in (None, ctypes.c_void_p(-1).value, 0xFFFFFFFFFFFFFFFF): return None
    me = ME(); me.dwSize = ctypes.sizeof(me)
    r = k.Module32FirstW(s, ctypes.byref(me)); b = me.modBaseAddr if r and me.szModule.lower() == os.path.basename(exe).lower() else None  # early snapshots can list ntdll first
    k.CloseHandle(s); return b
# symbols
nm = subprocess.run(["nm", "-n", "--defined-only", exe], capture_output=True, text=True).stdout.splitlines()
syms = []
for l in nm:
    p = l.split()
    if len(p) == 3 and p[1] in "Tt":
        syms.append([int(p[0], 16), 0, p[2]])
for i in range(len(syms)):
    syms[i][1] = (syms[i+1][0] if i + 1 < len(syms) else syms[i][0] + 4096) - syms[i][0]
starts = [s[0] for s in syms]
hdr = open(exe, "rb").read(4096); pe = int.from_bytes(hdr[0x3c:0x40], "little")
exesize = int.from_bytes(hdr[pe + 24 + 56: pe + 24 + 60], "little")  # SizeOfImage
imgbase = int.from_bytes(hdr[pe + 24 + 24: pe + 24 + 32], "little")
t0 = time.time()
ctypes.WinDLL("winmm").timeBeginPeriod(1)
p = subprocess.Popen([exe, prog], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                     creationflags=0x08000000)
mb = None
while mb is None and p.poll() is None:
    mb = base(p.pid)
buf = ctypes.create_string_buffer(1232 + 16)
addr = (ctypes.addressof(buf) + 15) & ~15
ctypes.memset(addr, 0, 1232)
cnt = collections.Counter(); total = 0; other = 0; ph = int(p._handle); omod = collections.Counter(); orva = collections.Counter()
handles = {}
tl = []; sweep = 0; hot = set(); perthread = collections.Counter(); oth = collections.Counter()
while p.poll() is None:
    sweep += 1
    if sweep >= 50 and not hot and perthread and max(perthread.values()) >= 10:  # not the startup-only main thread
        hot = {max(perthread, key=perthread.get)}
    if sweep % 100 == 1: refresh_mods(ph)
    if not hot: tl = threads(p.pid)
    else: tl = list(hot)
    for tid in tl:
        h = handles.get(tid)
        if h is None:
            h = k.OpenThread(0x0002 | 0x0008 | 0x0040, False, tid); handles[tid] = h
        if not h: continue
        if k.SuspendThread(h) == 0xFFFFFFFF: continue
        ctypes.memset(addr, 0, 1232); ctypes.c_uint32.from_address(addr + 0x30).value = 0x100001
        ok = k.GetThreadContext(h, ctypes.c_void_p(addr)); rip = ctypes.c_uint64.from_address(addr + 0xF8).value
        k.ResumeThread(h)
        if not ok: continue
        off = rip - mb + imgbase
        i = bisect.bisect_right(starts, off) - 1
        if i >= 0 and syms[i][0] <= off < syms[i][0] + max(syms[i][1], 1):
            perthread[tid] += 1
            if hot: cnt[syms[i][2]] += 1; total += 1
        elif hot:
            other += 1; oth[rip >> 24] += 1
            if mb <= rip < mb + exesize: omod["exe (no symbol)"] += 1  # inside the exe image but not in nm output
            else: orva[rip] += 1
    time.sleep(0.0005)
el = time.time() - t0
al = total + other or 1
print("elapsed %.1fs; samples in exe code: %d; elsewhere (ntdll/kernel/libc waits): %d" % (el, total, other))
print("exe share of ALL samples: %.1f%% (hot thread only, warm-up not counted; hot tid %s after %d sweeps)" % (100.0 * total / al, sorted(hot), sweep))
print("| rank | function | samples | % of exe samples |\n|---|---|---|---|")
for r, (f, c) in enumerate(cnt.most_common(int(sys.argv[3]) if len(sys.argv) > 3 else 10), 1):
    print("| %d | %s | %d | %.1f |" % (r, f, c, 100.0 * c / max(total, 1)))
ml = sorted((b, sz, pa) for b, (sz, pa) in mods.items()); mstarts = [m[0] for m in ml]
osym = collections.Counter(); ex_cache = {}
for rip, c in orva.items():
    i = bisect.bisect_right(mstarts, rip) - 1
    if i >= 0 and rip < ml[i][0] + ml[i][1]:
        b, sz, pa = ml[i]; name = os.path.basename(pa).lower(); rva = rip - b
        if pa not in ex_cache: ex_cache[pa] = exports(pa)
        ex = ex_cache[pa]; j = bisect.bisect_right([e[0] for e in ex], rva) - 1
        omod[name] += c; osym[(name, ex[j][1] if j >= 0 else "?")] += c
    else: omod["(unmapped/other)"] += c
print("| rank | module outside exe | samples | % of ALL samples |\n|---|---|---|---|")
for r, (m, c) in enumerate(omod.most_common(8), 1): print("| %d | %s | %d | %.1f |" % (r, m, c, 100.0 * c / al))
print("top raw outside addresses (module+rva):", [("%s+%#x" % (os.path.basename(ml[bisect.bisect_right(mstarts, r) - 1][2]).lower(), r - ml[bisect.bisect_right(mstarts, r) - 1][0]), c) for r, c in orva.most_common(4)])
print("| rank | nearest export (module!name, at or after) | samples | % of ALL samples |\n|---|---|---|---|")
for r, ((m, f), c) in enumerate(osym.most_common(10), 1): print("| %d | %s!%s | %d | %.1f |" % (r, m, f, c, 100.0 * c / al))
print("other addresses by 16MB region:", [(hex(a << 24), c) for a, c in oth.most_common(4)])
