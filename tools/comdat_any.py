#!/usr/bin/env python3
"""Let the linker keep one of several identical copies of a function.

Iblis Codex keeps some functions in more than one file: a copy compiled next to its call sites so their code comes
out as 1.14d's did. The byte-exact build places only the original; an ordinary link sees each copy as a definition
of the same name (LNK2005). Where every copy compiles to the same code, they are one function, as in 1.14d, and the
linker may keep any one of them.

With /Gy each function is a COMDAT section. This marks the listed symbols' COMDAT sections IMAGE_COMDAT_SELECT_ANY
in the given objects, so the linker keeps one and drops the rest. The list (cmake/comdat_any.txt) is written by
tools/dup_report.py from a build, and holds only symbols whose copies were compared identical; it is regenerated
after each sync, like Source/Main/link_aliases.cpp.

Two more kinds of line, written by tools/static_export.py: "export SOURCE SYMBOL" makes that object's static
definition external (a static of one 1.14d object that Codex's pieces of the object refer to by name), and
"local SOURCE SYMBOL" (written by dup_report.py) makes that object's copy local to it, and "drop SOURCE SYMBOL" also takes a static copy (the piece's own copy then refers to the exported one).

A file link_bss.txt next to the list (written by tools/link_aliases.py) holds "SYMBOL OFFSET" lines: 1.14d's
zero-initialised globals, each object's definition of one dropped and every reference pointed into one block laid
out as 1.14d's .bss (iblis_bss_image).

A file link_retarget.txt next to the list (written by tools/link_aliases.py) holds "SYMBOL TARGET OFFSET" lines:
every object's references to SYMBOL are pointed at TARGET+OFFSET (a name for a place inside a global, which
/alternatename can't express).

usage: comdat_any.py LIST OBJ_OR_DIR...   (run before each static library is archived; a directory is searched for
                                          .obj files; changes nothing else)
"""
import collections
import os
import struct
import sys

SELECT_ANY = 2
BIGOBJ_CLASSID = bytes.fromhex("c7a1bad1eebaa94baf20faf66aa4dcb8")


def coff_layout(data):
    """(symbol table offset, symbol count, symbol record size, section-number size) of a COFF object, plain or
    /bigobj."""
    if data[:4] == b"\x00\x00\xff\xff" and data[12:28] == BIGOBJ_CLASSID:
        nsec, symptr, nsym = struct.unpack_from("<III", data, 44)
        return symptr, nsym, 20, 4
    symptr, nsym = struct.unpack_from("<II", data, 8)
    return symptr, nsym, 18, 2


def mark(path, wanted):
    data = bytearray(open(path, "rb").read())
    symptr, nsym, rec, secsize = coff_layout(data)
    strtab = symptr + nsym * rec

    def name(off):
        raw = data[off:off + 8]
        if raw[:4] == b"\0\0\0\0":
            s = strtab + struct.unpack_from("<I", raw, 4)[0]
            return data[s:data.index(b"\0", s)].decode("latin-1")
        return raw.rstrip(b"\0").decode("latin-1")

    # each section's definition record (the aux record of its section symbol) and the symbols defined in it
    secdef = {}
    want_sec = set()
    i = 0
    while i < nsym:
        off = symptr + i * rec
        sec = struct.unpack_from("<i" if secsize == 4 else "<h", data, off + 12)[0]
        typ_off = off + 8 + 4 + secsize
        storage = data[typ_off + 2]
        naux = data[typ_off + 3]
        nm = name(off)
        if storage == 3 and naux >= 1 and sec > 0 and nm.startswith("."):      # a section symbol: aux = definition
            secdef.setdefault(sec, off + rec)
        if storage == 2 and sec > 0 and nm in wanted:                         # an external defined here
            want_sec.add(sec)
        i += 1 + naux
    changed = 0
    for sec in want_sec:
        aux = secdef.get(sec)
        if aux is None:
            continue
        sel_off = aux + 14                     # Length 4, NumRelocs 2, NumLines 2, CheckSum 4, Number 2, Selection 1
        if data[sel_off] not in (0, SELECT_ANY):
            data[sel_off] = SELECT_ANY
            changed += 1
    if changed:
        open(path, "wb").write(bytes(data))
    return changed


