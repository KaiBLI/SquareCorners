"""Runs the real compiled INIT on an emulated 68040 against a mock Toolbox.

usage: python3 -I emulate.py SquareCorners.flt
Traps are modelled (regions are real pixel masks); this is NOT Mac OS 9.
Any trap the mock does not know is a failure.
"""
import sys, struct
import numpy as np
from unicorn import *
from unicorn.m68k_const import *

R = {f'd{i}': globals()[f'UC_M68K_REG_D{i}'] for i in range(8)}
R |= {f'a{i}': globals()[f'UC_M68K_REG_A{i}'] for i in range(8)}
R['pc'] = UC_M68K_REG_PC
W, H, MB = 1100, 500, 20
CODE, STOP, OLD = 0x200000, 0x1F0000, 0x1F0100
ROMFRAME, ROMERASE = 0x1F0200, 0x1F0300     # stand-ins for the original traps

def rounded(l, t, r, b, rad=8):
    y, x = np.mgrid[0:H, 0:W]
    m = (x >= l) & (x < r) & (y >= t) & (y < b)
    dx = np.maximum(np.maximum(l + rad - .5 - x, x - (r - rad - .5)), 0)
    dy = np.maximum(np.maximum(t + rad - .5 - y, y - (b - rad - .5)), 0)
    return m & (dx * dx + dy * dy <= rad * rad)

def rect(l, t, r, b):
    m = np.zeros((H, W), bool); m[max(t,0):b, max(l,0):r] = True; return m

