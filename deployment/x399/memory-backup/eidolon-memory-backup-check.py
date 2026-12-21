#!/usr/bin/python3
# ==========================================================
# Projet      : Eidolon-OS
# Organisation: Eidolon Core Technologies (ECT)
# Script      : eidolon-memory-backup-check.py
# Description : Alerte Darme si la dernière sauvegarde ou le dernier test de
#               restauration du Memory Engine sont trop anciens
# Standard    : Eidolon Presentation Standard v1
# ==========================================================
"""Le X399 est éteint hors usage : une sauvegarde « vieille de 3 jours » n'est
pas anormale s'il est resté éteint. On n'alerte donc que si l'hôte tourne
depuis plus de GRACE heures. N'émet que les transitions (pas de répétition).
Codes : 0 OK, 1 en retard (alerte émise).
"""
import argparse, datetime as dt, json, pathlib, sys


def age_hours(path, key, now):
    try:
        ts = dt.datetime.fromisoformat(json.loads(pathlib.Path(path).read_text())[key])
        return (now - ts).total_seconds() / 3600
    except (OSError, ValueError, KeyError, TypeError):
        return None  # jamais fait ou illisible


def uptime_hours(proc="/proc/uptime"):
    return float(pathlib.Path(proc).read_text().split()[0]) / 3600


def evaluate(backup_age, restore_age, uptime, max_backup, max_restore, grace):
    problems = []
    if uptime < grace:
        return problems
    if backup_age is None or backup_age > max_backup:
        problems.append(("backup_stale", "dernière sauvegarde : "
                         + ("jamais" if backup_age is None else f"il y a {backup_age:.0f} h")))
    if restore_age is None or restore_age > max_restore:
        problems.append(("restore_test_stale", "dernier test de restauration : "
                         + ("jamais" if restore_age is None else f"il y a {restore_age / 24:.0f} j")))
    return problems


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--state", default="/var/lib/eidolon-memory-backup")
    ap.add_argument("--alerts", default="/var/lib/eidolon-darme-snmp/alerts.jsonl")
    ap.add_argument("--max-backup-hours", type=float, default=36)
    ap.add_argument("--max-restore-days", type=float, default=8)
    ap.add_argument("--grace-hours", type=float, default=2)
    ap.add_argument("--uptime-file", default="/proc/uptime")
    a = ap.parse_args(argv)
    now = dt.datetime.now(dt.timezone.utc)
    state = pathlib.Path(a.state)
    problems = evaluate(age_hours(state / "last-success.json", "last_success", now),
                        age_hours(state / "last-restore-test.json", "last_restore_test", now),
                        uptime_hours(a.uptime_file), a.max_backup_hours,
                        a.max_restore_days * 24, a.grace_hours)
    flags_file = state / "check-flags.json"
    try:
        previous = set(json.loads(flags_file.read_text()))
    except (OSError, ValueError):
        previous = set()
    current = {p[0] for p in problems}
    events = [{"timestamp": now.isoformat(), "source": "backup", "severity": "critical",
               "event": e, "target": "Memory-engine", "reason": r}
              for e, r in problems if e not in previous]
    events += [{"timestamp": now.isoformat(), "source": "backup", "severity": "info",
                "event": e.replace("_stale", "_ok"), "target": "Memory-engine"}
               for e in previous - current]
    if events:
        with open(a.alerts, "a", encoding="utf-8") as f:
            for e in events:
                f.write(json.dumps(e, ensure_ascii=False) + "\n")
                print("DARME_ALERT " + json.dumps(e, ensure_ascii=False))
    state.mkdir(parents=True, exist_ok=True)
    flags_file.write_text(json.dumps(sorted(current)) + "\n")
    for e, r in problems:
        print(f"EN RETARD {e}: {r}")
    if not problems:
        print("OK : sauvegarde et test de restauration à jour (ou hôte démarré depuis peu)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