IMAGE_SCN_LNK_REMOVE = 0x800


def machine_of(data):
    """The COFF machine of an object, plain or /bigobj (0x14C x86, 0x8664 x64)."""
    if data[:4] == b"\0\0\xff\xff" and data[12:28] == BIGOBJ_CLASSID:
        return struct.unpack_from("<H", data, 6)[0]
    return struct.unpack_from("<H", data, 0)[0]


def reloc_size(data, ro):
    """How many bytes the relocation record at ro patches: 8 for AMD64 ADDR64, else 4."""
    return 8 if machine_of(data) == 0x8664 and struct.unpack_from("<H", data, ro + 8)[0] == 0x01 else 4


def section_headers(data):
    """Offset of the section table and the section count."""
    if data[:4] == b"\x00\x00\xff\xff" and data[12:28] == BIGOBJ_CLASSID:
        return 56, struct.unpack_from("<I", data, 44)[0]
    nsec = struct.unpack_from("<H", data, 2)[0]
    opt = struct.unpack_from("<H", data, 16)[0]
    return 20 + opt, nsec


def drop(path, wanted):
    """Turn this object's copies of the wanted functions into references to the one definition elsewhere.

    The copy's own symbol becomes local (static: it stays the leader of its COMDAT section, which nothing outside
    can then bind to), and a new undefined external symbol of the same name is added; every relocation in the
    object that pointed at the copy now points at that external, so the object's calls bind by name to the
    definition another object exports. Returns how many were dropped."""
    with open(path, "rb") as obj:
        data = bytearray(obj.read())
    symptr, nsym, rec, secsize = coff_layout(data)
    strtab = symptr + nsym * rec
    shoff, nsec = section_headers(data)
    secfmt = "<i" if secsize == 4 else "<h"

    def name(off):
        raw = data[off:off + 8]
        if raw[:4] == b"\0\0\0\0":
            s = strtab + struct.unpack_from("<I", raw, 4)[0]
            return data[s:data.index(b"\0", s)].decode("latin-1")
        return raw.rstrip(b"\0").decode("latin-1")

    remap = {}                                     # old symbol index -> new external's index
    added = []
    changed = False
    i = 0
    while i < nsym:
        off = symptr + i * rec
        sec = struct.unpack_from(secfmt, data, off + 12)[0]
        storage = data[off + 12 + secsize + 2]
        naux = data[off + 12 + secsize + 3]
        nm = name(off)
        if storage in (2, 3) and sec > 0 and not nm.startswith(".") and nm in wanted and not (storage == 3 and naux):
            ext = bytearray(rec)
            ext[0:8] = data[off:off + 8]                               # the same name (short, or string offset)
            struct.pack_into("<H", ext, 12 + secsize, struct.unpack_from("<H", data, off + 12 + secsize)[0])
            ext[12 + secsize + 2] = 2                                  # external, undefined (section 0, value 0)
            remap[i] = nsym + len(added)
            added.append(bytes(ext))
            if storage == 2:
                changed = True
            data[off + 12 + secsize + 2] = 3                           # the copy itself: static
        i += 1 + naux
    if not remap:
        return 0
    for k in range(nsec):
        hdr = shoff + k * 40
        relptr = struct.unpack_from("<I", data, hdr + 24)[0]
        nrel = struct.unpack_from("<H", data, hdr + 32)[0]
        ch = struct.unpack_from("<I", data, hdr + 36)[0]
        if ch & 0x01000000:                                            # IMAGE_SCN_LNK_NRELOC_OVFL
            nrel = struct.unpack_from("<I", data, relptr)[0]
        for r in range(nrel):
            ro = relptr + r * 10
            idx = struct.unpack_from("<I", data, ro + 4)[0]
            if idx in remap:
                struct.pack_into("<I", data, ro + 4, remap[idx])
                changed = True
    # A reused object already has local copies with no references. Growing its symbol table would shift layout's padded data.
    if not changed:
        return 0
    # the new symbols go after the old ones, ahead of the string table (whose offsets don't change)
    out = data[:strtab] + b"".join(added) + data[strtab:]
    if secsize == 4:
        struct.pack_into("<I", out, 52, nsym + len(added))
    else:
        struct.pack_into("<I", out, 12, nsym + len(added))
    with open(path, "wb") as obj:
        obj.write(out)
    return len(remap)