class Mac:
    def __init__(s, flt, sysv=0x0922, classic=False):
        s.u = u = Uc(UC_ARCH_M68K, UC_MODE_BIG_ENDIAN)
        u.ctl_set_cpu_model(UC_CPU_M68K_M68040)
        u.mem_map(0, 0x400000)
        s.heap = 0x300000; s.rgn = {}; s.log = []; s.sysv = sysv; s.classic = classic
        s.sig = b'MACS'; s.front = True; s.procmgr = True; s.detached = False; s.old_calls = 0
        s.tool = {0xB0: ROMFRAME, 0xB2: ROMERASE}; s.drew = None; s.gestalt = {}
        u.mem_write(CODE, flt)
        s.w(0x28E, 0x3FFF, 2)
        s.selfh = s.alloc(4); s.w(s.selfh, CODE)
        s.window = s.alloc(200)
        s.w(0x9D6, s.window)
        u.mem_write(STOP, b'\x4e\x71' * 4); u.mem_write(OLD, b'\x4e\x75')
        for a, name in ((ROMFRAME, 'round'), (ROMERASE, 'round')):   # movea.l (sp)+,a0; addq #8,sp; jmp (a0)
            u.mem_write(a, bytes.fromhex('205f508f4ed0'))
            u.hook_add(UC_HOOK_CODE, lambda *_: setattr(s, 'drew', 'round'), begin=a, end=a)
        u.hook_add(UC_HOOK_INTR, s.trap)
        u.hook_add(UC_HOOK_CODE, s.on_old, begin=OLD, end=OLD)
    def on_old(s, *a): s.old_calls += 1
    def alloc(s, n): p = s.heap; s.heap += (n + 19) & ~15; return p
    def w(s, a, v, n=4): s.u.mem_write(a, (v & (1 << 8*n) - 1).to_bytes(n, 'big'))
    def r(s, a, n=4): return int.from_bytes(s.u.mem_read(a, n), 'big')
    def g(s, n): return s.u.reg_read(R[n])
    def p(s, n, v): s.u.reg_write(R[n], v & 0xffffffff)
    def newrgn(s, m=None):
        h = s.alloc(4); s.rgn[h] = np.zeros((H, W), bool) if m is None else m; return h
    def screens(s, *rects):
        """Boot-time / Display Manager state: everything rounded."""
        prev = 0
        for q in reversed(rects):
            h, d = s.alloc(4), s.alloc(70); s.w(h, d)
            s.w(d + 20, 0xA020 | 1, 2); s.w(d + 30, prev)
            s.u.mem_write(d + 34, struct.pack('>4h', q[1], q[0], q[3], q[2])); prev = h
        s.w(0x8A8, prev); s.devs = [prev]; s.rects = rects
        while s.r(s.r(s.devs[-1]) + 30): s.devs.append(s.r(s.r(s.devs[-1]) + 30))
        s.rgn_reset()
    def rgn_reset(s):
        m = np.zeros((H, W), bool)
        for q in s.rects: m |= rounded(*q)
        l, t, r, b = s.rects[0]; m[t:t + MB, l:r] = False
        s.gray = s.newrgn(m); s.w(0x9EE, s.gray); s.w(0xB3E, 1, 1)
        for d in s.devs: s.w(s.r(d) + 20, 0xA021, 2)
    def want(s):
        m = np.zeros((H, W), bool)
        for q in s.rects: m |= rect(*q)
        l, t, r, b = s.rects[0]; m[t:t + MB, l:r] = False
        return m
    def trap(s, uc, intno, _):
        pc = s.g('pc'); op = s.r(pc, 2)
        if op >> 12 != 0xA: raise SystemExit(f'FAIL exception {intno} at {pc:x} op {op:04x}')
        sp = s.g('a7'); L = lambda o: s.r(sp + o); npc = pc + 2
        def ret(n, val=None, size=2):
            s.p('a7', sp + n)
            if val is not None: s.w(sp + n, val, size)
        t = op
        if not op & 0x800:                              # OS trap: register based
            t = op & 0xF0FF if op & 0xFF not in (0x46, 0x1E, 0x1A) else op
            if op & 0xFF == 0x46:
                n = s.g('d0') & 0xFFFF
                if n & 0xFF in s.tool and op & 0x200: v = s.tool[n & 0xFF]
                elif n in (0xA88F, 0x88F): v = 0x5000 if s.procmgr else 0x9999
                elif n in (0xA89F, 0x9F, 0x89F): v = 0x9999
                else: v = 0x5000
                s.p('a0', v)
            elif op & 0xFF == 0x55: pass                    # StripAddress: D0 in, D0 out
            elif op & 0xFF == 0x47: s.tool[s.g('d0') & 0xFF] = s.g('a0')
            elif op == 0xA3AD: s.gestalt[s.g('d0').to_bytes(4, 'big')] = s.g('a0'); s.p('d0', 0)
            elif op & 0xFF == 0xBD: s.log.append('flush')
            elif op & 0xFF == 0x1E: s.p('a0', s.alloc(max(s.g('d0'), 4))); s.p('d0', 0)
            elif op & 0xFF == 0xAD:
                sel = s.g('d0').to_bytes(4, 'big')
                if sel == b'sysv': s.p('a0', s.sysv); s.p('d0', 0)
                elif sel == b'bbox' and s.classic: s.p('a0', 1); s.p('d0', 0)
                else: s.p('d0', -5551)
            else: raise SystemExit(f'FAIL unknown OS trap {op:04x}')
        elif t == 0xA81F: ret(6, s.selfh, 4)            # Get1Resource
        elif t == 0xA992: s.detached = L(0) == s.selfh; ret(4)
        elif t == 0xA8E8:                               # PtInRgn(pt, rgn)
            v, h = struct.unpack('>2h', s.u.mem_read(sp + 4, 4)); m = s.rgn[L(0)]
            ret(8, (0x100 if 0 <= v < H and 0 <= h < W and m[v, h] else 0))
        elif t == 0xA8D8: ret(0, s.newrgn(), 4)
        elif t == 0xA8D9: del s.rgn[L(0)]; ret(4)
        elif t == 0xA8DF:
            q = struct.unpack('>4h', s.u.mem_read(L(0), 8)); s.rgn[L(4)] = rect(q[1], q[0], q[3], q[2]); ret(8)
        elif t == 0xA8E5: s.rgn[L(0)] = s.rgn[L(8)] | s.rgn[L(4)]; ret(12)
        elif t == 0xA8E2: ret(4, 0 if s.rgn[L(0)].any() else 0x100)
        elif t == 0xA874: s.w(L(0), 0x7777); ret(4)
        elif t == 0xA873: s.log.append('setport'); assert L(0) == 0x7777; ret(4)
        elif t == 0xA90D: s.log.append('paint'); s.painted = s.rgn[L(0)].copy(); assert L(4) == s.window; ret(8)
        elif t == 0xA90A: s.log.append('calcvis'); assert L(4) == s.window; ret(8)
        elif t == 0xA81D or t == 0xA937: s.log.append('bar'); s.barbyte = s.r(0xB3E, 1); ret(0)
        elif t in (0xACA1, 0xACA3):                     # auto-pop FrameRect / EraseRect
            s.drew = 'rect'; s.rectarg = L(4); npc = L(0); ret(8)
        elif t == 0xA88F:
            if not s.procmgr: raise SystemExit('FAIL Process Manager called before it exists')
            sel = s.r(sp, 2); a = lambda o: s.r(sp + 2 + o)
            if sel == 0x37: s.w(a(0), 0); s.w(a(0) + 4, 5); ret(6, 0)
            elif sel == 0x39: assert a(0) == 0xFFFFFFFF; s.w(a(4), 0); s.w(a(4) + 4, 5 if s.front else 6); ret(10, 0)
            elif sel == 0x3D: s.w(a(0), int(s.u.mem_read(a(4), 8) == s.u.mem_read(a(8), 8)), 1); ret(14, 0)
            elif sel == 0x3A:
                i = a(0); assert s.r(i) >= 60 and s.r(i + 4) == 0; s.u.mem_write(i + 20, s.sig); ret(10, 0)
            else: raise SystemExit(f'FAIL OSDispatch {sel:x}')
        else: raise SystemExit(f'FAIL unknown trap {op:04x} at {pc:x}')
        s.p('pc', npc)
    def call(s, addr):
        sp = 0x1E0000; s.p('a7', sp - 4); s.w(sp - 4, STOP); s.w(sp, 0x12345678)
        for i in range(8): s.p(f'd{i}', 0xD0D00000 + i)
        for i in range(7): s.p(f'a{i}', 0x1D0000 + i * 16)
        s.u.emu_start(addr, STOP, count=3_000_000)
        assert s.g('pc') == STOP and s.g('a7') == sp, f'stack/pc wrong {s.g("pc"):x} {s.g("a7"):x}'
        assert s.r(sp) == 0x12345678
    def shape(s, which, q, oval, grow=0):
        """Calls a (possibly patched) trap as the system would; says what was drawn."""
        a = 0x1C0000; s.drew = None
        s.u.mem_write(a, struct.pack('>4h', q[1] - grow, q[0] - grow, q[3] + grow, q[2] + grow))
        stub = 0x1B0000                                 # pea a; move.l #ovals,-(sp); jsr patch; rts
        s.u.mem_write(stub, b'\x48\x79' + a.to_bytes(4, 'big') + b'\x2f\x3c' + struct.pack('>2H', oval, oval)
                      + b'\x4e\xb9' + s.tool[which].to_bytes(4, 'big') + b'\x4e\x75')
        s.u.ctl_remove_cache(stub, stub + 32)
        s.call(stub)
        assert s.drew != 'rect' or s.rectarg == a
        return s.drew
    def switch(s, *rects):
        """The Display Manager's resolution switch, including its private port."""
        s.screens(*rects); m = np.zeros((H, W), bool)
        for q in rects: m |= rect(*q) if s.shape(0xB0, q, 16) == 'rect' else rounded(*q)
        l, t, r, b = rects[0]; m[t:t + MB, l:r] = False
        s.rgn[s.gray] = m; s.port = m.copy()            # the copy 1.0 could not reach
        s.black = any(s.shape(0xB0, q, 22, 3) == 'round' for q in rects)
    def boot(s): s.call(CODE)
    def event(s, ticks=60):
        s.w(0x16A, s.r(0x16A) + ticks); n = len(s.rgn)
        s.call(s.r(0x29A))
        for i in range(8): assert s.g(f'd{i}') == 0xD0D00000 + i, f'd{i} trashed'
        for i in range(7): assert s.g(f'a{i}') == 0x1D0000 + i * 16, f'a{i} trashed'
        assert len(s.rgn) == n, 'region leaked'

