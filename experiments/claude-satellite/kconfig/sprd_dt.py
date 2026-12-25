#!/usr/bin/env python3
"""sprd_dt.py — dt.img Spreadtrum (SM-T560 « gtelwifi ») et FDT minimal — Claude, 25/12/2026.

Format du dt.img (dtbToolSPRD / dtbToolCM, recoupé avec denizkoekden/gtelwifi-mainline,
buildkit/mkimage.py, testé sur matériel par son auteur) :
  "SPRD" | version=1 | nombre N | N × (puce, rév. carte, rév. SoC, décalage, taille) | 0
  puis chaque DTB, remplis de zéros jusqu'à un multiple de la page (toujours au moins
  un octet de remplissage : une page entière si déjà aligné, comme l'outil d'origine).
Le chargeur choisit l'entrée dont « sprd,sc-id = <8830 RÉV 0x20000> » correspond à la carte.

Ce module ne lit et n'écrit que des octets en mémoire. Deux usages :
  - construction : fixer /chosen/bootargs de chaque DTB à la ligne Eidolon ;
  - contrôle (kconfig_gate --profile sprd) : structure exacte, aucun octet caché.
"""
import struct

FDT_MAGIC = 0xD00DFEED
BEGIN, END, PROP, NOP, FEND = 1, 2, 3, 4, 9
CHIP, SOC_REV = 8830, 0x20000


class FdtError(ValueError):
    pass


def _cstr(b, off, limit):
    z = b.find(b"\0", off, limit)
    if z < 0:
        raise FdtError("chaîne non terminée")
    return b[off:z].decode("ascii"), z + 1


def fdt_parse(b):
    """Renvoie (en-tête, réservations, liste de jetons). Strict : version 17,
    blocs dans les bornes, jetons connus, profondeur cohérente, fin unique."""
    if len(b) < 40:
        raise FdtError("DTB trop court")
    magic, total, ostruct, ostr, orsv, ver, lcv, boot_cpu, szstr, szstruct = struct.unpack_from(">10I", b, 0)
    if magic != FDT_MAGIC:
        raise FdtError("magique FDT absente")
    if total != len(b):
        raise FdtError("totalsize %d ≠ %d octets" % (total, len(b)))
    if ver != 17 or lcv > 16:
        raise FdtError("version FDT %d/%d non qualifiée (17 attendue)" % (ver, lcv))
    if not (orsv < ostruct and ostruct + szstruct <= ostr and ostr + szstr <= total):
        raise FdtError("blocs FDT dans le désordre ou hors bornes")
    rsv, o = [], orsv
    while True:
        if o + 16 > ostruct:
            raise FdtError("table de réservation non terminée")
        a, s = struct.unpack_from(">QQ", b, o); o += 16
        if a == 0 and s == 0:
            break
        rsv.append((a, s))
    strings = b[ostr:ostr + szstr]
    toks, o, end, depth = [], ostruct, ostruct + szstruct, 0
    while o < end:
        (t,) = struct.unpack_from(">I", b, o); o += 4
        if t == BEGIN:
            name, n = _cstr(b, o, end); o = (n + 3) & ~3; depth += 1
            toks.append((BEGIN, name))
        elif t == END:
            depth -= 1
            if depth < 0:
                raise FdtError("fin de nœud en trop")
            toks.append((END,))
        elif t == PROP:
            ln, no = struct.unpack_from(">II", b, o); o += 8
            if o + ln > end or no >= len(strings):
                raise FdtError("propriété hors bornes")
            pname, _ = _cstr(strings, no, len(strings))
            toks.append((PROP, pname, b[o:o + ln])); o = (o + ln + 3) & ~3
        elif t == NOP:
            continue
        elif t == FEND:
            if depth != 0 or o != end:
                raise FdtError("fin de structure prématurée ou nœuds ouverts")
            toks.append((FEND,))
            break
        else:
            raise FdtError("jeton FDT inconnu 0x%x" % t)
    if not toks or toks[-1] != (FEND,):
        raise FdtError("structure FDT sans fin")
    return (boot_cpu, szstr), rsv, toks


