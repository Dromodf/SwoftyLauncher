#!/usr/bin/env python3
"""Accessor lists for the core's capacity relocation plans (native/src/core/capacity, native/README.md "Capacity
relocations"): one TSV per plan, re/db/relocations/<plan>.tsv.

  relocations.py census LOG [--exe EXE] [--kb KB_EXE] [--watch NAME]    rows from a field census in a loader.log
  relocations.py check TSV [--kb KB_EXE]                                 every row against the KB build
  relocations.py emit TSV                                                the plan's C++ accessor table
  relocations.py register TSV --agent A --subsystem S --prefix P [--used-by FILE] [--dry-run]
                                                                         a KB site binding for each row without one

Columns: va (the instruction on the KB build), field (disp, disp8, rip, imm; `indirect` from the census when the
instruction reaches the field through a pointer it computed, which needs reading), old (the value on the KB build,
hex: the displacement, the rip target's offset from the owner, or the immediate), new (blank to derive, or an
expression in VEHICLES), site (the binding name once registered), section, evidence, notes.

Rows a plan finds by scan (lanes/COMMON.md item 5, re/tools/ripscan.py) are listed but never registered or emitted:
`rip` rows whose evidence starts with scan: (the KB build's hits), `scan` rows (va the owner global on the KB build,
old the offset, new the count expected on the build that `site` names by its overlay, notes starting with the target
on that build), `data1` rows (.data1 instructions toward the owner, which nothing patches) and `write` rows (the
instructions that write the owner, with what keeps a moved owner's old copy current).

`census` reads `[census] <name> +0x<offset> <kind> at 0x<rip> (F1_25.exe+0x<rva>), <n> hits so far` lines. With --exe
naming the build the census ran on (1.0.145 on the test box) each instruction is found on the KB build by a unique
pattern made around it; without it the addresses are taken as KB addresses. KB_EXE defaults to $SWOFTY_STEAM_EXE.
"""
import argparse, csv, os, re, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import bindverify

COLUMNS = ['va', 'field', 'old', 'new', 'site', 'section', 'evidence', 'notes']
FIELDS = ('disp', 'disp8', 'rip', 'imm', 'indirect')
LISTED = ('scan', 'data1', 'write')
OVERLAYS = os.path.join(os.path.dirname(HERE), 'db', 'builds')
LINE = re.compile(r'\[census\] (\S+) \+0x([0-9a-f]+) (\S+) at 0x([0-9a-f]+) \(([^+]+)\+0x([0-9a-f]+)\), (\d+) hits')
EXE_NAME = 'F1_25.exe'


class Exe:
    """An exe as the game maps it, addressed by VA."""

    def __init__(self, path):
        self.path = path
        self.img = bindverify.Image(path)
        self.base = self.img.image_base

    def read(self, va, n):
        return self.img.read(va - self.base, n)

    def sec_of(self, va):
        s = self.img.section_of(va - self.base)
        return s.name if s else None


def kb_exe(path):
    path = path or os.environ.get('SWOFTY_STEAM_EXE')
    if not path:
        sys.exit('relocations.py: name the KB build with --kb or $SWOFTY_STEAM_EXE')
    return Exe(path)


def insn(exe, va):
    from capstone import Cs, CS_ARCH_X86, CS_MODE_64
    md = Cs(CS_ARCH_X86, CS_MODE_64)
    md.detail = True
    b = exe.read(va, 16)
    return next(md.disasm(b, va, count=1), None) if b else None


def mem_operands(i):
    """(disp, rip-relative, indexed, size) for each memory operand."""
    from capstone.x86 import X86_OP_MEM, X86_REG_RIP, X86_REG_INVALID
    return [(op.mem.disp, op.mem.base == X86_REG_RIP, op.mem.index != X86_REG_INVALID, op.size)
            for op in i.operands if op.type == X86_OP_MEM]


def classify(i, offset):
    """(field, old) for an instruction the census saw touch owner+offset: a displacement that reaches the offset by
    itself, or as the start of an indexed table; anything else reaches it through a computed pointer."""
    mems = mem_operands(i)
    if any(rip for _, rip, _, _ in mems):
        return 'rip', offset
    for disp, _, indexed, size in mems:
        if disp <= offset < disp + max(size, 1) or (indexed and 0 < disp <= offset):
            return ('disp' if i.disp_size == 4 else 'disp8'), disp
    return 'indirect', mems[0][0] if mems else 0


