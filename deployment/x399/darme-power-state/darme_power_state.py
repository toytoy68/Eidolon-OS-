#!/usr/bin/python3
# ==========================================================
# Projet      : Eidolon-OS
# Organisation: Eidolon Core Technologies (ECT)
# Script      : darme_power_state.py
# Description : États d'alimentation Darme (disponible / arrêt volontaire /
#               démarrage / injoignable anormal) et suspension des tâches
#               qui dépendent d'une machine arrêtée volontairement
# Standard    : Eidolon Presentation Standard v1
# ==========================================================
"""Trois commandes :

  intent set HOST off|sleep|waking [--by QUI] [--reason TXT] [--ttl-hours N]
  intent clear HOST | intent show
      Déclare l'intention d'arrêt/réveil (root). Fichier : INTENTS (0644).

  check
      Sonde chaque hôte configuré (TCP sur un port non-SSH, sans
      authentification ni bannière), classe son état, écrit host-state.json
      et n'émet dans alerts.jsonl que les transitions.

  require-available HOST
      Pour ExecCondition= : 0 si HOST est « available », 1 sinon (l'unité est
      alors sautée, pas en échec).

États : available 🟢, planned_off 🔵, starting 🟠, abnormal 🔴.
Ne sonde jamais SSH (voir l'incident PerSourcePenalties du 21/12/2026).
"""
import argparse, datetime as dt, json, os, pathlib, socket, sys

INTENTS = pathlib.Path(os.environ.get(
    "DARME_POWER_INTENTS", "/var/lib/eidolon-power-intent/intents.json"))
CONFIG = pathlib.Path(os.environ.get(
    "DARME_POWER_CONFIG", "/etc/eidolon-darme/power-hosts.json"))
STATE_DIR = pathlib.Path(os.environ.get(
    "DARME_POWER_STATE", "/var/lib/eidolon-darme-snmp"))
DEFAULTS = {"boot_grace_s": 600, "fail_threshold": 2, "supersede_s": 300,
            "timeout_s": 2.0}
EMOJI = {"available": "🟢", "planned_off": "🔵", "starting": "🟠",
         "abnormal": "🔴", "unknown": "⚪"}


def now_utc():
    return dt.datetime.now(dt.timezone.utc)


def parse_ts(value):
    ts = dt.datetime.fromisoformat(value)
    if ts.tzinfo is None:
        raise ValueError("naive timestamp")
    return ts


def load_json(path, default):
    try:
        return json.loads(pathlib.Path(path).read_text())
    except (OSError, ValueError):
        return default


def atomic_write(path, data, mode=0o644):
    path = pathlib.Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(".tmp")
    tmp.write_text(json.dumps(data, ensure_ascii=False, indent=1) + "\n")
    os.chmod(tmp, mode)
    tmp.replace(path)


def probe_tcp(addr, port, timeout):
    try:
        with socket.create_connection((addr, port), timeout=timeout):
            return True
    except OSError:
        return False


def classify(host_cfg, intent, prev, reachable, now, cfg):
    """Fonction pure : retourne (état, raison, nouvel enregistrement)."""
    rec = dict(prev or {})
    rec.setdefault("state", "unknown")
    if reachable:
        rec["fail_count"] = 0
        rec["last_available"] = now.isoformat()
        rec.update(state="available", reason=None)
        return rec
    rec["fail_count"] = int(rec.get("fail_count", 0)) + 1

    if intent:
        set_at = parse_ts(intent["set_at"])
        last_av = rec.get("last_available")
        superseded = bool(last_av) and \
            parse_ts(last_av) > set_at + dt.timedelta(seconds=cfg["supersede_s"])
        expired = bool(intent.get("expires_at")) and now > parse_ts(intent["expires_at"])
        if not superseded and not expired:
            if intent["state"] in ("off", "sleep"):
                rec.update(state="planned_off", reason="intent_" + intent["state"])
                return rec
            if intent["state"] == "waking":
                if (now - set_at).total_seconds() <= cfg["boot_grace_s"]:
                    rec.update(state="starting", reason="waking")
                else:
                    rec.update(state="abnormal", reason="boot_timeout")
                return rec
        if expired:
            rec.update(state="abnormal", reason="planned_off_expired")
            return rec
    # Pas d'intention valable : anormal seulement après N échecs consécutifs.
    if rec["fail_count"] >= cfg["fail_threshold"]:
        rec.update(state="abnormal", reason="unreachable")
    return rec