def localize(path, wanted):
    """Make this object's external definitions of the wanted symbols local (static): its own calls keep binding to
    its own copy, and the copy no longer meets the other objects' copies in the link."""
    data = bytearray(open(path, "rb").read())
    symptr, nsym, rec, secsize = coff_layout(data)
    strtab = symptr + nsym * rec
    secfmt = "<i" if secsize == 4 else "<h"

    def name(off):
        raw = data[off:off + 8]
        if raw[:4] == b"\0\0\0\0":
            s = strtab + struct.unpack_from("<I", raw, 4)[0]
            return data[s:data.index(b"\0", s)].decode("latin-1")
        return raw.rstrip(b"\0").decode("latin-1")

    changed = 0
    i = 0
    while i < nsym:
        off = symptr + i * rec
        sec = struct.unpack_from(secfmt, data, off + 12)[0]
        storage = data[off + 12 + secsize + 2]
        naux = data[off + 12 + secsize + 3]
        if storage == 2 and sec > 0 and name(off) in wanted:
            data[off + 12 + secsize + 2] = 3
            changed += 1
        i += 1 + naux
    if changed:
        open(path, "wb").write(bytes(data))
    return changed


def export(path, wanted):
    """Make this object's static definitions of the wanted symbols external, so other objects bind to them."""
    data = bytearray(open(path, "rb").read())
    symptr, nsym, rec, secsize = coff_layout(data)
    strtab = symptr + nsym * rec
    secfmt = "<i" if secsize == 4 else "<h"

    def name(off):
        raw = data[off:off + 8]
        if raw[:4] == b"\0\0\0\0":
            s = strtab + struct.unpack_from("<I", raw, 4)[0]
            return data[s:data.index(b"\0", s)].decode("latin-1")
        return raw.rstrip(b"\0").decode("latin-1")

    changed = 0
    i = 0
    while i < nsym:
        off = symptr + i * rec
        sec = struct.unpack_from(secfmt, data, off + 12)[0]
        storage = data[off + 12 + secsize + 2]
        naux = data[off + 12 + secsize + 3]
        if storage == 3 and naux == 0 and sec > 0 and name(off) in wanted:
            data[off + 12 + secsize + 2] = 2
            changed += 1
        i += 1 + naux
    if changed:
        open(path, "wb").write(bytes(data))
    return changed


