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

# Source de vérité : `nvidia-smi -q -x` (XML). Le 21/12/2026, la requête CSV
# `ecc.errors.uncorrected.aggregate.total` a renvoyé 0 alors que `-q` donnait
# 80 DBE agrégées (relevé GPT 16h21, puis 80 en CSV seul à 18h58) : la sortie
# CSV n'est pas fiable pour ces compteurs sur V100 / pilote 550.163.01.
import xml.etree.ElementTree as ET

COUNTERS = (
    "volatile_sbe", "volatile_dbe", "aggregate_sbe", "aggregate_dbe",
    "retired_sbe", "retired_dbe",
)
XPATH = {
    "volatile_sbe": "ecc_errors/volatile/single_bit/total",
    "volatile_dbe": "ecc_errors/volatile/double_bit/total",
    "aggregate_sbe": "ecc_errors/aggregate/single_bit/total",
    "aggregate_dbe": "ecc_errors/aggregate/double_bit/total",
    "retired_sbe": "retired_pages/multiple_single_bit_retirement/retired_count",
    "retired_dbe": "retired_pages/double_bit_retirement/retired_count",
}
SEVERITY_RANK = {"ok": 0, "warning": 1, "critical": 2}


def _num(value):
    try:
        return int(str(value).strip().split()[0])
    except (ValueError, IndexError, AttributeError):
        return None  # N/A, absent...


def _text(node, path):
    el = node.find(path)
    return el.text if el is not None else None


def parse_xml(xml_text):
    root = ET.fromstring(xml_text)
    gpus = {}
    for gpu in root.findall("gpu"):
        counters = {k: _num(_text(gpu, x)) for k, x in XPATH.items()}
        if all(v is None for v in counters.values()):
            continue  # pas d'ECC sur ce GPU (RTX 3050 Ti)
        pending = any((_text(gpu, "retired_pages/" + t) or "").strip().lower() == "yes"
                      for t in ("pending_blacklist", "pending_retirement"))
        bus = gpu.get("id") or _text(gpu, "pci/pci_bus_id")
        gpus[bus] = {"name": _text(gpu, "product_name") or "GPU",
                     "temperature": _num(_text(gpu, "temperature/gpu_temp")),
                     "pending": pending, **counters}
    return gpus


def read_gpus(nvidia_smi="nvidia-smi"):
    out = subprocess.run([nvidia_smi, "-q", "-x"], check=True,
                         capture_output=True, text=True, timeout=60).stdout
    return parse_xml(out)


def evaluate(current, previous, corrected_warn=100):
    """Retourne la liste des événements à journaliser (transitions seules)."""
    events = []
    for bus, gpu in sorted(current.items()):
        old = previous.get(bus, {})
        base = {"source": "v100-ecc", "gpu": gpu["name"], "pci": bus}

        def delta(key):
            new, before = gpu.get(key), old.get(key)
            if new is None or before is None:
                return 0  # premier relevé : référence, pas d'alerte
            return new - before

        vol_dbe = gpu.get("volatile_dbe") or 0
        if vol_dbe > 0 and (not old or delta("volatile_dbe") > 0):
            events.append({**base, "severity": "critical",
                           "event": "gpu_ecc_uncorrected",
                           "reason": "erreurs ECC non corrigées depuis le chargement du pilote",
                           "value": vol_dbe})
        if delta("aggregate_dbe") > 0:
            events.append({**base, "severity": "critical",
                           "event": "gpu_ecc_dbe_aggregate_increase",
                           "delta": delta("aggregate_dbe"), "value": gpu["aggregate_dbe"]})
        if delta("retired_dbe") > 0:
            events.append({**base, "severity": "critical",
                           "event": "gpu_pages_retired_dbe",
                           "delta": delta("retired_dbe"), "value": gpu["retired_dbe"]})
        if gpu["pending"] and not old.get("pending"):
            events.append({**base, "severity": "critical",
                           "event": "gpu_page_retirement_pending",
                           "reason": "pages à retirer au prochain redémarrage"})
        if delta("retired_sbe") > 0:
            events.append({**base, "severity": "warning",
                           "event": "gpu_pages_retired_sbe",
                           "delta": delta("retired_sbe"), "value": gpu["retired_sbe"]})
        corr = max(delta("volatile_sbe"), delta("aggregate_sbe"))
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
    except (OSError, subprocess.SubprocessError, ValueError, ET.ParseError) as exc:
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
              f"dbe_vol={g['volatile_dbe']} dbe_agg={g['aggregate_dbe']} "
              f"dbe_retired={g['retired_dbe']} sbe_retired={g['retired_sbe']} "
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