flt = open(sys.argv[1], 'rb').read()
def ok(name): print('PASS', name)
def fresh(*r, old=OLD, **k):
    m = Mac(flt, **k); m.screens(*(r or [(0, 0, 640, 480)])); m.w(0x29A, old); return m
def square(m):
    assert (m.rgn[m.gray] == m.want()).all(), 'GrayRgn not square'
    assert all(not m.r(m.r(d) + 20, 2) & 0x20 for d in m.devs), 'roundedDevice still set'
    assert m.r(0xB3E, 1) == 0

m = fresh(); m.boot()
assert m.detached and m.r(0x29A) != OLD and m.r(0xB3E, 1) == 0; ok('installs and stays resident')
m.event(); square(m); assert 'paint' in m.log and 'calcvis' in m.log and m.log[-1] == 'setport'
assert m.old_calls == 1; ok('squares one screen, keeps registers, chains old filter')
m.log.clear()
for _ in range(20): m.event()
assert not m.log; ok('idle once square (no repeated repainting)')
m.rgn_reset(); m.event(); square(m); assert 'bar' in m.log and m.barbyte == 0; ok('repairs GrayRgn and menu bar if re-rounded')
m.rgn_reset(); m.sig = b'ttxt'; m.front = False; m.log.clear(); m.event()
assert not m.log and m.r(0xB3E, 1) == 0; m.sig = b'MACS'; m.front = True; m.event(); square(m); ok('defers painting to the Finder')
m = fresh(); m.boot(); m.event(); m.switch((0, 0, 1000, 480)); m.event(); square(m)
assert (m.port == m.want()).all(), "Display Manager's private port still rounded"
assert not m.black, 'black corners painted'; ok('stays square through a resolution switch')
S = (0, 0, 1000, 480)
assert m.shape(0xB2, S, 16) == 'rect'; ok('menu bar erase squared')
assert [m.shape(0xB0, (10, 10, 90, 40), 16), m.shape(0xB0, S, 12), m.shape(0xB0, S, 22), m.shape(0xB2, (10, 10, 90, 40), 16),
        m.shape(0xB2, S, 22, 3)] == ['round'] * 5; ok('ordinary rounded rectangles untouched')
m = fresh((0, 0, 640, 480), (640, 0, 1100, 400)); m.boot(); m.event(); square(m); ok('two monitors')
m = fresh(old=0); m.boot(); m.event(); square(m); ok('no previous filter')
m = fresh(); m.boot(); m.procmgr = False; m.w(0xB3E, 1, 1); m.event(); assert not m.log[1:]; ok('safe before the Process Manager starts')
m = fresh(); m.boot(); m.event(); g = m.rgn[m.gray]; g[440:, :] = False; b = g.copy(); m.log.clear(); m.event()
assert (m.rgn[m.gray] == b).all() and not m.log; ok('leaves a reserved dock strip alone')
m = fresh(classic=True); m.boot(); assert m.r(0x29A) == OLD and not m.detached and m.tool[0xB0] == ROMFRAME; ok('declines to load in Classic')
m = fresh(sysv=0x0761); m.boot(); assert m.r(0x29A) == OLD and not m.detached; ok('declines to load before Mac OS 8')