def fdt_props(toks):
    """Dictionnaire chemin → {propriété: valeur}."""
    out, path = {}, []
    for t in toks:
        if t[0] == BEGIN:
            path.append(t[1]); out.setdefault("/" + "/".join(p for p in path[1:]), {})
        elif t[0] == END:
            path.pop()
        elif t[0] == PROP:
            out["/" + "/".join(p for p in path[1:])][t[1]] = t[2]
    return out


def fdt_build(hdr, rsv, toks):
    """Sérialisation déterministe (chaînes dans l'ordre de première apparition)."""
    boot_cpu, _ = hdr
    strings, sidx, st = b"", {}, b""
    for t in toks:
        if t[0] == BEGIN:
            nm = t[1].encode() + b"\0"
            st += struct.pack(">I", BEGIN) + nm + b"\0" * ((-len(nm)) % 4)
        elif t[0] == END:
            st += struct.pack(">I", END)
        elif t[0] == PROP:
            if t[1] not in sidx:
                sidx[t[1]] = len(strings); strings += t[1].encode() + b"\0"
            st += struct.pack(">III", PROP, len(t[2]), sidx[t[1]]) + t[2] + b"\0" * ((-len(t[2])) % 4)
        elif t[0] == FEND:
            st += struct.pack(">I", FEND)
    rs = b"".join(struct.pack(">QQ", a, s) for a, s in rsv) + b"\0" * 16
    orsv = 40; orsv += (-orsv) % 8
    ostruct = orsv + len(rs); ostr = ostruct + len(st); total = ostr + len(strings)
    head = struct.pack(">10I", FDT_MAGIC, total, ostruct, ostr, orsv, 17, 16, boot_cpu, len(strings), len(st))
    return head + b"\0" * (orsv - 40) + rs + st + strings


INITRD_BASE = 0x85500000   # adresse de chargement du ramdisk par le chargeur (journal stock : initrd=0x85500000,…)


def set_bootargs(dtb, cmdline, ramdisk_len=None):
    """Remplace (ou crée) /chosen/bootargs ; avec ramdisk_len, fixe aussi
    linux,initrd-start/end = INITRD_BASE / INITRD_BASE + taille EXACTE du ramdisk
    (la valeur d'usine du dts, 0x855a3212, ferait lire des octets au-delà de notre
    archive : « junk in compressed archive » puis rootfs vidé). Rien d'autre."""
    hdr, rsv, toks = fdt_parse(dtb)
    val = cmdline.encode("ascii") + b"\0"
    if ramdisk_len is not None:
        ini = {"linux,initrd-start": struct.pack(">I", INITRD_BASE),
               "linux,initrd-end": struct.pack(">I", INITRD_BASE + ramdisk_len)}
        seen = set()
    out, path, done, in_chosen = [], [], False, False
    for t in toks:
        if t[0] == BEGIN:
            path.append(t[1]); in_chosen = path == ["", "chosen"]
        if t[0] == PROP and in_chosen and t[1] == "bootargs":
            t = (PROP, "bootargs", val); done = True
        if ramdisk_len is not None and t[0] == PROP and in_chosen and t[1] in ini:
            t = (PROP, t[1], ini[t[1]]); seen.add(t[1])
        if t[0] == END:
            if in_chosen and ramdisk_len is not None:
                for k in ("linux,initrd-start", "linux,initrd-end"):
                    if k not in seen:
                        out.append((PROP, k, ini[k])); seen.add(k)
            if in_chosen and not done:
                out.append((PROP, "bootargs", val)); done = True
            path.pop(); in_chosen = path == ["", "chosen"]
        out.append(t)
    if not done:
        raise FdtError("nœud /chosen absent")
    new = fdt_build(hdr, rsv, out)
    fdt_parse(new)
    return new


def sc_id(dtb):
    v = fdt_props(fdt_parse(dtb)[2]).get("/", {}).get("sprd,sc-id")
    if v is None or len(v) != 12:
        raise FdtError("sprd,sc-id absent ou mal formé")
    return struct.unpack(">3I", v)


def pad_sprd(n, page):
    return page - (n % page)          # toujours ≥ 1 octet (comportement de dtbToolSPRD)


