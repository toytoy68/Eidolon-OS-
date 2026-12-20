#!/usr/bin/env python3
"""isa_gate.py — barrière ISA/ABI « fail-closed » pour les images Eidolon Satellite OS.

Claude, 20/12/2026. Statut : prototype de CI, à relire par GPT ; ne remplace pas
un test sur appareil.

Usage :
    isa_gate.py --profile tegra2|armv5te|omap3 [--allowlist FICHIER] CHEMIN...
    isa_gate.py --profile tegra2 --run-qemu ELF   # exécution sous CPU émulé

CHEMIN peut être un fichier ou un répertoire (racine d'initramfs extraite :
tous les fichiers sont parcourus). Les fichiers non-ELF sont listés et ignorés ;
tout fichier qui commence par la signature ELF mais ne se décode pas fait ÉCHOUER.

Codes de sortie : 0 = conforme ; 1 = non conforme ; 2 = outil manquant ou erreur
d'usage (fail-closed : jamais 0 en cas de doute).

Contrôles par ELF :
  1. ELF32 little-endian, e_machine ARM ;
  2. section .ARM.attributes présente (sinon échec, sauf empreinte en liste blanche) ;
  3. Tag_CPU_arch dans l'ensemble autorisé du profil ;
  4. Tag_Advanced_SIMD_arch interdit (tegra2, armv5te) ;
  5. Tag_FP_arch autorisé (aucun pour armv5te ; jamais D32 pour tegra2) ;
  6. convention d'appel flottante attendue (hard pour ARMv7, soft pour ARMv5TE) ;
  7. désassemblage de TOUTES les sections exécutables : registres q0-q15, d16-d31,
     mnémoniques NEON, et pour armv5te toute instruction VFP ou ARMv6+/v7 connue.
     L'analyse est heuristique (des données dans .text peuvent créer des faux
     positifs) : un faux positif se traite par empreinte SHA-256 en liste blanche,
     avec justification, jamais en désactivant le contrôle.
"""
import argparse, hashlib, os, re, shutil, subprocess, sys

PROFILES = {
    "tegra2": {  # Tegra 2 : Cortex-A9, VFPv3-D16, pas de NEON
        "cpu_arch": {"v4", "v4T", "v5T", "v5TE", "v5TEJ", "v6", "v6K", "v6KZ", "v6T2", "v7"},
        "simd": False,
        "fp": {"VFPv2", "VFPv3-D16", "VFPv3-D16-FP16", "VFPv3_D16", "VFPv3-D16 (FP16)"},
        "float_abi": "hard",
        "qemu": "cortex-a9,vfp-d32=off,neon=off",
        "forbid_regs": True, "forbid_vfp": False, "forbid_v6plus": False,
    },
    "armv5te": {  # RK2808/RK2818 : ARM926EJ-S, pas de VFP
        "cpu_arch": {"v4", "v4T", "v5T", "v5TE", "v5TEJ"},
        "simd": False,
        "fp": set(),
        "float_abi": "soft",
        "qemu": "arm926",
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
    r"vld[1-4]|vst[1-4]|vdup|vmovl|vmovn|vqmovn|vext|vtbl|vtbx|vzip|vuzp|vtrn|vrev\d+|"
    r"vpadd|vpaddl|vpmax|vpmin|vqadd|vqsub|vhadd|vrhadd|vabd|vaba|vbsl|vbit|vbif|vbic|"
    r"vorr|vorn|veor|vand|vswp|vcnt|vclz|vcls|vrecpe|vrsqrte|vshl|vshr|vsra|vrshr|vqshl|"
    r"vshll|vshrn|vmull|vmlal|vmlsl|vqdmull|vtst|vceq|vcge|vcgt|vacge|vacgt|vmax|vmin"
)
RE_NEON_MN = re.compile(r"\t(%s)(\.[a-z0-9.]+)?\s" % NEON_MNEMONICS)
RE_NEON_INT = re.compile(r"\tv[a-z]+\.(i|s|u|p)(8|16|32|64)\s")
RE_QREG = re.compile(r"[\s,{\[]q(1[0-5]|[0-9])\b")
RE_DHIGH = re.compile(r"[\s,{\[]d(1[6-9]|2[0-9]|3[01])\b")
RE_VFP = re.compile(r"\t(v[a-z]+(\.f(16|32|64))?|vldr|vstr|vldm\w*|vstm\w*|vpush|vpop|vmrs|vmsr|"
                    r"f[a-z]+[sd]|fmrx|fmxr)\s")
RE_V6PLUS = re.compile(r"\t(movw|movt|dmb|dsb|isb|ldrex\w*|strex\w*|clrex|sxtb|sxth|uxtb|uxth|"
                       r"rev|rev16|revsh|ubfx|sbfx|bfi|bfc|sdiv|udiv|rbit|cbz|cbnz|it\w*)\s")
RE_FN = re.compile(r"^([0-9a-f]+) <([^>]+)>:")

REQUIRED_TOOLS = ("readelf", "objdump")


def tool(name, prefix):
    for cand in (prefix + name, name):
        p = shutil.which(cand)
        if p:
            return p
    return None


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 16), b""):
            h.update(chunk)
    return h.hexdigest()


def is_elf(path):
    try:
        with open(path, "rb") as f:
            return f.read(4) == b"\x7fELF"
    except OSError:
        return False


def attrs(readelf, path):
    r = subprocess.run([readelf, "-A", path], capture_output=True, text=True)
    out = {}
    for line in r.stdout.splitlines():
        m = re.match(r"\s*(Tag_\w+):\s*(.+?)\s*$", line)
        if m:
            out[m.group(1)] = m.group(2)
    return r.returncode, ("Attribute Section" in r.stdout), out


