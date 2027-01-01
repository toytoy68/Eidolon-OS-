#!/usr/bin/env python3
"""isa_gate.py — barrière ISA/ABI « fail-closed » pour les images Eidolon Satellite OS.

Claude, 20/12/2026 — v2 après la seconde revue GPT (PR #3, commit f8b2b32) :
parcours fail-closed, liste blanche limitée au profil et au constat, SIGILL
distingué des erreurs d'outil. Prototype de CI : ne remplace pas un test sur
appareil et ne dit RIEN des capacités d'écriture d'une image (voir R10).

Usage :
    isa_gate.py --profile tegra2|armv5te|omap3 [--allowlist F] CHEMIN...
    isa_gate.py --profile tegra2 --run-qemu ELF --expect ok|sigill [--qemu-bin B]

Codes de sortie (mode statique) : 0 conforme ; 1 non conforme ; 2 outil manquant,
erreur d'outil ou d'usage. Jamais 0 en cas de doute.
Codes de sortie (mode QEMU) : 0 résultat conforme à --expect ; 1 résultat
contraire (programme terminé normalement alors que SIGILL attendu, ou SIGILL
alors que ok attendu) ; 2 outil absent ou erreur de lancement ; 3 résultat
indéterminé (autre signal, code de sortie non nul). Le code brut est toujours
imprimé.

Politique de parcours (répertoire = racine d'initramfs extraite) :
  - toute erreur de lecture, stat ou parcours = ÉCHEC (rien n'est ignoré en silence) ;
  - fichier régulier : ELF → contrôlé ; archive/image compressée reconnue
    (gzip, xz, zstd, bzip2, lz4, cpio, squashfs, zip) → ÉCHEC « opaque, extraire
    d'abord » ; autre → listé « non-ELF » ;
  - lien symbolique : cible résolue À L'INTÉRIEUR de la racine → la cible est
    contrôlée (une fois) ; lien cassé, cyclique ou sortant de la racine → ÉCHEC ;
  - nœud de périphérique caractère/bloc → listé, non ouvert ;
  - FIFO, socket, autre type → ÉCHEC.

Liste blanche : lignes « SHA256 PROFIL CONSTAT # justification ». Seuls deux
constats sont dérogeables : `missing-attributes` (ELF ARM dont l'en-tête est
valide) et `disasm:<symbole>` (faux positif de désassemblage dans ce symbole
précis). En-tête, machine, classe, boutisme, version EABI, convention flottante,
erreurs d'outil : JAMAIS dérogeables.
"""
import argparse, hashlib, os, re, shutil, signal, stat, subprocess, sys

PROFILES = {
    "tegra2": {  # Tegra 2 : Cortex-A9, VFPv3-D16, pas de NEON
        "cpu_arch": {"v4", "v4T", "v5T", "v5TE", "v5TEJ", "v6", "v6K", "v6KZ", "v6T2", "v7"},
        "simd": False,
        "fp": {"VFPv2", "VFPv3-D16", "VFPv3-D16-FP16", "VFPv3_D16"},
        "float_abi": "hard",
        "qemu": "cortex-a9,vfp-d32=off,neon=off",
        "forbid_regs": True, "forbid_vfp": False, "forbid_v6plus": False,
    },
    "armv5te": {  # RK2808/RK2818 : ARM926EJ-S, pas de VFP
        "cpu_arch": {"v4", "v4T", "v5T", "v5TE", "v5TEJ"},
        "simd": False,
        "fp": set(),
        "float_abi": "soft",
        "qemu": "arm926,vfp=off",  # pire cas : ARM926EJ-S sans coprocesseur VFP9
        "forbid_regs": True, "forbid_vfp": True, "forbid_v6plus": True,
    },
    "omap3": {  # OMAP3630 : Cortex-A8, NEON autorisé
        "cpu_arch": {"v4", "v4T", "v5T", "v5TE", "v5TEJ", "v6", "v6K", "v6KZ", "v6T2", "v7"},
        "simd": True,
        "fp": {"VFPv2", "VFPv3", "VFPv3-D16", "VFPv3_D16", "VFPv3-D16-FP16", "VFPv3-FP16"},
        "float_abi": "hard",
        "qemu": "cortex-a8",
        "forbid_regs": False, "forbid_vfp": False, "forbid_v6plus": False,
    },
}

