"""File replacement in Persona 3 FES, and a comparison with TGE's original pnach."""
import os
FILES = ['IRX/SOUND.IRX', 'DATA/ROOT.BIN', 'DATA/FIELD/A.BIN', 'BTL/FIELD/A.BIN', 'BTL/BATTLE/B.BIN', 'DATA/SOUND/S.BIN',
         'BGM/M.ADX', 'ENV/E/X.ADX', 'C/Z.BIN', 'data.cvm']
NARGS = dict(sceSifLoadModule=1, fsSetDir=1, n5566d0=1, n556790=2, n556be8=1, n557050=1, n556b28=1, n556ed0=1, n556f90=1, n566b08=1)
M32 = 0xFFFFFFFF
def real(calls): return [c[:1 + NARGS.get(c[0], 3)] for c in calls]   # drop registers the caller never set
def run(t):
    t.strfn = {'fsSetDir', 'cvFsOpen', 'n5566d0', 'n556790', 'n556be8', 'n557050', 'cvFsAddDev'}
    ok, norm = t.ok, t.norm
    d = t.tree('hostfs.irx -v\n', FILES)
    plain = t.machine(d, 'hostfs', None); plain.run()
    m = t.machine(d, 'hostfs', t.EARLY); m.run(); new = norm(m.calls)
    for c in new: print('    ', c)
    def depth(p, plug):
        x = t.machine(t.tree(plug, FILES), 'hostfs', p); lo = [1 << 30]; go = [False]; main = x.et[0]; st = x.ee.step
        def step(c):
            if c is main and 0x1f00000 < c.r[29] & 0x1ffffff < 0x1fe0000 and x.calls and x.calls[-1][0] == 'cvFsInit': go[0] = True
            if c is main and go[0] and 0x1f00000 < (c.r[29] & M32) < lo[0]: lo[0] = c.r[29] & M32
            st(c)
        x.ee.step = step; x.run(); return 0x1fe0000 - lo[0]
    d0, d1 = depth(None, ''), depth(t.EARLY, 'hostfs.irx\nfilelog.irx\nhostfs.irx\n')
    ok("stacked hooks use almost none of the game thread's stack", d1 - d0 <= 600, (d0, d1))
    print(f'     deepest use after start-up: {d0} bytes unhooked, {d1} with 3 plugins')
    seen = [c[1] for c in new if c[0] != 'check']
    ok('HostFS redirects', all(x in seen for x in ['host:IRX/SOUND.IRX', 'cdrom0:/IRX/MISSING.IRX;1', 'host:DATA/ROOT.BIN',
        'host:DATA/FIELD/A.BIN', 'host:BTL/FIELD/A.BIN', 'host:BTL/BATTLE/B.BIN', 'BTL:NOPE.BIN', 'host:DATA/SOUND/S.BIN',
        'CDV:data.cvm', 'host:BGM/M.ADX', 'host:ENV/E/X.ADX']), seen)
    ok('callee-saved registers kept in cvFsOpen (128 bit)', ('check', 'kept', 1) in new)
    if t.ref:
        o = t.machine(d, 'hostfs', t.ref, ref=True); o.run(); old, mine = real(norm(o.calls)), real(new)
        ok('identical to original HostFS.pnach, call for call', old == mine,
           '\n     '.join(f'old {a}\n     new {b}' for a, b in zip(old, mine) if a != b) or (len(old), len(mine)))
    m = t.machine(d, 'hostfs', t.LATE); m.run(); late = norm(m.calls)
    ok('late loader: same file redirects after CRI start-up', real(late[2:]) == real(new[2:]), late[:4])
    d = t.tree('hostfs.irx\nfilelog.irx\ntemplate.irx\nee_payload.irx\n', FILES)
    m = t.machine(d, 'hostfs', t.EARLY); m.run(); log = ''.join(m.log)
    ok('hostfs + filelog + template + ee_payload', real(norm(m.calls)) == real(new) and 'heap at 00AACC80' in log and 'handle' in log, log)
    d = t.tree('hostfs.irx\n', FILES); os.remove(f'{d}/{t.D}/hostfs.irx')
    m = t.machine(d, 'hostfs', t.EARLY); m.run()
    ok('without the plugin: game runs unmodified', norm(m.calls) == norm(plain.calls))
    d = t.tree('hostfs.irx\n', FILES); m = t.machine(d, 'hostfs', t.EARLY); m.run(until=t.reboot_after(6)); m.run()
    ok('IOP reboot in the middle of file access', len(m.calls) > 20 and m.calls[-1][1] == 'VOL:A.BIN', m.calls[-3:])