def header(readelf, path):
    r = subprocess.run([readelf, "-h", path], capture_output=True, text=True)
    if r.returncode != 0 or "ELF Header" not in r.stdout:
        return None
    h = {}
    for line in r.stdout.splitlines():
        if ":" in line:
            k, v = line.split(":", 1)
            h[k.strip()] = v.strip()
    return h


def scan_disasm(objdump, path, prof):
    r = subprocess.run([objdump, "-d", path], capture_output=True, text=True)
    if r.returncode != 0:
        return ["objdump a échoué (%d)" % r.returncode]
    findings, fn = [], "?"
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
            findings.append("%s dans <%s> : %s" % (why, fn, line.strip()))
            if len(findings) >= 20:
                findings.append("… (tronqué à 20)")
                break
    return findings


def check_elf(path, prof, tools, allow):
    errs = []
    digest = sha256(path)
    if digest in allow:
        return [], "liste blanche (%s)" % allow[digest]
    h = header(tools["readelf"], path)
    if h is None:
        return ["ELF illisible ou tronqué"], None
    if h.get("Class") != "ELF32":
        errs.append("classe %s (ELF32 attendu)" % h.get("Class"))
    if "little endian" not in h.get("Data", ""):
        errs.append("boutisme %s" % h.get("Data"))
    if h.get("Machine") != "ARM":
        errs.append("machine %s (ARM attendu)" % h.get("Machine"))
        return errs, None
    rc, has_sec, a = attrs(tools["readelf"], path)
    if rc != 0:
        errs.append("readelf -A a échoué (%d)" % rc)
    if not has_sec:
        errs.append("section .ARM.attributes absente (fail-closed)")
    else:
        cpu = a.get("Tag_CPU_arch")
        if cpu not in prof["cpu_arch"]:
            errs.append("Tag_CPU_arch=%s non autorisé" % cpu)
        if not prof["simd"] and "Tag_Advanced_SIMD_arch" in a:
            errs.append("Tag_Advanced_SIMD_arch=%s interdit" % a["Tag_Advanced_SIMD_arch"])
        fp = a.get("Tag_FP_arch")
        if fp is not None and fp not in prof["fp"]:
            errs.append("Tag_FP_arch=%s non autorisé" % fp)
        hard = a.get("Tag_ABI_VFP_args") == "VFP registers"
        etype = h.get("Type", "")
        if etype.startswith("EXEC") or etype.startswith("DYN"):
            if prof["float_abi"] == "hard" and not hard:
                errs.append("convention flottante soft alors que hard est attendu")
            if prof["float_abi"] == "soft" and hard:
                errs.append("convention flottante hard alors que soft est attendu")
    errs += scan_disasm(tools["objdump"], path, prof)
    return errs, None


def load_allow(path):
    allow = {}
    if not path:
        return allow
    with open(path) as f:
        for line in f:
            line = line.split("#", 1)
            just = line[1].strip() if len(line) > 1 else ""
            d = line[0].strip()
            if d:
                if not re.fullmatch(r"[0-9a-f]{64}", d) or not just:
                    raise SystemExit("liste blanche invalide (SHA-256 + # justification requis) : %r" % d)
                allow[d] = just
    return allow


def iter_files(paths):
    for p in paths:
        if os.path.isdir(p):
            for root, _, files in os.walk(p):
                for n in sorted(files):
                    fp = os.path.join(root, n)
                    if os.path.isfile(fp) and not os.path.islink(fp):
                        yield fp
        elif os.path.isfile(p):
            yield p
        else:
            yield p  # inexistant : signalé plus bas


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--profile", required=True, choices=sorted(PROFILES))
    ap.add_argument("--allowlist")
    ap.add_argument("--cross-prefix", default="arm-linux-gnueabihf-")
    ap.add_argument("--run-qemu", metavar="ELF", help="exécuter l'ELF sous le CPU émulé du profil")
    ap.add_argument("paths", nargs="*")
    a = ap.parse_args()
    prof = PROFILES[a.profile]

    if a.run_qemu:
        q = shutil.which("qemu-arm")
        if not q:
            print("ERREUR : qemu-arm introuvable", file=sys.stderr)
            return 2
        r = subprocess.run([q, "-cpu", prof["qemu"], a.run_qemu])
        print("qemu-arm -cpu %s → code %d" % (prof["qemu"], r.returncode))
        return 0 if r.returncode == 0 else 1

    if not a.paths:
        ap.error("aucun chemin")
    tools = {}
    for t in REQUIRED_TOOLS:
        tools[t] = tool(t, a.cross_prefix)
        if not tools[t]:
            print("ERREUR : outil %s introuvable (fail-closed)" % t, file=sys.stderr)
            return 2
    allow = load_allow(a.allowlist)

    bad = n_elf = 0
    for f in iter_files(a.paths):
        if not os.path.exists(f):
            print("ÉCHEC  %s : inexistant" % f)
            bad += 1
            continue
        if not is_elf(f):
            print("ignoré %s (non-ELF)" % f)
            continue
        n_elf += 1
        errs, note = check_elf(f, prof, tools, allow)
        if errs:
            bad += 1
            print("ÉCHEC  %s" % f)
            for e in errs:
                print("       - %s" % e)
        else:
            print("OK     %s%s" % (f, " — " + note if note else ""))
    print("profil=%s ELF=%d échecs=%d" % (a.profile, n_elf, bad))
    if n_elf == 0:
        print("ERREUR : aucun ELF examiné (fail-closed)", file=sys.stderr)
        return 1
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