NEON_MNEMONICS = (
    r"vld[1-4]|vst[1-4]|vdup|vmovl|vmovn|vqmovn|vqmovun|vext|vtbl|vtbx|vzip|vuzp|vtrn|vrev\d+|"
    r"vpadd|vpaddl|vpadal|vpmax|vpmin|vqadd|vqsub|vhadd|vhsub|vrhadd|vabd|vabdl|vaba|vabal|"
    r"vbsl|vbit|vbif|vbic|vorr|vorn|veor|vand|vswp|vcnt|vclz|vcls|vrecpe|vrecps|vrsqrte|"
    r"vrsqrts|vshl|vshr|vsra|vrshr|vrsra|vqshl|vqshlu|vqrshl|vshll|vshrn|vrshrn|vqshrn|"
    r"vqrshrn|vsli|vsri|vmull|vmlal|vmlsl|vqdmull|vqdmlal|vqdmlsl|vqdmulh|vqrdmulh|vtst|"
    r"vceq|vcge|vcgt|vcle|vclt|vacge|vacgt|vmax|vmin|vaddl|vaddw|vsubl|vsubw|vaddhn|vsubhn|vmvn"
)
RE_NEON_MN = re.compile(r"\t(%s)(\.[a-z0-9.]+)?\s" % NEON_MNEMONICS)
RE_NEON_INT = re.compile(r"\tv[a-z]+\.(i|s|u|p)(8|16|32|64)\s")
RE_QREG = re.compile(r"[\s,{\[-]q(1[0-5]|[0-9])\b")
RE_DHIGH = re.compile(r"[\s,{\[-]d(1[6-9]|2[0-9]|3[01])\b")
RE_VFP = re.compile(r"\t(v[a-z]+(\.f(16|32|64))?|vldr|vstr|vldm\w*|vstm\w*|vpush|vpop|vmrs|vmsr|"
                    r"f[a-z]+[sd]|fmrx|fmxr)\s")
RE_V6PLUS = re.compile(r"\t(movw|movt|dmb|dsb|isb|ldrex\w*|strex\w*|clrex|sxtb|sxth|uxtb|uxth|"
                       r"rev|rev16|revsh|ubfx|sbfx|bfi|bfc|sdiv|udiv|rbit|cbz|cbnz|it\w*)\s")
RE_FN = re.compile(r"^([0-9a-f]+) <([^>]+)>:")

OPAQUE_MAGIC = [
    (b"\x1f\x8b", "gzip"), (b"\xfd7zXZ\x00", "xz"), (b"\x28\xb5\x2f\xfd", "zstd"),
    (b"BZh", "bzip2"), (b"\x04\x22\x4d\x18", "lz4"), (b"\x02\x21\x4c\x18", "lz4-legacy"),
    (b"070701", "cpio"), (b"070702", "cpio"), (b"070707", "cpio"),
    (b"hsqs", "squashfs"), (b"sqsh", "squashfs"), (b"PK\x03\x04", "zip"),
    (b"ANDROID!", "android-bootimg"),
]
# Symboles musl à aiguillage d'exécution (src/thread/arm/__set_thread_area.c,
# musl 1.2.4) : sur un CPU sans HWCAP_TLS (ARMv5), musl n'appelle JAMAIS ces
# variantes ldrex/strex/dmb et utilise les « kuser helpers » du noyau
# (0xffff0fc0, 0xffff0fa0, 0xffff0fe0). Dérogation accordée seulement si le libc.a fourni a l'empreinte épinglée (build
# validé), si le profil est armv5te, et si le code NORMALISÉ du symbole est
# identique (mots d'instruction ; bl/blx comparés par nom de destination ; .word
# relogés neutralisés = risque résiduel). Ce n'est pas une égalité octet à octet.
# Même principe pour setjmp/longjmp (src/setjmp/arm/*.S) : vstmia/vldmia d8-d15
# ne s'exécutent que si __hwcap contient HWCAP_VFP (0x40), absent sur ARM926.
MUSL_RT_SYMBOLS = {"__a_barrier_v6", "__a_barrier_v7", "__a_cas_v6", "__a_cas_v7",
                   "__setjmp", "_setjmp", "setjmp", "_longjmp", "longjmp"}