def to_kb(run, kb, va):
    """The KB address of the instruction at va on the run's build: a unique pattern around it, found once on the KB.
    Needs sigcheck's numpy and pefile."""
    import sigcheck
    cand = sigcheck.make(run, va, 'mid')
    if not cand:
        return None
    pat = sigcheck.parse_pattern(cand['pattern'])
    hits = []
    for name, sva, vs, ro, rs in kb.secs:
        if rs and name in ('.xtls', '.data1', '.text', '.tls$', '.trace'):
            hits += sigcheck.find_all(kb, name, pat, limit=2)
    if len(hits) != 1:
        return None
    return hits[0] + int(cand['anchor'], 16)


def read_rows(path):
    with open(path, newline='') as f:
        rows = list(csv.DictReader(f, delimiter='\t'))
    for r in rows:
        for c in COLUMNS:
            r.setdefault(c, '')
    return rows


def write_rows(rows, out):
    w = csv.DictWriter(out, COLUMNS, delimiter='\t', lineterminator='\n', extrasaction='ignore')
    w.writeheader()
    for r in rows:
        w.writerow(r)


def cmd_census(a):
    kb = kb_exe(a.kb)
    if a.exe:
        import sigcheck
        run, kb_scan = sigcheck.Image(a.exe), sigcheck.Image(kb.path)
    seen, rows = {}, []
    for line in open(a.log, errors='replace'):
        m = LINE.search(line)
        if not m or (a.watch and m.group(1) != a.watch) or m.group(5) != EXE_NAME:
            continue
        name, offset, kind, rip, hits = m.group(1), int(m.group(2), 16), m.group(3), int(m.group(4), 16), int(m.group(7))
        key = (name, rip, offset)
        if key in seen:
            continue
        seen[key] = True
        va = to_kb(run, kb_scan, rip) if a.exe else rip
        if va is None:
            rows.append({'va': '', 'field': '', 'old': '', 'section': '', 'evidence': f'census:{a.run_id}',
                         'notes': f'{name} +0x{offset:x} {kind} at run 0x{rip:x}: no unique KB match'})
            continue
        i = insn(kb, va)
        if not i:
            continue
        field, old = classify(i, offset)
        rows.append({'va': f'0x{va:x}', 'field': field, 'old': f'0x{old:x}' if old >= 0 else f'-0x{-old:x}',
                     'section': kb.sec_of(va) or '', 'evidence': f'census:{a.run_id}',
                     'notes': f'{name} +0x{offset:x} {kind}, {i.mnemonic} {i.op_str}, {hits} hits'})
    rows.sort(key=lambda r: (r['va'] == '', int(r['va'], 16) if r['va'] else 0))
    write_rows(rows, sys.stdout)


def cmd_check(a):
    kb = kb_exe(a.kb)
    bad = 0
    for r in read_rows(a.tsv):
        if not r['va']:
            print(f'FAIL row without va: {r["notes"]}')
            bad += 1
            continue
        va = int(r['va'], 16)
        if r['field'] == 'scan':
            why = None
            if not os.path.exists(os.path.join(OVERLAYS, f'{r["site"]}.json')):
                why = f'no build overlay {r["site"]!r}'
            elif not r['new'].isdigit():
                why = f'count {r["new"]!r} is not a number'
            bad += why is not None
            print(f'{"FAIL" if why else "ok  "} {r["va"]} scan +{r["old"]} on {r["site"]}: {r["new"]}' + (f': {why}' if why else ''))
            continue
        i = insn(kb, va)
        why = None
        if r['field'] in ('data1', 'write'):
            want = '.data1' if r['field'] == 'data1' else '.xtls'
            if not i:
                why = 'does not decode'
            elif kb.sec_of(va) != want:
                why = f'in {kb.sec_of(va)}, not {want}'
        elif r['field'] not in FIELDS or r['field'] == 'indirect':
            why = f'field {r["field"]!r} cannot be patched'
        elif not i:
            why = 'does not decode'
        elif kb.sec_of(va) != '.xtls':
            why = f'in {kb.sec_of(va)}, which is never patched'
        elif r['field'] == 'imm':
            if i.imm_size == 0 or int(r['old'], 16) & ((1 << (8 * i.imm_size)) - 1) != int.from_bytes(
                    kb.read(va + i.imm_offset, i.imm_size), 'little'):
                why = f'immediate is not {r["old"]}'
        elif r['field'] in ('disp', 'disp8'):
            want = 4 if r['field'] == 'disp' else 1
            if i.disp_size != want or int.from_bytes(kb.read(va + i.disp_offset, want), 'little', signed=True) != int(r['old'], 16):
                why = f'not a disp{8 * want} of {r["old"]}'
        elif r['field'] == 'rip' and not any(m[1] for m in mem_operands(i)):
            why = 'not rip-relative'
        if why:
            bad += 1
        print(f'{"FAIL" if why else "ok  "} {r["va"]} {r["field"]} {r["old"]} {i.mnemonic + " " + i.op_str if i else ""}'
              + (f': {why}' if why else ''))
    sys.exit(1 if bad else 0)