def retarget(path, wanted):
    """Point this object's references to the wanted symbols at another symbol, at an offset: {symbol: (target,
    offset)}. The undefined symbol is renamed to the target (so nothing of the old name is left for the linker to
    look for), and the offset is added to the value each relocation to it holds in place (x86 COFF keeps the addend
    in the section's bytes). Returns how many symbols were retargeted."""
    data = bytearray(open(path, "rb").read())
    symptr, nsym, rec, secsize = coff_layout(data)
    strtab = symptr + nsym * rec
    shoff, nsec = section_headers(data)
    secfmt = "<i" if secsize == 4 else "<h"
    strsize = struct.unpack_from("<I", data, strtab)[0]
    newstr = bytearray()
    placed = {}

    machine = machine_of(data)
    def name(off):
        raw = data[off:off + 8]
        if raw[:4] == b"\0\0\0\0":
            s = strtab + struct.unpack_from("<I", raw, 4)[0]
            return data[s:data.index(b"\0", s)].decode("latin-1")
        return raw.rstrip(b"\0").decode("latin-1")

    offset_of = {}                                 # symbol index -> offset to add
    i = 0
    while i < nsym:
        off = symptr + i * rec
        sec = struct.unpack_from(secfmt, data, off + 12)[0]
        value = struct.unpack_from("<I", data, off + 8)[0]
        storage = data[off + 12 + secsize + 2]
        naux = data[off + 12 + secsize + 3]
        nm = name(off)
        if storage == 2 and sec == 0 and value == 0 and nm in wanted:
            tgt, k = wanted[nm]
            if machine == 0x8664 and tgt.startswith("_iblis_"):
                tgt = tgt[1:]                      # x64 C names have no leading underscore
            b = tgt.encode("latin-1")
            if len(b) <= 8:
                data[off:off + 8] = b.ljust(8, b"\0")
            else:
                if tgt not in placed:
                    placed[tgt] = strsize + len(newstr); newstr.extend(b + b"\0")
                struct.pack_into("<II", data, off, 0, placed[tgt])
            offset_of[i] = k
        i += 1 + naux
    if not offset_of:
        return 0
    for s in range(nsec):
        hdr = shoff + s * 40
        raw = struct.unpack_from("<I", data, hdr + 20)[0]
        relptr = struct.unpack_from("<I", data, hdr + 24)[0]
        nrel = struct.unpack_from("<H", data, hdr + 32)[0]
        ch = struct.unpack_from("<I", data, hdr + 36)[0]
        first = 0
        if ch & 0x01000000:
            nrel = struct.unpack_from("<I", data, relptr)[0]; first = 1
        for r in range(first, nrel):
            ro = relptr + r * 10
            k = offset_of.get(struct.unpack_from("<I", data, ro + 4)[0])
            if k:
                typ = struct.unpack_from("<H", data, ro + 8)[0]
                at = raw + struct.unpack_from("<I", data, ro)[0]
                if machine == 0x8664 and typ == 0x01:     # AMD64 ADDR64: a 64-bit addend in place
                    struct.pack_into("<q", data, at, struct.unpack_from("<q", data, at)[0] + k)
                elif (machine == 0x8664 and 0x02 <= typ <= 0x09) or (machine != 0x8664 and typ in (0x06, 0x07, 0x14)):
                    # AMD64 ADDR32, ADDR32NB, REL32 and REL32_1..5; x86 DIR32, DIR32NB, REL32: a 32-bit addend
                    struct.pack_into("<i", data, at, struct.unpack_from("<i", data, at)[0] + k)
    data[strtab + strsize:strtab + strsize] = newstr
    struct.pack_into("<I", data, strtab, strsize + len(newstr))
    open(path, "wb").write(bytes(data))
    return len(offset_of)


IMAGE_SCN_LNK_COMDAT = 0x1000