def transition_event(host, old, new, now):
    if old == new["state"]:
        return None
    state = new["state"]
    sev = "critical" if state == "abnormal" else "info"
    name = {"available": "host_available", "planned_off": "host_planned_off",
            "starting": "host_starting", "abnormal": "host_unreachable"}[state]
    if state == "available" and old == "abnormal":
        name = "host_restored"
    ev = {"timestamp": now.isoformat(), "source": "power", "severity": sev,
          "event": name, "host": host, "previous": old}
    if new.get("reason"):
        ev["reason"] = new["reason"]
    return ev


def cmd_check(_args):
    cfg_all = load_json(CONFIG, None)
    if not cfg_all or "hosts" not in cfg_all:
        print("configuration absente : " + str(CONFIG), file=sys.stderr)
        return 2
    cfg = {**DEFAULTS, **cfg_all.get("defaults", {})}
    intents = load_json(INTENTS, {})
    state_file = STATE_DIR / "host-state.json"
    states = load_json(state_file, {})
    now = now_utc()
    events = []
    for host, hc in sorted(cfg_all["hosts"].items()):
        reachable = probe_tcp(hc["address"], int(hc["port"]), cfg["timeout_s"])
        prev = states.get(host, {})
        new = classify(hc, intents.get(host), prev, reachable, now, cfg)
        new["checked_at"] = now.isoformat()
        ev = transition_event(host, prev.get("state", "unknown"), new, now)
        if ev and not (ev["event"] == "host_available"
                       and prev.get("state", "unknown") == "unknown"):
            events.append(ev)
        states[host] = new
        print(f"{EMOJI[new['state']]} {host}: {new['state']}"
              + (f" ({new['reason']})" if new.get("reason") else ""))
    if events:
        with (STATE_DIR / "alerts.jsonl").open("a", encoding="utf-8") as f:
            for ev in events:
                f.write(json.dumps(ev, ensure_ascii=False) + "\n")
                print("DARME_ALERT " + json.dumps(ev, ensure_ascii=False), flush=True)
    atomic_write(state_file, states)
    return 0


def cmd_require(args):
    st = load_json(STATE_DIR / "host-state.json", {}).get(args.host, {})
    state = st.get("state", "unknown")
    try:
        fresh = (now_utc() - parse_ts(st["checked_at"])).total_seconds() < 300
    except (KeyError, ValueError, TypeError):
        fresh = False
    if state == "available" and fresh:
        return 0
    print(f"{args.host} {state}{'' if fresh else ' (état périmé)'} : tâche sautée")
    return 1


def cmd_intent(args):
    intents = load_json(INTENTS, {})
    if args.action == "show":
        print(json.dumps(intents, ensure_ascii=False, indent=1))
        return 0
    if args.action == "clear":
        intents.pop(args.host, None)
    else:
        now = now_utc()
        item = {"state": args.state, "set_at": now.isoformat(),
                "by": args.by, "reason": args.reason}
        if args.ttl_hours:
            item["expires_at"] = (now + dt.timedelta(hours=args.ttl_hours)).isoformat()
        intents[args.host] = item
    atomic_write(INTENTS, intents, 0o644)
    print("intention enregistrée" if args.action == "set" else "intention effacée")
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("check")
    rq = sub.add_parser("require-available")
    rq.add_argument("host")
    it = sub.add_parser("intent")
    isub = it.add_subparsers(dest="action", required=True)
    s = isub.add_parser("set")
    s.add_argument("host")
    s.add_argument("state", choices=("off", "sleep", "waking"))
    s.add_argument("--by", default=os.environ.get("SUDO_USER") or "inconnu")
    s.add_argument("--reason", default="")
    s.add_argument("--ttl-hours", type=float, default=0)
    c = isub.add_parser("clear")
    c.add_argument("host")
    isub.add_parser("show")
    args = ap.parse_args(argv)
    return {"check": cmd_check, "require-available": cmd_require,
            "intent": cmd_intent}[args.cmd](args)


if __name__ == "__main__":
    sys.exit(main())
