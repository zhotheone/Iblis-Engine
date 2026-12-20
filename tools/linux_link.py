#!/usr/bin/env python3
"""The Linux link's lists (docs/LINUX.md, L3): the Windows link's x64/link lists, carried over to the Linux objects.

    python3 tools/linux_link.py OBJDIR OUT          (OBJDIR: the game's ELF objects; writes OUT/objcopy.sh, OUT/link.args
                                                    and OUT/report.txt)
    sh OUT/objcopy.sh
    python3 tools/linux_link.py --fold OBJDIR OUT   (then OUT/objcopy_fold.sh: copies named apart only by return type)

The Windows link resolves what the game source leaves to the linker with lists made from Microsoft's object files
and names (docs/X64_LINK.md): copies of a function folded into one (comdat_any.txt), a piece's static exported,
local or dropped (comdat_any.txt's export/local/drop lines), references named differently from their definitions
bound to them (link_aliases.cpp's /alternatename lines, link_retarget.txt). This reads those lists, finds each
name's ELF (Itanium) name among the objects' symbols by its demangled form, and writes the same operations for the
Linux tools: llvm-objcopy commands over the objects, and linker arguments (--defsym).

Names match by their demangled forms, normalised: no calling conventions, `struct`/`class` keywords, `__ptr64`
or spaces; integer types by width (MSVC's `long` and Linux's `int` are both 32 bits, `__int64` and Linux's
`long` 64); a global variable by its qualified name alone (Itanium doesn't mangle a variable's type).
"""
import collections, os, re, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LINK = os.path.join(ROOT, 'x64', 'link')


def run(args, data=None):
    return subprocess.run(args, input=data, capture_output=True, text=True, check=True).stdout


def demangle_msvc(names):
    out = run(['llvm-undname', '--no-calling-convention', '--no-access-specifier', '--no-member-type',
               '--no-return-type'], '\n'.join(names) + '\n').split('\n')
    # llvm-undname answers each name with "NAME\nDEMANGLED\n\n"
    res, i = {}, 0
    lines = [l for l in out]
    k = 0
    while k < len(lines):
        if lines[k] in names and k + 1 < len(lines):
            res[lines[k]] = lines[k + 1]
            k += 2
        else:
            k += 1
    return res


def demangle_itanium(names):
    out = run(['llvm-cxxfilt'], '\n'.join(names) + '\n').split('\n')
    return dict(zip(names, out))


INT_MSVC = [('unsigned __int64', 'u64'), ('__int64', 'i64'), ('unsigned long', 'u32'), ('long', 'i32'),
            ('unsigned int', 'u32'), ('unsigned short', 'u16'), ('unsigned char', 'u8'), ('signed char', 's8'),
            ('int', 'i32'), ('short', 'i16')]
INT_ELF = [('unsigned long long', 'u64'), ('long long', 'i64'), ('unsigned long', 'u64'), ('long', 'i64'),
           ('unsigned int', 'u32'), ('unsigned short', 'u16'), ('unsigned char', 'u8'), ('signed char', 's8'),
           ('int', 'i32'), ('short', 'i16')]


def norm(text, table):
    t = text
    t = re.sub(r'\b(struct|class|union|enum)\s+', '', t)
    t = re.sub(r'\b__ptr64\b|\b__cdecl\b|\b__stdcall\b|\b__fastcall\b|\b__thiscall\b|\b__restrict\b', '', t)
    t = re.sub(r'`anonymous namespace\'|\(anonymous namespace\)', 'ANON', t)
    for a, b in table:
        t = re.sub(r'(?<![\w])' + re.escape(a) + r'(?![\w])', b, t)
    t = t.replace('(void)', '()')
    t = re.sub(r'\s+', '', t)
    t = t.replace('const*', 'const*')
    return t


def key_msvc(dem, mangled=''):
    """A function: QUALIFIED_NAME(ARGS)[const]; a variable (MSVC's data codes 2 and 3): its qualified name."""
    d = dem.strip()
    i = mangled.find('@@')
    if i >= 0 and mangled[i + 2:i + 3] in ('2', '3'):
        m = re.search(r'\(([^()]*)\)', d)     # a pointer to a function or array: the name is in the parentheses
        ids = [x for x in re.findall(r'[A-Za-z_][\w:]*', m.group(1) if m else d) if x not in ('const', 'volatile')]
        return 'v:' + (ids[-1] if ids else d)
    return 'f:' + norm(d, INT_MSVC)


def key_elf(dem):
    if '(' not in dem:
        return 'v:' + norm(dem, INT_ELF)
    return 'f:' + norm(dem, INT_ELF)


