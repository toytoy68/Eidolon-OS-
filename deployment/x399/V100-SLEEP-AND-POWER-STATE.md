# X399 — Garde de veille V100, suivi ECC et états d'alimentation Darme

Auteur : Claude (Opus 5.5), 21/12/2026. Statut : **proposition, rien n'est
installé.** L'installation et chaque test réel sur le X399 attendent l'accord
de toytoy, avec relecture de GPT. Les tests faits jusqu'ici sont hors matériel
(`tests/test_x399_v100_guard.py`, 15/15).

## Origine : incident du 21/12/2026 (journal persistant du X399, boot -1)

- 20/12 23h24:28 : `PM: suspend entry (deep)`. Ollama avait lancé
  `llama-server` (pid 13675), dont le modèle était chargé sur la V100
  (PCI 0000:0c:00).
- 21/12 09h33:07, sortie de veille par WOL : 27 Xid 48 (ECC double bit non
  corrigible), 3 Xid 63 (pages retirées).
- 09h35:48 : Xid 31 (faute MMU). À partir de 09h37:17, soft lockups
  (`khugepaged` → `smp_call_function`), 1 964 au total. L'hôte se fige
  jusqu'au redémarrage au bouton à 16h18.
- Aucun service `nvidia-suspend`/`nvidia-resume`, aucune option
  `NVreg_PreserveVideoMemoryAllocations` : la VRAM n'était protégée par rien
  pendant S3.
- Depuis le redémarrage : 0 erreur ECC volatile, 80 DBE agrégées (compteur
  à vie), 3 pages DBE retirées et actives, aucune en attente. **Les 3 pages
  retirées sont toutes horodatées « Mon Dec 21 09:33:07 2026 »**, et aucune
  page n'avait été retirée avant : comme toute DBE en mémoire provoque un
  retrait de page, cela indique qu'aucune DBE n'avait eu lieu avant ce réveil
  (inférence, le compteur agrégé n'est pas horodaté). Les 80 DBE sont donc
  très probablement toutes du 21/12 à 09h33.
- Rapporté par GPT/toytoy le 21/12 au soir : 5 cycles d'écriture et de
  relecture de la VRAM de la V100 réussis, sans nouvelle erreur ECC (pas vu
  par Claude).

Ce qui n'est pas démontré : le mécanisme exact de la corruption (VRAM pas
maintenue en S3, alimentation de l'adaptateur SXM2, ou carte vieillissante).
D'où le suivi ECC.

En attendant (consigne du 21/12) : **arrêt complet + WOL plutôt que veille**.

## 1. Garde de veille GPU — `gpu-sleep-guard/`

Avant toute veille, le garde :
- arrête les services listés (par défaut `ollama.service`) ;
- attend que `nvidia-smi --query-compute-apps` soit vide (30 s au plus) ;
- **refuse la veille** si un processus CUDA reste, ou si `nvidia-smi` est en
  erreur (fail-closed), puis relance ce qu'il a arrêté.

Au réveil, il relance les services arrêtés et déclenche le contrôle ECC.

Mécanique systemd : l'unité est `RequiredBy=` et `Before=` sur
`systemd-suspend.service` et sur les autres services de veille. Un échec
d'`ExecStart` annule donc la veille (dépendance échouée). `StopWhenUnneeded=yes`
exécute `ExecStop` au réveil, une fois `systemd-suspend.service` terminé.
**Comportement standard de systemd, mais pas encore observé sur le X399 :
à valider (test T2).**

Hors périmètre de ce garde : `NVreg_PreserveVideoMemoryAllocations=1` avec
`nvidia-suspend`. C'est la solution 2 de GPT, à tester séparément. Elle ne
garantit pas l'absence d'erreurs ECC. Le garde reste utile avec elle, car il
évite d'avoir à sauvegarder 32 Go de VRAM.

## 2. Suivi ECC — `v100-ecc/`

Le script lit, sans rien modifier, `nvidia-smi -q -x` (XML) : erreurs ECC
simple et double bit, volatiles et agrégées, et pages retirées (simple et
double bit, en attente). La sortie CSV n'est **pas** utilisée : relevée par
GPT le 21/12, `ecc.errors.uncorrected.aggregate.total` y valait 0 alors que
`-q` donnait 80 DBE agrégées (à 18h58, le CSV seul donnait 80 : sortie
incohérente selon la requête). Il compare au relevé
précédent, stocké dans `/var/lib/eidolon-v100-ecc/last.json`.

Il n'émet que les dégradations, dans `alerts.jsonl` de Darme (`source: v100-ecc`) :
- **critique** : nouvelle erreur non corrigée (volatile), hausse du compteur
  DBE agrégé, nouvelle page DBE retirée, retrait en attente ;
- **avertissement** : nouvelle page SBE retirée, rafale d'au moins 100 erreurs
  corrigées, lecture impossible.

Il tourne au démarrage (+5 min), chaque jour vers 6h17, et à chaque réveil
via le garde. Les GPU sans ECC (la RTX 3050 Ti) sont ignorés.

## 3. États d'alimentation Darme — `darme-power-state/`

Quatre états par hôte : 🟢 `available`, 🔵 `planned_off` (arrêt ou veille
volontaire), 🟠 `starting` (réveil en cours, 10 min de grâce), 🔴 `abnormal`.

- **Déclaration d'une intention** (root, ou plus tard le Power Manager) :
  `darme_power_state.py intent set truenas off --by toytoy --reason "économie rack"`,
  puis `intent set truenas waking` au moment du WOL. On efface avec
  `intent clear truenas`, ou c'est automatique : si l'hôte est revu disponible
  plus de 5 min après l'intention, celle-ci est considérée périmée.
  `--ttl-hours` limite la durée d'un arrêt prévu : au-delà, l'hôte passe en 🔴.
- **Sonde** : connexion TCP sur un port qui n'est **pas** SSH (443 pour
  TrueNAS), toutes les 60 s. 🔴 seulement après 2 échecs consécutifs sans
  intention valable. Aucune sonde SSH, pour ne pas reproduire le problème des
  pénalités du 21/12.