def build_dtimg(dtbs, page=2048):
    """dtbs : liste de DTB (octets) ; l'entrée prend le sc-id lu dans chaque DTB."""
    n = len(dtbs)
    first = 12 + 20 * n + 4; first += pad_sprd(first, page)
    table, blobs, off = b"", b"", first
    for d in dtbs:
        chip, rev, soc = sc_id(d)
        size = len(d) + pad_sprd(len(d), page)
        table += struct.pack("<5I", chip, rev, soc, off, size)
        blobs += d + b"\0" * (size - len(d)); off += size
    hdr = b"SPRD" + struct.pack("<2I", 1, n) + table + struct.pack("<I", 0)
    return hdr + b"\0" * (first - len(hdr)) + blobs


def check_dtimg(b, cmdline, page=2048, ramdisk_len=None):
    """Contrôle strict ; renvoie (liste d'anomalies, résumé)."""
    bad = []
    if len(b) < 16 or b[:4] != b"SPRD":
        return ["dt.img : magique SPRD absente"], None
    ver, n = struct.unpack_from("<2I", b, 4)
    if ver != 1 or not 1 <= n <= 32:
        return ["dt.img : version %d / %d entrées non qualifiées (v1, 1..32)" % (ver, n)], None
    first = 12 + 20 * n + 4; first += pad_sprd(first, page)
    if len(b) < first or struct.unpack_from("<I", b, 12 + 20 * n)[0] != 0 or b[16 + 20 * n:first].strip(b"\0"):
        return ["dt.img : en-tête de table mal terminé ou octets cachés"], None
    off, revs, seen = first, [], set()
    for i in range(n):
        chip, rev, soc, o, size = struct.unpack_from("<5I", b, 12 + 20 * i)
        if (chip, soc) != (CHIP, SOC_REV):
            bad.append("dt.img : entrée %d puce %d / SoC 0x%x ≠ 8830 / 0x20000" % (i, chip, soc))
        if rev in seen:
            bad.append("dt.img : révision de carte %d en double (choix ambigu)" % rev)
        seen.add(rev)
        if o != off or size == 0 or size % page or o + size > len(b):
            bad.append("dt.img : entrée %d décalage/taille %d/%d non contigus" % (i, o, size)); break
        blob = b[o:o + size]
        if len(blob) < 8 or struct.unpack_from(">I", blob, 0)[0] != FDT_MAGIC:
            bad.append("dt.img : entrée %d sans DTB" % i); off += size; continue
        total = struct.unpack_from(">I", blob, 4)[0]
        if total > size - 1 or blob[total:].strip(b"\0"):
            bad.append("dt.img : entrée %d octets non nuls après le DTB" % i)
        try:
            d = blob[:total]
            props = fdt_props(fdt_parse(d)[2])
            if sc_id(d) != (chip, rev, soc):
                bad.append("dt.img : entrée %d sc-id du DTB ≠ table" % i)
            ba = props.get("/chosen", {}).get("bootargs", b"")
            if ba != cmdline.encode("ascii") + b"\0":
                bad.append("dt.img : entrée %d /chosen/bootargs « %s » ≠ ligne contrôlée"
                           % (i, ba.rstrip(b"\0").decode("ascii", "replace")))
            if ramdisk_len is not None:
                ch = props.get("/chosen", {})
                st, en = ch.get("linux,initrd-start"), ch.get("linux,initrd-end")
                want = (struct.pack(">I", INITRD_BASE), struct.pack(">I", INITRD_BASE + ramdisk_len))
                if (st, en) != want:
                    bad.append("dt.img : entrée %d linux,initrd-start/end ≠ 0x%x / 0x%x (taille exacte du ramdisk)"
                               % (i, INITRD_BASE, INITRD_BASE + ramdisk_len))
        except FdtError as e:
            bad.append("dt.img : entrée %d : %s" % (i, e))
        revs.append(rev); off += size
    if off != len(b):
        bad.append("dt.img : %d octets après la dernière entrée" % (len(b) - off))
    return bad, {"dt_entries": n, "board_revisions": revs}