def nm(path):
    """[(name, type, defined)] of an ELF object."""
    out = run(['llvm-nm', '-P', path])
    res = []
    for line in out.split('\n'):
        w = line.split()
        if len(w) >= 2:
            res.append((w[0], w[1]))
    return res


def fold_copies(objdir, out):
    """After the lists: a name still defined strongly in more than one object is one function whose copies MSVC
    names apart by their return types (Itanium names leave them out): every copy but the first is made weak."""
    strong = collections.defaultdict(list)
    for o in sorted(f for f in os.listdir(objdir) if f.endswith('.o')):
        for name, typ in nm(os.path.join(objdir, o)):
            if typ in 'TDBR':
                strong[name].append(o)
    cmds = collections.defaultdict(list)
    for n, olist in strong.items():
        for o in olist[1:]:
            cmds[o].append('--weaken-symbol=' + n)
    with open(os.path.join(out, 'objcopy_fold.sh'), 'w') as f:
        f.write('#!/bin/sh\nset -e\n')
        for o, c in sorted(cmds.items()):
            f.write('llvm-objcopy %s %s\n' % (' '.join(sorted(set(c))), os.path.join(objdir, o)))
    print('copies folded: %d names' % sum(1 for n, o in strong.items() if len(o) > 1))


def layout(objdir, out):
    """1.14d's data order (link_layout.txt: each global's 1.14d address): code that reads past one global into the
    next, as 1.14d's does, finds the same neighbour. The objects are compiled with -fdata-sections, so each global
    has its own section; it is renamed after its 1.14d address (.rodata.iblis.ADDR, .data.iblis.ADDR, and the
    zero-initialised ones .data.iblis.ADDR too, as 1.14d's .data holds both), and OUT/layout.ld lays those out in
    address order. As on Windows, nothing is cut: a global longer on x64 than its 1.14d slot keeps its length."""
    objs = sorted(f for f in os.listdir(objdir) if f.endswith('.o'))
    obj_of_src = {'Source/' + o[:-2].replace('__', '/'): o for o in objs}
    va_any, va_src = {}, collections.defaultdict(dict)
    for line in open(os.path.join(LINK, 'link_layout.txt')):
        w = line.split('#')[0].split()
        if len(w) == 2:
            va_any[w[0]] = int(w[1], 16)
        elif len(w) == 3:
            va_src[w[0]][w[1]] = int(w[2], 16)
    mdem = demangle_msvc(sorted({n for n in va_any if n.startswith('?')} |
                                {n for d in va_src.values() for n in d if n.startswith('?')}))

    def plain(msvc_name):
        if not msvc_name.startswith('?'):
            return msvc_name
        d = mdem.get(msvc_name)
        return key_msvc(d, msvc_name)[2:] if d else None

    by_name = {}
    for n, va in va_any.items():
        p = plain(n)
        if p:
            by_name.setdefault(p, va)
    cmds = collections.defaultdict(list)
    placed = 0
    for o in objs:
        own = {plain(n): va for n, va in va_src.get('Source/' + o[:-2].replace('__', '/'), {}).items()}
        for line in run(['llvm-objdump', '-t', os.path.join(objdir, o)]).split('\n'):
            m = re.match(r'[0-9a-f]+ (.)\s+O (\.(?:rodata|data|bss)\.\S+)\s+[0-9a-f]+ (?:\.hidden )?(\S+)$', line)
            if not m:
                continue
            sec, sym = m.group(2), m.group(3)
            d = demangle_itanium([sym])[sym] if sym.startswith('_Z') else sym
            va = own.get(d) if m.group(1) == 'l' else by_name.get(d, own.get(d))
            if va is None:
                continue
            kind = 'rodata' if sec.startswith('.rodata') else 'data'
            cmds[o].append('--rename-section=%s=.%s.iblis.%08X' % (sec, kind, va))
            placed += 1
    with open(os.path.join(out, 'objcopy_layout.sh'), 'w') as f:
        f.write('#!/bin/sh\nset -e\n')
        for o, c in sorted(cmds.items()):
            f.write('llvm-objcopy %s %s\n' % (' '.join(sorted(set(c))), os.path.join(objdir, o)))
    with open(os.path.join(out, 'layout.ld'), 'w') as f:
        f.write('/* Generated by tools/linux_link.py: 1.14d\'s data order (x64/link/link_layout.txt). */\n'
                'SECTIONS { .rodata.iblis : { *(SORT_BY_NAME(.rodata.iblis.*)) } } INSERT AFTER .rodata;\n'
                'SECTIONS { .data.iblis : { *(SORT_BY_NAME(.data.iblis.*)) } } INSERT AFTER .data;\n')
    print('globals in 1.14d\'s order: %d' % placed)