def layout(path, va_of, next_of):
    """Give each data COMDAT section of this object the 1.14d place of the global it holds: named after its
    address (.data$d2<VA>, .rdata$d2<VA>, so the linker sorts them in 1.14d's order), aligned on 1 byte, and
    exactly as long as 1.14d's slot for it, up to the next global's address (next_of): a zero tail longer than the
    slot is cut, a slot longer than the global is padded with zeros. Then every global starts where 1.14d's did
    relative to its neighbours, and code that reads one global as part of the one before (a menu header whose
    last fields are the next record, a count read with the table after it) reads what it read in 1.14d.
    va_of: {symbol: VA} (cmake/link_layout.txt, from Codex's map)."""
    data = bytearray(open(path, "rb").read())
    symptr, nsym, rec, secsize = coff_layout(data)
    strtab = symptr + nsym * rec
    shoff, nsec = section_headers(data)
    secfmt = "<i" if secsize == 4 else "<h"
    strsize = struct.unpack_from("<I", data, strtab)[0]

    def name(off):
        raw = data[off:off + 8]
        if raw[:4] == b"\0\0\0\0":
            s = strtab + struct.unpack_from("<I", raw, 4)[0]
            return data[s:data.index(b"\0", s)].decode("latin-1")
        return raw.rstrip(b"\0").decode("latin-1")

    rename, secaux = {}, {}
    i = 0
    while i < nsym:
        off = symptr + i * rec
        sec = struct.unpack_from(secfmt, data, off + 12)[0]
        storage = data[off + 12 + secsize + 2]
        naux = data[off + 12 + secsize + 3]
        nm = name(off)
        if storage == 3 and naux >= 1 and sec > 0 and nm.startswith("."):
            secaux.setdefault(sec, off + rec)
        elif storage in (2, 3) and sec > 0 and not naux and struct.unpack_from("<I", data, off + 8)[0] == 0:
            va = va_of.get(nm)
            if va is not None:
                rename.setdefault(sec, va)
        i += 1 + naux
    newstr, tail = bytearray(), bytearray()
    end = len(data)
    changed = 0
    for sec, va in rename.items():
        hdr = shoff + (sec - 1) * 40
        ch = struct.unpack_from("<I", data, hdr + 36)[0]
        raw = bytes(data[hdr:hdr + 8]).rstrip(b"\0").decode("latin-1")
        if not (ch & IMAGE_SCN_LNK_COMDAT) or raw not in (".data", ".rdata"):
            continue                               # only a global of its own section (/Gw) moves
        size, ptr = struct.unpack_from("<II", data, hdr + 16)
        relptr, nrel = struct.unpack_from("<I", data, hdr + 24)[0], struct.unpack_from("<H", data, hdr + 32)[0]
        slot = next_of.get(va, 0) - va
        if 0 < slot < size and machine_of(data) != 0x8664:
            # (x64: never cut. A global that holds a pointer is longer than its 1.14d slot, and its zero tail is
            # still its own)
            reach = max([struct.unpack_from("<I", data, relptr + r * 10)[0] + reloc_size(data, relptr + r * 10)
                         for r in range(nrel)] or [0])
            if reach <= slot and not any(data[ptr + slot:ptr + size]):
                size = slot                        # the tail is zeros and nothing points into it: 1.14d's slot
        elif slot > size and slot - size < 0x10000:
            body = bytes(data[ptr:ptr + size]) + bytes(slot - size)
            struct.pack_into("<I", data, hdr + 20, end + len(tail))   # the padded body goes at the file's end
            tail.extend(body)
            size = slot
        struct.pack_into("<I", data, hdr + 16, size)
        if sec in secaux:
            struct.pack_into("<I", data, secaux[sec], size)          # the COMDAT's length
        ch = (ch & ~0x00F00000) | 0x00100000                         # IMAGE_SCN_ALIGN_1BYTES
        struct.pack_into("<I", data, hdr + 36, ch)
        full = ("%s$d2%08X" % (raw, va)).encode("latin-1")
        off = strsize + len(newstr)
        newstr.extend(full + b"\0")
        data[hdr:hdr + 8] = ("/%d" % off).encode("latin-1").ljust(8, b"\0")
        changed += 1
    if changed:
        data[strtab + strsize:strtab + strsize] = newstr
        struct.pack_into("<I", data, strtab, strsize + len(newstr))
        if tail:                                   # the string table grew in front of the end: move the bodies
            shift = len(newstr)
            for sec in rename:
                hdr = shoff + (sec - 1) * 40
                p = struct.unpack_from("<I", data, hdr + 20)[0]
                if p >= end:
                    struct.pack_into("<I", data, hdr + 20, p + shift)
            data.extend(tail)
        open(path, "wb").write(bytes(data))
    return changed


def source_key(path):
    """List source name or compiler object path -> (module, stem).

    VS puts objects at <target>.dir/<config>/<file>.obj, losing the source folders that the list and other generators
    keep; its module name and the file's stem are enough to match them.
    """
    s = path.replace(os.sep, "/")
    module = ""
    if ".dir/" in s:
        prefix, s = s.split(".dir/", 1)
        module = prefix.rsplit("/", 1)[-1]
        if module in ("Game", "replay_engine"):    # VS compiles Source/Main into both programs
            module = "Main"
    if s.startswith(("Release/", "Debug/", "RelWithDebInfo/", "MinSizeRel/")):
        s = s.split("/", 1)[1]
    if s.endswith(".obj"):
        s = s[:-4]
    parts = [p for p in s.split("/") if p and p != "."]
    if "Source" in parts:
        parts = parts[parts.index("Source") + 1:]
        if parts:
            module = parts[0]
    stem = os.path.splitext(parts[-1])[0] if parts else ""
    return module, stem


