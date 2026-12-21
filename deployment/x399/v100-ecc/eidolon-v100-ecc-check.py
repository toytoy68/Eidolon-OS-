#!/usr/bin/python3
# ==========================================================
# Projet      : Eidolon-OS
# Organisation: Eidolon Core Technologies (ECT)
# Script      : eidolon-v100-ecc-check.py
# Description : Suivi des compteurs ECC et des pages retirées des GPU
#               (V100), alerte Darme sur toute dégradation
# Standard    : Eidolon Presentation Standard v1
# ==========================================================
"""Lecture seule : interroge nvidia-smi, compare au dernier relevé et écrit
les dégradations dans le journal d'alertes Darme (lu par discord-relay.py).
Ne modifie jamais le GPU ni le pilote. Les GPU sans ECC (RTX 3050 Ti : N/A)
sont ignorés.
Code retour : 0 OK, 1 avertissement, 2 critique, 3 lecture impossible.
"""
import argparse, datetime as dt, json, os, pathlib, subprocess, sys

FIELDS = (
    "index", "pci.bus_id", "name", "temperature.gpu",
    "ecc.errors.corrected.volatile.total",
    "ecc.errors.uncorrected.volatile.total",
    "ecc.errors.uncorrected.aggregate.total",
    "retired_pages.single_bit_ecc.count",
    "retired_pages.double_bit.count",
    "retired_pages.pending",
)
COUNTERS = FIELDS[4:9]
SEVERITY_RANK = {"ok": 0, "warning": 1, "critical": 2}


def _num(value):
    value = value.strip()
    try:
        return int(value)
    except ValueError:
        return None  # [N/A], [Not Supported]...


def read_gpus(nvidia_smi="nvidia-smi"):
    out = subprocess.run(
        [nvidia_smi, "--query-gpu=" + ",".join(FIELDS),
         "--format=csv,noheader,nounits"],
        check=True, capture_output=True, text=True, timeout=30).stdout
    gpus = {}
    for line in out.splitlines():
        if not line.strip():
            continue
        parts = [p.strip() for p in line.split(",")]
        if len(parts) != len(FIELDS):
            raise ValueError("unexpected nvidia-smi line: " + line)
        row = dict(zip(FIELDS, parts))
        counters = {k: _num(row[k]) for k in COUNTERS}
        if all(v is None for v in counters.values()):
            continue  # pas d'ECC sur ce GPU
        gpus[row["pci.bus_id"]] = {
            "name": row["name"], "temperature": _num(row["temperature.gpu"]),
            "pending": row["retired_pages.pending"].lower() in ("yes", "1"),
            **counters}
    return gpus


def evaluate(current, previous, corrected_warn=100):
    """Retourne la liste des événements à journaliser."""
    events = []
    for bus, gpu in sorted(current.items()):
        old = previous.get(bus, {})
        base = {"source": "v100-ecc", "gpu": gpu["name"], "pci": bus}

        def delta(key):
            new, before = gpu.get(key), old.get(key)
            if new is None:
                return 0
            return new - (before if before is not None else new)

        if (gpu.get("ecc.errors.uncorrected.volatile.total") or 0) > 0 and \
                (delta("ecc.errors.uncorrected.volatile.total") > 0 or not old):
            events.append({**base, "severity": "critical",
                           "event": "gpu_ecc_uncorrected",
                           "reason": "erreurs ECC non corrigées depuis le chargement du pilote",
                           "value": gpu["ecc.errors.uncorrected.volatile.total"]})
        if delta("retired_pages.double_bit.count") > 0:
            events.append({**base, "severity": "critical",
                           "event": "gpu_pages_retired_dbe",
                           "delta": delta("retired_pages.double_bit.count"),
                           "value": gpu["retired_pages.double_bit.count"]})
        if gpu["pending"] and not old.get("pending"):
            events.append({**base, "severity": "critical",
                           "event": "gpu_page_retirement_pending",
                           "reason": "pages à retirer au prochain redémarrage"})
        if delta("retired_pages.single_bit_ecc.count") > 0:
            events.append({**base, "severity": "warning",
                           "event": "gpu_pages_retired_sbe",
                           "delta": delta("retired_pages.single_bit_ecc.count"),
                           "value": gpu["retired_pages.single_bit_ecc.count"]})
        corr = delta("ecc.errors.corrected.volatile.total")
        if corr >= corrected_warn:
            events.append({**base, "severity": "warning",
                           "event": "gpu_ecc_corrected_burst", "delta": corr})
    return events


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--state", default=os.environ.get(
        "STATE_DIRECTORY", "/var/lib/eidolon-v100-ecc"))
    ap.add_argument("--alerts", default="/var/lib/eidolon-darme-snmp/alerts.jsonl")
    ap.add_argument("--event", default="periodic", help="periodic|resume|boot")
    ap.add_argument("--nvidia-smi", default="nvidia-smi")
    ap.add_argument("--corrected-warn", type=int, default=100)
    args = ap.parse_args(argv)

    now = dt.datetime.now(dt.timezone.utc).isoformat()
    state_file = pathlib.Path(args.state) / "last.json"
    try:
        current = read_gpus(args.nvidia_smi)
    except (OSError, subprocess.SubprocessError, ValueError) as exc:
        event = {"timestamp": now, "source": "v100-ecc", "severity": "warning",
                 "event": "gpu_ecc_unreadable", "reason": str(exc)[:200]}
        _emit([event], args.alerts)
        return 3
    try:
        previous = json.loads(state_file.read_text()).get("gpus", {})
    except (OSError, ValueError):
        previous = {}

    events = evaluate(current, previous, args.corrected_warn)
    for e in events:
        e["timestamp"] = now
        e["trigger"] = args.event
    _emit(events, args.alerts)

    state_file.parent.mkdir(parents=True, exist_ok=True)
    tmp = state_file.with_suffix(".tmp")
    tmp.write_text(json.dumps({"checked_at": now, "trigger": args.event,
                               "gpus": current}, indent=1) + "\n")
    tmp.replace(state_file)
    for bus, g in sorted(current.items()):
        print(f"{g['name']} {bus}: temp={g['temperature']}C "
              f"uncorr_vol={g['ecc.errors.uncorrected.volatile.total']} "
              f"dbe_retired={g['retired_pages.double_bit.count']} "
              f"sbe_retired={g['retired_pages.single_bit_ecc.count']} "
              f"pending={g['pending']}")
    worst = max((SEVERITY_RANK[e["severity"]] for e in events), default=0)
    return worst


def _emit(events, alerts_path):
    for e in events:
        print("DARME_ALERT " + json.dumps(e, ensure_ascii=False), flush=True)
    if not events:
        return
    try:
        with open(alerts_path, "a", encoding="utf-8") as f:
            for e in events:
                f.write(json.dumps(e, ensure_ascii=False) + "\n")
    except OSError as exc:
        print("alerts.jsonl non accessible : " + str(exc), file=sys.stderr)


if __name__ == "__main__":
    sys.exit(main())