- **Alertes** : transitions uniquement. 🔴 = critique, envoyé sur Discord ;
  les états 🔵 et 🟠 sont informatifs et ne sont pas envoyés.
- **Archivage** : le drop-in `10-require-nas.conf` ajoute un `ExecCondition=`.
  Si le NAS n'est pas 🟢 (ou si son état date de plus de 5 min), l'archivage
  est **sauté sans être en échec**. Il reprend au premier passage après le
  retour du NAS, et rsync rattrape alors tout l'historique local.
- Patch optionnel `discord-relay.source-label.patch` : le préfixe Discord
  indique la vraie source (Alimentation, GPU V100, Netgear), et le retour à la
  normale d'un hôte est aussi transmis.

Limite : Darme tourne sur le X399 et ne peut pas surveiller le X399 lui-même.
L'état du X399 relève du Pi (Power Manager), qui devra utiliser la même
grammaire d'états. Ce point est à voir avec GPT.

## Installation proposée (sur accord de toytoy uniquement)

```sh
# 0. Sauvegarde et point de retour arrière
install -d /var/backups/eidolon-v100-guard-$(date +%Y%m%d)
cp -a /opt/eidolon-darme/discord-relay.py /etc/systemd/system/eidolon-darme-netgear-archive.service /var/backups/eidolon-v100-guard-$(date +%Y%m%d)/
# 1. Garde de veille
install -m 0755 gpu-sleep-guard/eidolon-gpu-sleep-guard /usr/local/sbin/
install -m 0644 gpu-sleep-guard/eidolon-gpu-sleep-guard.conf.example /etc/eidolon-gpu-sleep-guard.conf
install -m 0644 gpu-sleep-guard/eidolon-gpu-sleep-guard.service /etc/systemd/system/
# 2. ECC
install -m 0755 v100-ecc/eidolon-v100-ecc-check.py /opt/eidolon-darme/
install -m 0644 v100-ecc/eidolon-v100-ecc-check.{service,timer} /etc/systemd/system/
# 3. Darme
install -m 0755 darme-power-state/darme_power_state.py /opt/eidolon-darme/
install -m 0644 darme-power-state/power-hosts.json.example /etc/eidolon-darme/power-hosts.json
install -d -m 0755 /var/lib/eidolon-power-intent
install -m 0644 darme-power-state/systemd/eidolon-darme-power-state.{service,timer} /etc/systemd/system/
install -D -m 0644 darme-power-state/systemd/eidolon-darme-netgear-archive.service.d/10-require-nas.conf \
  /etc/systemd/system/eidolon-darme-netgear-archive.service.d/10-require-nas.conf
systemctl daemon-reload
systemctl enable eidolon-gpu-sleep-guard.service      # crée les liens RequiredBy
systemctl enable --now eidolon-v100-ecc-check.timer eidolon-darme-power-state.timer
```

Retour arrière :
`systemctl disable --now eidolon-gpu-sleep-guard.service eidolon-v100-ecc-check.timer eidolon-darme-power-state.timer`,
puis suppression du drop-in et `daemon-reload`. Les données de Darme ne sont
pas touchées : seuls `host-state.json` et des lignes ajoutées à
`alerts.jsonl` sont nouveaux.

## Plan de test

Les tests sur la machine se font avec toytoy sur place, ce week-end.

- **T0, hors matériel (fait)** : `python3 -m unittest tests/test_x399_v100_guard.py`,
  15/15, dont une capture réelle du X399. `systemd-analyze verify` passe sur les 5 unités.
- **T1, sans veille** : `eidolon-gpu-sleep-guard pre` avec Ollama chargé →
  Ollama s'arrête, la V100 est libérée, code 0. Puis `post` → Ollama est
  relancé et le contrôle ECC lancé.
- **T2, refus** : un processus CUDA hors liste (par exemple `llama-server`
  lancé à la main) puis `systemctl suspend` → **la veille doit être refusée**
  et le journal doit contenir « REFUS DE VEILLE ».
- **T3, veille réelle** (toytoy devant la machine) : `systemctl suspend`, WOL,
  puis contrôle de l'absence de Xid, de soft lockup et de nouvelle page
  retirée.
- **T4, Darme** : `intent set truenas off` puis arrêt du NAS → 🔵, archivage
  sauté sans alerte. WOL avec `intent set truenas waking` → 🟠 puis 🟢, et
  archivage rattrapé.

Critère d'arrêt : au moindre Xid 48/63, ou si une nouvelle page est retirée
après T3, on arrête la veille S3 pour le X399 (arrêt complet seulement) et on
rouvre le diagnostic matériel de la V100.