WAIVABLE = re.compile(r"^(missing-attributes|disasm:[^\s]+)$")


class ToolError(Exception):
    pass


def tool(name, prefix):
    for cand in (prefix + name, name):
        p = shutil.which(cand)
        if p:
            return p
    return None


def run_tool(cmd):
    try:
        r = subprocess.run(cmd, capture_output=True, text=True)
    except OSError as e:
        raise ToolError("%s : %s" % (cmd[0], e))
    return r


class Finding:
    def __init__(self, code, msg, waivable=False):
        self.code, self.msg, self.waivable = code, msg, waivable


def header(readelf, path):
    r = run_tool([readelf, "-h", "-W", path])
    if r.returncode != 0 or "ELF Header" not in r.stdout:
        return None, (r.stderr.strip() or "readelf -h a échoué")
    if r.stderr.strip():
        return None, "readelf -h : " + r.stderr.strip().splitlines()[0]
    h = {}
    for line in r.stdout.splitlines():
        if ":" in line:
            k, v = line.split(":", 1)
            h[k.strip()] = v.strip()
    return h, None


def check_elf(path, prof, tools):
    """Retourne la liste des constats (Finding)."""
    f = []
    h, err = header(tools["readelf"], path)
    if h is None:
        return [Finding("header", "ELF illisible, tronqué ou mal formé (%s)" % err)]
    if h.get("Class") != "ELF32":
        f.append(Finding("header", "classe %s (ELF32 attendu)" % h.get("Class")))
    if "little endian" not in h.get("Data", ""):
        f.append(Finding("header", "boutisme %s" % h.get("Data")))
    if h.get("Machine") != "ARM":
        f.append(Finding("header", "machine %s (ARM attendu)" % h.get("Machine")))
        return f
    flags = h.get("Flags", "")
    if "Version5 EABI" not in flags:
        f.append(Finding("header", "drapeaux ELF « %s » : EABI version 5 attendue" % flags))
    etype = h.get("Type", "")
    is_linked = etype.startswith("EXEC") or etype.startswith("DYN")
    if is_linked:
        if prof["float_abi"] == "hard" and "hard-float ABI" not in flags:
            f.append(Finding("header", "drapeau hard-float ABI absent (« %s »)" % flags))
        if prof["float_abi"] == "soft" and "hard-float ABI" in flags:
            f.append(Finding("header", "drapeau hard-float ABI présent alors que soft est attendu"))

    # sections exécutables
    r = run_tool([tools["readelf"], "-S", "-W", path])
    if r.returncode != 0 or r.stderr.strip():
        f.append(Finding("tool", "readelf -S : %s" % (r.stderr.strip() or r.returncode)))
    else:
        sec_re = re.compile(r"^\s*\[\s*\d+\]\s+(\S+)\s+(\S+)\s+[0-9a-f]+\s+[0-9a-f]+\s+[0-9a-f]+"
                            r"\s+[0-9a-f]+\s+([A-Za-z]*)\s+\d+\s+\d+\s+\d+\s*$")
        execs = [m.group(1) for m in map(sec_re.match, r.stdout.splitlines())
                 if m and "X" in m.group(3) and m.group(2) != "NOBITS"]
        if not execs:
            f.append(Finding("header", "aucune section exécutable lisible (en-têtes de section absents ?)"))

    # attributs
    r = run_tool([tools["readelf"], "-A", "-W", path])
    if r.returncode != 0 or r.stderr.strip():
        f.append(Finding("tool", "readelf -A : %s" % (r.stderr.strip() or r.returncode)))
    a = {}
    for line in r.stdout.splitlines():
        m = re.match(r"\s*(Tag_\w+):\s*(.+?)\s*$", line)
        if m:
            a[m.group(1)] = m.group(2)
    if "Attribute Section" not in r.stdout:
        f.append(Finding("missing-attributes", "section .ARM.attributes absente", waivable=True))
    else:
        cpu = a.get("Tag_CPU_arch")
        if cpu not in prof["cpu_arch"]:
            f.append(Finding("attr", "Tag_CPU_arch=%s non autorisé" % cpu))
        if not prof["simd"] and "Tag_Advanced_SIMD_arch" in a:
            f.append(Finding("attr", "Tag_Advanced_SIMD_arch=%s interdit" % a["Tag_Advanced_SIMD_arch"]))
        fp = a.get("Tag_FP_arch")
        if fp is not None and fp not in prof["fp"]:
            f.append(Finding("attr", "Tag_FP_arch=%s non autorisé" % fp))
        hard = a.get("Tag_ABI_VFP_args") == "VFP registers"
        if is_linked and prof["float_abi"] == "hard" and not hard:
            f.append(Finding("attr", "Tag_ABI_VFP_args : convention soft alors que hard est attendu"))
        if is_linked and prof["float_abi"] == "soft" and hard:
            f.append(Finding("attr", "Tag_ABI_VFP_args : convention hard alors que soft est attendu"))

    # désassemblage
    r = run_tool([tools["objdump"], "-d", "-w", path])
    if r.returncode != 0 or r.stderr.strip():
        f.append(Finding("tool", "objdump : %s" % (r.stderr.strip().splitlines()[0]
                                                    if r.stderr.strip() else r.returncode)))
        return f
    fn, n = "?", 0
    for line in r.stdout.splitlines():
        m = RE_FN.match(line)
        if m:
            fn = m.group(2)
            continue
        if "\t" not in line:
            continue
        why = None
        if not prof["simd"] and (RE_NEON_MN.search(line) or RE_NEON_INT.search(line)):
            why = "NEON"
        elif prof["forbid_regs"] and (RE_QREG.search(line) or RE_DHIGH.search(line)):
            why = "registre q*/d16-d31"
        elif prof["forbid_vfp"] and RE_VFP.search(line):
            why = "VFP"
        elif prof["forbid_v6plus"] and RE_V6PLUS.search(line):
            why = "ARMv6+/v7"
        if why:
            n += 1
            if n <= 20:
                f.append(Finding("disasm:" + fn, "%s dans <%s> : %s" % (why, fn, line.strip()),
                                 waivable=True))
    if n > 20:
        f.append(Finding("disasm-truncated", "… %d constats de désassemblage au total" % n, waivable=False))
    return f