def cmd_emit(a):
    names = {'disp': 'disp', 'disp8': 'disp8', 'rip': 'rip', 'imm': 'imm'}
    scanned = 0
    for r in read_rows(a.tsv):
        if r['field'] in LISTED or r['evidence'].startswith('scan:'):
            scanned += r['field'] == 'rip'
            continue
        if r['field'] not in names:
            print(f'// {r["va"]}: {r["field"]} needs reading: {r["notes"]}')
            continue
        site = r['site'] or f'<site for {r["va"]}>'
        new = r['new'].strip()
        new = ', ' + re.sub(r'\bVEHICLES\b', 'cap::VEHICLES', new) if new else ''
        print(f'    {{"{site}", cap::Field::{names[r["field"]]}, {r["old"]}{new}}},')
    if scanned:
        print(f'// {scanned} rip rows are found by the plan\'s scans (scan rows), not listed as accessors')


def cmd_register(a):
    rows = read_rows(a.tsv)
    for r in rows:
        if r['site'] or not r['va'] or r['field'] not in ('disp', 'rip', 'imm') or r['evidence'].startswith('scan:'):
            continue
        if r['section'] != '.xtls':
            print(f'skip {r["va"]}: {r["section"]} is never patched', file=sys.stderr)
            continue
        name = f'{a.prefix}_{int(r["va"], 16):x}'
        level = 'L3' if r['evidence'].startswith('census:') else 'L2'
        cmd = [sys.executable, os.path.join(HERE, 'sitereg.py'), '--agent', a.agent, 'site', name, r['va'],
               '--subsystem', a.subsystem, '--level', level, '--evidence', r['evidence'] or 'scan:relocations.py',
               '--notes', f'capacity relocation accessor ({r["field"]} {r["old"]}): {r["notes"]}']
        if a.used_by:
            cmd += ['--used-by', a.used_by]
        if a.dry_run:
            cmd.append('--dry-run')
        print(' '.join(cmd[1:]), file=sys.stderr)
        if subprocess.run(cmd).returncode == 0 and not a.dry_run:
            r['site'] = name
    if not a.dry_run:
        with open(a.tsv, 'w', newline='') as f:
            write_rows(rows, f)


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest='cmd', required=True)
    c = sub.add_parser('census')
    c.add_argument('log')
    c.add_argument('--exe')
    c.add_argument('--kb')
    c.add_argument('--watch')
    c.add_argument('--run-id', default='run')
    c.set_defaults(fn=cmd_census)
    k = sub.add_parser('check')
    k.add_argument('tsv')
    k.add_argument('--kb')
    k.set_defaults(fn=cmd_check)
    e = sub.add_parser('emit')
    e.add_argument('tsv')
    e.set_defaults(fn=cmd_emit)
    g = sub.add_parser('register')
    g.add_argument('tsv')
    g.add_argument('--agent', required=True)
    g.add_argument('--subsystem', required=True)
    g.add_argument('--prefix', required=True)
    g.add_argument('--used-by')
    g.add_argument('--dry-run', action='store_true')
    g.set_defaults(fn=cmd_register)
    a = p.parse_args(argv)
    a.fn(a)


if __name__ == '__main__':
    main()
