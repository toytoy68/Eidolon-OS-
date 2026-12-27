#!/usr/bin/env python3
"""make_events.py — scénario tactile synthétique pour sat-demo --events (Claude, 20/12/2026).

Écrit une suite brute de struct input_event (MT protocole B) :
  1. tape sur « Personnaliser »      → page Personnaliser
  2. tape sur la pièce « Cuisine »   → pièce 1
  3. tape sur « Terminer »           → retour à l'accueil (Cuisine)
  4. tape sur l'onglet « Parler »    → page Parler
  5. appui MAINTENU sur le bouton PTT (le doigt reste posé à la fin)
Coordonnées logiques 800×480 du moteur GPT (commit daae6ed), converties en brut 0..4095.

Scénario « veille » (--scenario veille, politique d'écran de GPT, pièce Salon) :
  10 min 40 s sans contact (atténuation à 2 min, extinction à 10 min ; 4 événements
  vides = 20 ms rejoués), tape sur l'onglet « Parler » → RÉVEIL SEUL (page inchangée),
  courte attente, nouvelle tape → page Parler.

Usage : make_events.py --event-size 16|24 [--scenario base|veille] SORTIE
  16 octets : ARM 32 bits (musl time64 : __sec/__usec sur 32 bits) ; 24 : hôte 64 bits.
"""
import argparse, struct

LW, LH = 800, 480
EV_SYN, EV_KEY, EV_ABS = 0, 1, 3
SYN_REPORT, BTN_TOUCH = 0, 0x14a
ABS_MT_SLOT, ABS_MT_POSITION_X, ABS_MT_POSITION_Y, ABS_MT_TRACKING_ID = 0x2f, 0x35, 0x36, 0x39


def raw(v, n):
    return round(v * 4095 / (n - 1))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--event-size", type=int, choices=(16, 24), required=True)
    ap.add_argument("--scenario", choices=("base", "veille", "veille-ptt", "prefs"), default="base")
    ap.add_argument("out")
    a = ap.parse_args()
    fmt = "<IIHHi" if a.event_size == 16 else "<QQHHi"
    evs = []

    def ev(t, c, v):
        evs.append(struct.pack(fmt, 0, 0, t, c, v))

    def down(x, y, tid):
        ev(EV_ABS, ABS_MT_SLOT, 0); ev(EV_ABS, ABS_MT_TRACKING_ID, tid)
        ev(EV_ABS, ABS_MT_POSITION_X, raw(x, LW)); ev(EV_ABS, ABS_MT_POSITION_Y, raw(y, LH))
        ev(EV_KEY, BTN_TOUCH, 1); ev(EV_SYN, SYN_REPORT, 0)

    def up():
        ev(EV_ABS, ABS_MT_TRACKING_ID, -1); ev(EV_KEY, BTN_TOUCH, 0); ev(EV_SYN, SYN_REPORT, 0)

    def idle(n):
        for _ in range(n):
            ev(EV_SYN, SYN_REPORT, 0)

    tid = 10
    if a.scenario == "prefs":
        # Bienvenue → Personnaliser → Réglages écran → luminosité active −5 → Enregistrer,
        # puis −5 et retour Bienvenue (sauvegarde demandée par la navigation, coalescée)
        for x, y in [(92, 436), (699, 93), (661, 380), (56, 248), (690, 380)]:
            down(x, y, tid); idle(3); up(); idle(10); tid += 1
        idle(50)
        for x, y in [(56, 248), (92, 436)]:
            down(x, y, tid); idle(3); up(); idle(10); tid += 1
        idle(100)
        with open(a.out, "wb") as f:
            f.write(b"".join(evs))
        print("%d événements, %d octets" % (len(evs), len(evs) * a.event_size))
        return
    if a.scenario == "veille-ptt":
        # page Parler, extinction, tape de réveil sur le PTT, 2e appui PTT 60 ms après
        # (présentations en échec, banc --lab-fail-wake), 3e appui PTT maintenu après
        down(400, 436, tid); idle(3); up(); idle(4); tid += 1
        idle(4 * (640000 // 20))
        down(400, 328, tid); idle(3); up(); tid += 1          # réveil
        down(400, 328, tid); idle(3); up(); tid += 1          # pendant les échecs : avalé
        idle(4 * 40)                                          # 800 ms
        down(400, 328, tid); idle(12)                         # PTT réel, maintenu
        with open(a.out, "wb") as f:
            f.write(b"".join(evs))
        print("%d événements, %d octets" % (len(evs), len(evs) * a.event_size))
        return
    if a.scenario == "veille":
        idle(4 * (640000 // 20))                   # 640 s
        down(400, 436, tid); idle(3); up(); idle(4 * 25); tid += 1   # réveil, puis 500 ms
        down(400, 436, tid); idle(3); up(); idle(8)
        with open(a.out, "wb") as f:
            f.write(b"".join(evs))
        print("%d événements, %d octets" % (len(evs), len(evs) * a.event_size))
        return
    for x, y in [(699, 93), (304, 158), (699, 93), (400, 436)]:
        down(x, y, tid); idle(3); up(); idle(4); tid += 1
    down(400, 328, tid)       # PTT maintenu
    idle(12)
    with open(a.out, "wb") as f:
        f.write(b"".join(evs))
    print("%d événements, %d octets" % (len(evs), len(evs) * a.event_size))


if __name__ == "__main__":
    main()