def symbol_words(objdump, path, sym):
    r = run_tool([objdump, "-d", "-w", "--disassemble=" + sym, path])
    if r.returncode != 0:
        return None
    # Mots d'instruction ; les mots relogés à l'édition de liens (bl/blx vers un
    # autre symbole, pools littéraux .word) sont remplacés par leur seul mnémonique.
    out = []
    for m in re.finditer(r"^\s+[0-9a-f]+:\s+([0-9a-f]{8})\s+(\S+)([^\n]*)", r.stdout, re.M):
        word, mn, rest = m.group(1), m.group(2), m.group(3)
        if mn in ("bl", "blx"):
            t = re.search(r"<([^>+]+)(\+0x[0-9a-f]+)?>", rest)   # destination par NOM de symbole
            out.append("%s:%s" % (mn, t.group(1) + (t.group(2) or "") if t else "?"))
        elif mn == ".word":
            out.append(".word")   # constante relogée : neutralisée (risque résiduel documenté)
        else:
            out.append(word)
    return out


def words_match(mine, ref):
    """Code identique : préfixe égal ; seuls des mots de pool littéral peuvent suivre."""
    if not mine or not ref or len(mine) < len(ref) or mine[:len(ref)] != ref:
        return False
    return all(w == ".word" for w in mine[len(ref):])


