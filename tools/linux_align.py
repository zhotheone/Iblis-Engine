#!/usr/bin/env python3
"""Gives the game's global arrays their natural alignment in a Linux build's LLVM IR (docs/LINUX.md, L4).

    python3 tools/linux_align.py IN.ll OUT.ll

Clang aligns every global array of 16 bytes or more to 16 on x86-64 (System V's rule, and Clang's on Windows too);
MSVC aligns an array only as its elements need. 1.14d's code reads some tables past their ends or before their
starts into the global next to them (DRLGOUTDOORS_GetBorderLevelPrestId reads gaBorderIndices[-3]), so the
neighbour has to sit where MSVC puts it: right after the table, with no padding. tools/linux_link.py lays the
globals out in 1.14d's order; this keeps Clang from padding them apart, and from assuming the 16 when it generates
code (a 16-byte-aligned SSE store to an array MSVC would place 4-aligned would fault).

The IR is the front end's (-O0, without optnone, so the optimiser runs afterwards on the corrected module): each
array global, defined or declared, whose alignment is 16 but whose element type needs less gets its element's
ABI alignment, and the module's references that state `align 16` for it or for an element of it get the same.
"""
import re
import sys

SCALAR = {'i1': 1, 'i8': 1, 'i16': 2, 'i32': 4, 'i64': 8, 'i128': 16, 'ptr': 8, 'half': 2, 'float': 4, 'double': 8,
          'x86_fp80': 16, 'fp128': 16}


def split_top(s):
    """The comma-separated members of a type list, at the top level."""
    out, depth, cur = [], 0, ''
    for c in s:
        if c in '{[<(':
            depth += 1
        elif c in '}]>)':
            depth -= 1
        if c == ',' and depth == 0:
            out.append(cur.strip())
            cur = ''
        else:
            cur += c
    if cur.strip():
        out.append(cur.strip())
    return out


def balanced(s):
    """The type at the start of S: a bracketed one whole, else its first word."""
    if not s or s[0] not in '[<{':
        return s.split(' ')[0] if s else ''
    depth = 0
    for k, c in enumerate(s):
        if c in '[<{(':
            depth += 1
        elif c in ']>})':
            depth -= 1
            if depth == 0:
                return s[:k + 1]
    return ''


def align_of(t, structs, ignore_packed=False):
    t = t.strip()
    if t in SCALAR:
        return SCALAR[t]
    m = re.match(r'\[(\d+) x (.*)\]$', t)
    if m:
        return align_of(m.group(2), structs)
    m = re.match(r'<(\d+) x (.*)>$', t)       # a vector
    if m:
        return min(16, int(m.group(1)) * align_of(m.group(2), structs))
    if t.startswith('<{') and t.endswith('}>'):   # packed; an initializer's own layout of an array keeps its elements'
        return max([align_of(x, structs) for x in split_top(t[2:-2])] or [1]) if ignore_packed else 1
    if t.startswith('{') and t.endswith('}'):
        return max([align_of(x, structs) for x in split_top(t[1:-1])] or [1])
    if t.startswith('%'):
        body = structs.get(t)
        if body is None or body == 'opaque':
            return 16    # unknown: leave the 16
        return align_of(body, structs)
    return 16


def lower_elements(lines, changed):
    """The accesses through a pointer into a changed array (an element's address, or a member of one)."""
    local = {}
    for i, line in enumerate(lines):
        if line.startswith('define '):
            local = {}
        m = re.match(r'\s+(%[\w.]+) = getelementptr .*?\bptr ([@%][\w.$"\-]+)', line)
        a = m and (changed.get(m.group(2)) or local.get(m.group(2)))
        if a:
            local[m.group(1)] = a
        elif local and 'align 16' in line:
            for name, a in local.items():
                if name in line:
                    line = re.sub(r'align 16 %s(?![\w.])' % re.escape(name), 'align %d %s' % (a, name), line)
                    line = re.sub(r'(ptr %s), align 16\b' % re.escape(name), r'\1, align %d' % a, line)
            lines[i] = line
    return lines


def main():
    text = open(sys.argv[1]).read()
    structs = {}
    for m in re.finditer(r'^(%[\w.$"\-:<>]+) = type (.*)$', text, re.M):
        structs[m.group(1)] = m.group(2).strip()
    changed = {}
    lines = text.split('\n')
    for i, line in enumerate(lines):
        m = re.match(r'^(@[\w.$"\-]+) = .*?\b(global|constant) ', line)
        if not m or not line.endswith(', align 16') and ', align 16,' not in line:
            continue
        typ = balanced(line[m.end():])
        if not typ or not (typ.startswith('[') or typ.startswith('<{')):
            continue
        a = align_of(typ, structs, ignore_packed=True)
        if a >= 16:
            continue
        lines[i] = line.replace(', align 16', ', align %d' % a, 1)
        changed[m.group(1)] = a
    text = '\n'.join(lines)
    for name, a in changed.items():
        text = re.sub(r'align 16 %s\b' % re.escape(name), 'align %d %s' % (a, name), text)
        text = re.sub(r'(ptr %s), align 16\b' % re.escape(name), r'\1, align %d' % a, text)
    text = '\n'.join(lower_elements(text.split('\n'), changed))
    open(sys.argv[2], 'w').write(text)


if __name__ == '__main__':
    main()