def main():
    if sys.argv[1] == '--fold':
        fold_copies(sys.argv[2], sys.argv[3])
        layout(sys.argv[2], sys.argv[3])
        return lists(sys.argv[2], sys.argv[3], 2)
    lists(sys.argv[1], sys.argv[2], 1)


def lists(objdir, out, phase):
    """Phase 1 writes the objcopy commands; phase 2 (over the objects they changed, where the exported statics are
    now external) the linker's arguments."""
    os.makedirs(out, exist_ok=True)
    objs = sorted(f for f in os.listdir(objdir) if f.endswith('.o'))
    src_of = {o: 'Source/' + o[:-2].replace('__', '/') for o in objs}
    obj_of_src = {v: k for k, v in src_of.items()}
    defs = collections.defaultdict(list)     # raw name -> [obj] (global definitions)
    locs = collections.defaultdict(list)     # raw name -> [obj] (local definitions)
    undef = collections.defaultdict(list)
    for o in objs:
        for name, typ in nm(os.path.join(objdir, o)):
            if typ == 'U':
                undef[name].append(o)
            elif typ in 'TDBRVWCtdbrv':
                (defs if typ.isupper() else locs)[name].append(o)
    allnames = sorted(set(defs) | set(locs) | set(undef))
    dem = demangle_itanium(allnames)
    by_key = collections.defaultdict(set)
    for n in allnames:
        by_key[key_elf(dem[n])].add(n)

    # The Windows lists
    comdat = [l.split() for l in open(os.path.join(LINK, 'comdat_any.txt')) if l.strip() and not l.startswith('#')]
    aliases = re.findall(r'/alternatename:([^=]+)=([^"]+)"', open(os.path.join(LINK, 'link_aliases.cpp')).read())
    # and the game source's own /alternatename pragmas (x64 names since patch 0017), which Clang ignores on Linux
    for d, _, files in os.walk(os.path.join(ROOT, 'x64', 'tree', 'Source')):
        for fn in files:
            if fn.lower().endswith(('.cpp', '.c', '.h')):
                text = open(os.path.join(d, fn), encoding='latin-1').read()
                if '/alternatename:' in text:
                    aliases += re.findall(r'/alternatename:([^=]+)=([^"]+)"', text)
    retarget = [l.split() for l in open(os.path.join(LINK, 'link_retarget.txt')) if l.strip() and not l.startswith('#')]
    msvc = set()
    for w in comdat:
        msvc.add(w[-1])
    for a, b in aliases:
        msvc.add(a); msvc.add(b)
    for w in retarget:
        msvc.add(w[0]); msvc.add(w[1])
    mdem = demangle_msvc(sorted(n for n in msvc if n.startswith('?')))

    special = {'??_7type_info@@6B@': 'iblis_type_info_vftable',             # type_info's vtable (RTTI records)
               '??_FUnicode@@QEAAXXZ': 'iblis_unicode_default_closure',      # Unicode's default constructor closure
               '??_H@YAXPEAX_K1P6APEAX0@Z@Z': 'iblis_vector_constructor'}    # the vector constructor iterator

    def elf_names(msvc_name):
        if msvc_name in special:
            return {special[msvc_name]}
        if msvc_name.startswith('??_F'):   # a class's default constructor closure: its default constructor
            m = re.match(r'\?\?_F(\w+)@@', msvc_name)
            if m:
                return by_key.get('f:%s::%s()' % (m.group(1), m.group(1)), set())
        if not msvc_name.startswith('?'):
            k = 'v:' + msvc_name if True else None
            hits = set(n for n in (msvc_name,) if n in dem)
            # a C name, or a C++ function of that name with any signature is not the same symbol
            return hits
        d = mdem.get(msvc_name)
        if not d:
            return set()
        return by_key.get(key_msvc(d, msvc_name), set())

    layout_names = [l.split('#')[0].split()[1] for l in open(os.path.join(LINK, 'link_layout.txt'))
                    if len(l.split('#')[0].split()) == 3 and l.split()[1].startswith('?')]
    ldem = demangle_msvc(sorted(set(layout_names)))

    def elf_names_static(msvc_name):
        d = ldem.get(msvc_name)
        return by_key.get(key_msvc(d, msvc_name), set()) if d else set()

    report, cmds, linkargs = [], collections.defaultdict(list), []
    miss = collections.Counter()
    # comdat_any: identical copies (select-any) -> weak everywhere; drop -> weak in that object; local; export
    for w in comdat:
        if len(w) == 1:
            for n in elf_names(w[0]):
                for o in defs.get(n, []):
                    cmds[o].append('--weaken-symbol=' + n)
            if not elf_names(w[0]):
                miss['comdat'] += 1; report.append('comdat: no ELF name for ' + w[0])
        else:
            kind, src, sym = w
            o = obj_of_src.get(src)
            names = elf_names(sym)
            if not o or not names:
                miss[kind] += 1; report.append('%s: %s %s not found' % (kind, src, sym)); continue
            for n in names:
                if kind == 'drop':
                    if o in defs.get(n, []):
                        cmds[o].append('--weaken-symbol=' + n)
                elif kind == 'local':
                    cmds[o].append('--localize-symbol=' + n)
                elif kind == 'export':
                    if n.startswith('_ZL'):          # an internal C++ name: given its external one
                        g = dem[n] if '(' not in dem[n] else '_Z' + n[3:]   # a variable's is its plain name
                        cmds[o].append('--redefine-sym=%s=%s' % (n, g))
                        cmds[o].append('--globalize-symbol=' + n)   # objcopy matches the name before renaming
                    else:
                        cmds[o].append('--globalize-symbol=' + n)
    # link_layout.txt's lines with a source name a file's own global (a static by its address comment) that other
    # files refer to by name: exported as comdat_any.txt's export lines are, where it is referred to.
    for line in open(os.path.join(LINK, 'link_layout.txt')):
        w = line.split('#')[0].split()
        if len(w) != 3:
            continue
        o = obj_of_src.get(w[0])
        if not o:
            continue
        for n in elf_names_static(w[1]):
            if n.startswith('_ZL') and o in locs.get(n, []):
                g = dem[n] if '(' not in dem[n] else '_Z' + n[3:]
                if g in undef and g not in defs:
                    cmds[o].append('--redefine-sym=%s=%s' % (n, g))
                    cmds[o].append('--globalize-symbol=' + n)
    # A function declared first without `static` and defined `static`: Clang keeps the first declaration's (external)
    # linkage, MSVC the definition's (internal). The object's copy is made local, as MSVC's is.
    tree = os.path.join(ROOT, 'x64', 'tree')
    for o in objs:
        path = os.path.join(tree, src_of[o])
        if not os.path.exists(path):
            continue
        text = open(path, encoding='latin-1').read()
        statics = set(re.findall(r'^static\b[^;{}()]*?\b(\w+)\s*\([^;]*$', text, re.M))
        # an overload defined without `static` in the same file keeps the name external
        statics -= set(re.findall(r'^(?!static\b)(?:[A-Za-z_][\w:<>*& ]*?\s)?(\w+)\s*\([^;]*$', text, re.M))
        for n, olist in defs.items():
            if o in olist and n.startswith('_Z'):
                base = re.match(r'([\w:~]+)\(', dem[n] or '')
                if base and base.group(1).split('::')[-1] in statics:
                    cmds[o].append('--localize-symbol=' + n)
    # The C names the game's files take renamed on Linux (msvc_compat.h's Winsock and C library names, runtime2005.h's):
    # an alias to one goes where the game's own calls go (sub_006B0186_Select to IblisWin_select, not the C library's
    # select, which knows nothing of Winsock's fd_set)
    renames = {}
    for h in (os.path.join(ROOT, 'engine', 'platform', 'linux', 'msvc_compat.h'),
              os.path.join(ROOT, 'x64', 'tree', 'Source', 'Runtime', 'runtime2005.h')):
        renames.update(re.findall(r'^#define (\w+) ((?:IblisWin|IblisCrt|Iblis2005)_\w+)\s*$', open(h).read(), re.M))
    aliases = [(a, renames.get(b, b)) for a, b in aliases]
    # aliases: an unresolved reference bound to another definition
    defined = set(defs) | {n for n in locs}
    for a, b in aliases:
        an, bn = elf_names(a), elf_names(b)
        for x in an:
            if x in undef and x not in defs:
                tgt = [y for y in bn if y in defs] or ([b] if b in defs else [])
                if tgt:
                    linkargs.append('--defsym=%s=%s' % (x, tgt[0]))
                else:
                    miss['alias-target'] += 1; report.append('alias: no definition for %s (for %s)' % (b, a))
        if not an:
            miss['alias'] += 1
    # An alias whose target is the C library's (Microsoft's runtime names for exit, memset, memcpy ...): a jump to
    # it, in OUT/thunks.s (a linker symbol can't name a shared library's function).
    arch = os.environ.get('LINUX_ARCH', 'x86_64')
    libc_paths = os.environ.get('LINUX_LIBC_LIBS', '/lib/x86_64-linux-gnu/libc.so.6 /lib/x86_64-linux-gnu/libm.so.6').split()
    runtime_paths = os.environ.get(
        'LINUX_RUNTIME_LIBS',
        '/lib/x86_64-linux-gnu/libstdc++.so.6 /lib/x86_64-linux-gnu/libgcc_s.so.1 /lib64/ld-linux-x86-64.so.2',
    ).split()
    libc = set()
    for lib in libc_paths:
        if os.path.exists(lib):
            for line in run(['llvm-nm', '-D', '--defined-only', lib]).split('\n'):
                w = line.split()
                if len(w) >= 3 and w[1] in 'TiW':
                    libc.add(w[2].split('@')[0])
    thunks = {}
    for a, b in aliases:
        for x in elf_names(a):
            if x in undef and x not in defs and not any(y in defs for y in elf_names(b)) and (b in libc or b == 'atexit'):
                thunks[x] = b
    for w in retarget:
        an, bn = elf_names(w[0]), elf_names(w[1])
        for x in an:
            if x in undef and x not in defs and bn:
                linkargs.append('--defsym=%s=%s+%s' % (x, sorted(bn)[0], w[2]))

    # What is still unresolved: names whose only references are in inline functions MSVC never emitted (the Linux
    # build emits every inline function where it is defined). Each is bound to iblis_unreachable_linux, and listed.
    bound = {a[len('--defsym='):].split('=')[0] for a in linkargs} | set(thunks)
    runtime = set(libc)
    for lib in runtime_paths + libc_paths:
        if os.path.exists(lib):
            for line in run(['llvm-nm', '-D', '--defined-only', lib]).split('\n'):
                w = line.split()
                if len(w) >= 3:
                    runtime.add(w[2].split('@')[0])
    # and the static libraries linked beside the objects (LINUX_LINK_LIBS: SDL 3)
    for lib in os.environ.get('LINUX_LINK_LIBS', '').split():
        if not os.path.exists(lib):
            continue
        nm_args = ['llvm-nm', '-D', '--defined-only', lib] if lib.endswith('.so') else ['llvm-nm', '--defined-only', '--extern-only', lib]
        for line in run(nm_args).split('\n'):
            w = line.split()
            if len(w) >= 3:
                runtime.add(w[2].split('@')[0])
    unreachable = sorted(n for n in undef if n not in defs and n not in bound and n not in runtime
                         and n not in ('__dso_handle', 'atexit', '_GLOBAL_OFFSET_TABLE_'))
    for n in unreachable:
        linkargs.append('--defsym=%s=iblis_unreachable_linux' % n)
        report.append('unreachable: %s (%s)' % (n, dem.get(n, n)))
    if phase == 2:
        with open(os.path.join(out, 'thunks.s'), 'w') as f:
            f.write('# Generated by tools/linux_link.py: aliases whose targets are the C library\'s.\n.text\n')
            for x, b in sorted(thunks.items()):
                if arch == 'aarch64':
                    f.write('.globl "%s"\n.type "%s",%%function\n"%s":\n    b %s\n' % (x, x, x, b))
                else:
                    f.write('.globl "%s"\n.type "%s",@function\n"%s":\n    jmp %s%s\n' % (x, x, x, b, '' if b == 'atexit' else '@PLT'))
        with open(os.path.join(out, 'link.args'), 'w') as f:
            f.write('\n'.join(sorted(set(linkargs))) + '\n')
        with open(os.path.join(out, 'report.txt'), 'a') as f:
            f.write('\n'.join(sorted(set(r for r in report if r.startswith('unreachable:')))) + '\n')
        print('link arguments: %d; bound to iblis_unreachable_linux: %d' % (len(set(linkargs)), len(unreachable)))
        return
    with open(os.path.join(out, 'objcopy.sh'), 'w') as f:
        f.write('#!/bin/sh\nset -e\n')
        for o, c in sorted(cmds.items()):
            f.write('llvm-objcopy %s %s\n' % (' '.join(sorted(set(c))), os.path.join(objdir, o)))
    with open(os.path.join(out, 'report.txt'), 'w') as f:
        f.write('\n'.join(report) + '\n')
    print('objects changed: %d; not found: %s' % (len(cmds), dict(miss)))


if __name__ == '__main__':
    main()