def load_allow(path, profiles):
    allow = {}
    if not path:
        return allow
    with open(path) as fh:
        for no, raw in enumerate(fh, 1):
            body, _, just = raw.partition("#")
            parts = body.split()
            if not parts:
                continue
            if (len(parts) != 3 or not re.fullmatch(r"[0-9a-f]{64}", parts[0])
                    or parts[1] not in profiles or not WAIVABLE.match(parts[2]) or not just.strip()):
                raise ValueError("liste blanche ligne %d invalide : « SHA256 PROFIL CONSTAT # justification »"
                                 " (constats dérogeables : missing-attributes, disasm:<symbole>)" % no)
            allow.setdefault((parts[0], parts[1]), {})[parts[2]] = just.strip()
    return allow


def sha256_of(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 16), b""):
            h.update(chunk)
    return h.hexdigest()


def classify(path):
    """('elf'|'opaque:<type>'|'other', None) ou (None, message d'erreur)."""
    try:
        with open(path, "rb") as fh:
            head = fh.read(16)
    except OSError as e:
        return None, "illisible : %s" % e.strerror
    if head[:4] == b"\x7fELF":
        return "elf", None
    for magic, name in OPAQUE_MAGIC:
        if head.startswith(magic):
            return "opaque:" + name, None
    return "other", None


def walk(roots):
    """Produit des tuples (chemin_affiché, chemin_réel|None, erreur|None, note|None)."""
    seen = set()
    for root in roots:
        try:
            st = os.lstat(root)
        except OSError as e:
            yield root, None, "inaccessible : %s" % e.strerror, None
            continue
        if stat.S_ISDIR(st.st_mode):
            real_root = os.path.realpath(root)
            errors = []
            for d, dirs, files in os.walk(root, onerror=errors.append, followlinks=False):
                for e in errors:
                    yield getattr(e, "filename", d) or d, None, "parcours impossible : %s" % e.strerror, None
                errors.clear()
                # os.walk liste les liens vers répertoires dans dirs : les traiter comme entrées
                entries = sorted(files) + sorted(x for x in dirs if os.path.islink(os.path.join(d, x)))
                for n in entries:
                    yield from entry(os.path.join(d, n), real_root, seen)
            for e in errors:
                yield getattr(e, "filename", root) or root, None, "parcours impossible : %s" % e.strerror, None
        else:
            yield from entry(root, None, seen)


def entry(p, real_root, seen):
    try:
        st = os.lstat(p)
    except OSError as e:
        yield p, None, "stat impossible : %s" % e.strerror, None
        return
    mode = st.st_mode
    if stat.S_ISLNK(mode):
        try:
            target = os.path.realpath(p, strict=True)
        except (OSError, RuntimeError) as e:
            yield p, None, "lien symbolique cassé ou cyclique (%s)" % getattr(e, "strerror", e), None
            return
        if real_root is not None and os.path.commonpath([real_root, target]) != real_root:
            yield p, None, "lien symbolique sortant de la racine → %s" % target, None
            return
        try:
            tst = os.stat(target)
        except OSError as e:
            yield p, None, "cible de lien inaccessible : %s" % e.strerror, None
            return
        if stat.S_ISDIR(tst.st_mode):
            yield p, None, None, "lien vers répertoire interne (contenu parcouru à sa place réelle)"
            return
        if not stat.S_ISREG(tst.st_mode):
            yield p, None, "lien vers un fichier non régulier", None
            return
        key = (tst.st_dev, tst.st_ino)
        if key in seen:
            yield p, None, None, "lien vers une cible déjà contrôlée"
            return
        seen.add(key)
        yield p, target, None, "lien → " + target
        return
    if stat.S_ISREG(mode):
        key = (st.st_dev, st.st_ino)
        if key in seen:
            yield p, None, None, "lien dur déjà contrôlé"
            return
        seen.add(key)
        yield p, p, None, None
        return
    if stat.S_ISCHR(mode) or stat.S_ISBLK(mode):
        yield p, None, None, "nœud de périphérique (non ouvert)"
        return
    yield p, None, "type de fichier refusé (FIFO, socket ou autre)", None