def main():
    lst, args = sys.argv[1], sys.argv[2:]
    wanted, drops, exports, locals_ = set(), {}, {}, {}
    for line in open(lst):
        line = line.split("#")[0].strip()
        if not line:
            continue
        w = line.split()
        if w[0] == "drop" and len(w) == 3:
            drops.setdefault(w[1], set()).add(w[2])
        elif w[0] == "local" and len(w) == 3:
            locals_.setdefault(w[1], set()).add(w[2])
        elif w[0] == "export" and len(w) == 3:
            exports.setdefault(w[1], set()).add(w[2])
        else:
            wanted.add(w[0])
    retargets = {}                                 # written by tools/link_aliases.py, next to the list
    rt = os.path.join(os.path.dirname(os.path.abspath(lst)), "link_retarget.txt")
    if os.path.exists(rt):
        for line in open(rt):
            w = line.split("#")[0].split()
            if len(w) == 3:
                retargets[w[0]] = (w[1], int(w[2], 0))
    va_of, va_src = {}, {}                         # written by tools/link_aliases.py, next to the list
    lf = os.path.join(os.path.dirname(os.path.abspath(lst)), "link_layout.txt")
    if os.path.exists(lf):
        for line in open(lf):
            w = line.split("#")[0].split()
            if len(w) == 2:
                va_of[w[0]] = int(w[1], 16)
            elif len(w) == 3:                      # a file's own global (a static, by its address comment)
                va_src.setdefault(w[0], {})[w[1]] = int(w[2], 16)
    vas = sorted(set(va_of.values()) | {v for d in va_src.values() for v in d.values()})
    next_of = {a: b for a, b in zip(vas, vas[1:])}
    bss, bss_src = {}, {}                          # 1.14d's zero-initialised globals: name -> offset in the image
    bf = os.path.join(os.path.dirname(os.path.abspath(lst)), "link_bss.txt")
    if os.path.exists(bf):
        for line in open(bf):
            w = line.split("#")[0].split()
            if len(w) == 2:
                bss[w[0]] = int(w[1], 0)
            elif len(w) == 3:                      # a file's own (a static, by its address comment)
                bss_src.setdefault(w[0], {})[w[1]] = int(w[2], 0)
    for n, off in bss.items():
        retargets.setdefault(n, ("_iblis_bss_image", off))
    # a file's own: other files that name it (an exported static) point there too, unless files disagree
    seen = collections.defaultdict(set)
    for d in bss_src.values():
        for n, off in d.items():
            seen[n].add(off)
    for n, offs in seen.items():
        if len(offs) == 1 and n not in retargets:
            retargets[n] = ("_iblis_bss_image", next(iter(offs)))
    drops = {source_key(k): v for k, v in drops.items()}
    exports = {source_key(k): v for k, v in exports.items()}
    locals_ = {source_key(k): v for k, v in locals_.items()}
    bss_src = {source_key(k): v for k, v in bss_src.items()}
    va_src = {source_key(k): v for k, v in va_src.items()}
    objs = []
    for a in args:
        if os.path.isdir(a):
            for dp, _, fs in os.walk(a):
                objs += [os.path.join(dp, f) for f in sorted(fs) if f.endswith(".obj")]
        else:
            objs.append(a)
    for o in objs:
        key = source_key(o)
        if key in drops:
            drop(o, drops[key])
        if key in exports:
            # a copy dropped for the definition Codex places isn't exported too (static_export.py can ask for both)
            export(o, exports[key] - drops.get(key, set()))
        if key in locals_:
            localize(o, locals_[key])
        own = bss_src.get(key, {})
        if bss or own:
            drop(o, set(bss) | set(own))           # this object's own copy: its references now go to the name
        if retargets or own:
            retarget(o, dict(retargets, **{n: ("_iblis_bss_image", off) for n, off in own.items()}))
        if va_of or key in va_src:
            layout(o, dict(va_of, **va_src.get(key, {})), next_of)
        mark(o, wanted)
    return 0


if __name__ == "__main__":
    sys.exit(main())