def run_qemu(a, prof):
    q = a.qemu_bin or shutil.which("qemu-arm")
    if not q or not os.path.exists(q):
        print("ERREUR : qemu-arm introuvable", file=sys.stderr)
        return 2
    # Qualification de l'outil AVANT l'essai : sans elle, un code de sortie de
    # l'émulateur est indiscernable d'un code de sortie du programme invité.
    try:
        v = subprocess.run([q, "--version"], capture_output=True, text=True, timeout=30)
        cpus = subprocess.run([q, "-cpu", "help"], capture_output=True, text=True, timeout=30)
    except (OSError, subprocess.TimeoutExpired) as e:
        print("ERREUR : %s non qualifiable : %s" % (q, e), file=sys.stderr)
        return 2
    m = re.search(r"qemu-arm version (\S+)", v.stdout)
    model = prof["qemu"].split(",")[0]
    if v.returncode != 0 or not m or not re.search(r"\b%s\b" % re.escape(model), cpus.stdout):
        print("ERREUR : %s n'est pas un qemu-arm utilisable (version ou modèle %s introuvable)"
              % (q, model), file=sys.stderr)
        return 2
    print("outil : qemu-arm %s, modèle %s" % (m.group(1), prof["qemu"]))
    try:
        r = subprocess.run([q, "-cpu", prof["qemu"], a.run_qemu], capture_output=True, text=True)
    except OSError as e:
        print("ERREUR : lancement de %s impossible : %s" % (q, e), file=sys.stderr)
        return 2
    rc = r.returncode
    if rc < 0:
        sig = -rc
        name = signal.Signals(sig).name if sig in signal.Signals._value2member_map_ else str(sig)
        outcome = "sigill" if sig == signal.SIGILL else "signal:" + name
    elif rc == 0:
        outcome = "ok"
    else:
        outcome = "exit:%d" % rc
    sys.stdout.write(r.stdout)
    for line in r.stderr.splitlines():
        print("  [qemu stderr] " + line)
    print("qemu-arm -cpu %s → code brut %d, résultat=%s, attendu=%s" % (prof["qemu"], rc, outcome, a.expect))
    if outcome == a.expect:
        return 0
    if {outcome, a.expect} == {"ok", "sigill"}:
        return 1
    if rc in (126, 127) or "Error while loading" in r.stderr or "Invalid ELF" in r.stderr:
        return 2
    return 3


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--profile", required=True, choices=sorted(PROFILES))
    ap.add_argument("--allowlist")
    ap.add_argument("--cross-prefix", default="arm-linux-gnueabihf-")
    ap.add_argument("--run-qemu", metavar="ELF")
    ap.add_argument("--expect", choices=["ok", "sigill"])
    ap.add_argument("--qemu-bin")
    ap.add_argument("--musl-rt-libc", metavar="LIBC_A",
                    help="libc.a musl de référence (exige --musl-rt-sha256) : autorise les variantes "
                         "aiguillées à l'exécution si leur code normalisé est identique")
    ap.add_argument("--musl-rt-sha256", metavar="SHA256",
                    help="empreinte attendue de --musl-rt-libc (MANIFEST.txt du build validé)")
    ap.add_argument("paths", nargs="*")
    a = ap.parse_args()
    prof = PROFILES[a.profile]

    if a.run_qemu:
        if not a.expect:
            ap.error("--run-qemu exige --expect ok|sigill")
        return run_qemu(a, prof)
    if not a.paths:
        ap.error("aucun chemin")

    tools = {}
    for t in ("readelf", "objdump"):
        tools[t] = tool(t, a.cross_prefix)
        if not tools[t]:
            print("ERREUR : outil %s introuvable (fail-closed)" % t, file=sys.stderr)
            return 2
    try:
        allow = load_allow(a.allowlist, PROFILES)
    except (OSError, ValueError) as e:
        print("ERREUR : liste blanche : %s" % e, file=sys.stderr)
        return 2

    rt_libc = rt_sha = None
    if a.musl_rt_libc:
        try:
            rt_sha = sha256_of(a.musl_rt_libc)
        except OSError as e:
            print("ERREUR : libc de référence illisible : %s" % e, file=sys.stderr)
            return 2
        if not a.musl_rt_sha256 or rt_sha != a.musl_rt_sha256.lower():
            print("ERREUR : --musl-rt-libc exige --musl-rt-sha256 égal à l'empreinte du build validé "
                  "(obtenu %s)" % rt_sha, file=sys.stderr)
            return 2
        if a.profile != "armv5te":
            print("ERREUR : la dérogation musl n'existe que pour le profil armv5te", file=sys.stderr)
            return 2
        rt_libc = a.musl_rt_libc
        ra = run_tool([tools["readelf"], "-A", rt_libc])
        archs = set(re.findall(r"Tag_CPU_arch:\s*(\S+)", ra.stdout))
        if ra.returncode != 0 or not archs or not archs <= prof["cpu_arch"]:
            print("ERREUR : libc de référence incompatible avec le profil %s (Tag_CPU_arch %s)"
                  % (a.profile, sorted(archs) or "absent"), file=sys.stderr)
            return 2
        rt_tsa = symbol_words(tools["objdump"], rt_libc, "__set_thread_area")
        if not rt_tsa:
            print("ERREUR : __set_thread_area introuvable dans la libc de référence", file=sys.stderr)
            return 2
        print("référence musl : %s sha256=%s" % (rt_libc, rt_sha))
    bad = n_elf = 0
    tool_err = False
    for shown, real, err, note in walk(a.paths):
        if err:
            bad += 1
            print("ÉCHEC  %s : %s" % (shown, err))
            continue
        if real is None:
            print("listé  %s (%s)" % (shown, note))
            continue
        kind, cerr = classify(real)
        if cerr:
            bad += 1
            print("ÉCHEC  %s : %s" % (shown, cerr))
            continue
        if kind.startswith("opaque:"):
            bad += 1
            print("ÉCHEC  %s : contenu opaque (%s) non inspecté — extraire d'abord" % (shown, kind[7:]))
            continue
        if kind == "other":
            print("non-ELF %s%s" % (shown, " (" + note + ")" if note else ""))
            continue
        n_elf += 1
        try:
            findings = check_elf(real, prof, tools)
            digest = sha256_of(real)
        except ToolError as e:
            print("ERREUR %s : %s" % (shown, e))
            tool_err = True
            continue
        except OSError as e:
            bad += 1
            print("ÉCHEC  %s : lecture impossible (%s)" % (shown, e.strerror))
            continue
        waivers = dict(allow.get((digest, a.profile), {}))
        if rt_libc and words_match(symbol_words(tools["objdump"], real, "__set_thread_area"), rt_tsa):
            for sym in {fd.code[7:] for fd in findings if fd.code.startswith("disasm:")} & MUSL_RT_SYMBOLS:
                mine = symbol_words(tools["objdump"], real, sym)
                ref = symbol_words(tools["objdump"], rt_libc, sym)
                if words_match(mine, ref):
                    waivers["disasm:" + sym] = ("aiguillage musl à l'exécution, octets identiques au libc.a "
                                                "%s…" % rt_sha[:16])
        remaining, waived = [], []
        for fd in findings:
            if fd.waivable and fd.code in waivers:
                waived.append((fd, waivers[fd.code]))
            else:
                remaining.append(fd)
        if remaining:
            bad += 1
            print("ÉCHEC  %s" % shown)
            for fd in remaining:
                print("       - [%s] %s" % (fd.code, fd.msg))
        else:
            print("OK     %s%s" % (shown, " (" + note + ")" if note else ""))
        for fd, just in waived:
            print("       ~ dérogation [%s] : %s — %s" % (fd.code, fd.msg, just))
    print("profil=%s ELF=%d échecs=%d" % (a.profile, n_elf, bad))
    if tool_err:
        print("ERREUR : erreur d'outil (fail-closed)", file=sys.stderr)
        return 2
    if bad:
        return 1
    if n_elf == 0:
        print("ERREUR : aucun ELF examiné (fail-closed)", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
