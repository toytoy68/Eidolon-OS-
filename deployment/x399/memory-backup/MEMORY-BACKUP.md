# Sauvegarde du Memory Engine vers le SSD du Pi

Auteur : Claude (Opus 5.5), 21/12/2026. Statut : **proposition, rien n'est
installé** ni sur le X399 ni sur le Pi. L'installation, la première
sauvegarde et chaque test réel attendent l'accord de toytoy, avec relecture
de GPT. Tests hors matériel : `tests/test_memory_backup.py`, 24/24
(virsh, borg, rsync, WOL et API TrueNAS simulés). `shellcheck` et `systemd-analyze verify` passent.

## Pourquoi

Audit du 21/12 (lecture seule) : il n'existe qu'**une seule copie** de
`/srv/eidolon/data/vm-images/roles/Memory-engine.qcow2` (9,5 Gio), et aucun
outil de sauvegarde. Les copies existantes sont anciennes : snapshot LVM de la
VM 110 du 03/10, archives de migration du 02/11. Le NAS est souvent éteint.

Le Pi 4 (1 Go de RAM, allumé en permanence) a un SSD SATA de 512 Go en USB 3.0.
C'est la seule machine toujours allumée avec de la place : elle reçoit la
**copie principale**. **Décision de toytoy (21/12) : seconde copie sur le
NAS**, par un service autorisé à réveiller le NAS, copier, puis le couper.

Relevé par GPT sur le Pi le 21/12, non revérifié par Claude : le SSD est le
**système de fichiers racine** (`/`), 442 Gio libres, 526 Mio de RAM
disponible, borg absent. Le dépôt va donc dans `/srv/eidolon-backup`.

## Principe

1. **Instantané cohérent** : `virsh snapshot-create-as --disk-only --quiesce`.
   L'agent invité (QEMU GA 10.0.13, `guest-fsfreeze-*` disponibles, vérifié le
   21/12) gèle les systèmes de fichiers de la VM. La VM écrit ensuite dans un
   fichier overlay, et l'image de base reste figée et cohérente. La VM ne
   s'arrête pas.
2. **Envoi** de l'image de base, du XML de la VM et d'un manifeste (SHA-256,
   taille, type de cohérence) vers un dépôt **borg** chiffré sur le Pi.
   borg déduplique : après la première fois, seuls les blocs modifiés
   transitent.
3. **Refusion** : `virsh blockcommit --active --pivot`. L'overlay est réintégré
   et la VM revient sur son image d'origine. Le script vérifie ce retour avant
   de supprimer l'overlay.

Garde-fous :
- **Gel invité refusé** : abandon sans toucher à la VM (code 5).
  `ALLOW_CRASH_CONSISTENT=yes` permet de sauvegarder quand même, avec une
  étiquette et une alerte.
- **Refusion échouée** : l'overlay est **conservé**, car il contient les
  écritures récentes, et une alerte critique est émise. **Ne jamais supprimer
  ce fichier à la main** : refaire `virsh blockcommit Memory-engine vda --active --pivot`.
- **Overlay d'une exécution précédente encore actif** : refus de démarrer.
- **Dépôt injoignable** : abandon avant l'instantané (code 4).
- **Veille et arrêt** bloqués (`systemd-inhibit`) pendant l'opération. Le
  Power Manager du Pi doit respecter ce verrou : voir `systemd-inhibit --list`
  avant un arrêt programmé.
- **État de la VM** : seuls deux états sont acceptés. « running » donne un
  instantané à chaud, « shut off » une copie à froid. En pause, en cours
  d'arrêt, plantée ou état illisible : **refus** (code 6) et alerte. On ne
  suppose jamais que l'image est au repos (correction demandée par GPT).

## Sécurité du dépôt

- **Ajout seul** : la clé SSH du X399 ne peut lancer que
  `borg serve --append-only --restrict-to-path /srv/eidolon-backup`,
  et seulement depuis 192.168.1.51 (`pi/authorized_keys.example`). Un X399
  compromis peut ajouter des archives, pas effacer l'historique.
- **Rotation sur le Pi seulement** (`pi/eidolon-backup-prune`, accès local) :
  7 quotidiennes, 4 hebdomadaires, 6 mensuelles, puis `borg compact`.
- **Piège du mode append-only** (signalé par GPT, documenté par borg) : une
  suppression demandée par un client compromis est consignée dans le journal
  du dépôt et devient **définitive au premier prune ou compact** lancé
  localement. Garde : le X399 ne fait qu'ajouter, donc la liste des archives
  ne peut que grandir entre deux rotations. Avant tout prune, le script compare
  la liste à la référence enregistrée après la rotation précédente. **Une seule
  archive disparue → ni prune ni compact, alerte critique** (code 4), puis
  examen du fichier `transactions` du dépôt et retour au dernier état sain
  (procédure borg « append-only mode »). La copie NAS applique la même garde
  avant même de réveiller le NAS, pour ne pas propager une suppression.
- **borg 1.2 ou plus récent sur le Pi** : en 1.1, toute écriture compacte
  automatiquement, ce qui annulerait la garde. `borg check` sans `--repair`
  et `borg list` n'écrivent rien.
- **Chiffrement** `repokey-blake2`. La phrase de passe est dans
  `/etc/eidolon-memory-backup/passphrase` (0600 root) sur le X399, et dans
  `/etc/eidolon-backup/passphrase` (0600) sur le Pi pour la rotation.
  **toytoy doit conserver hors ligne une copie de la phrase de passe et de la
  clé exportée (`borg key export`)** : sans elles, les sauvegardes sont
  illisibles.
- **Sonde réseau** : la sauvegarde passe par une session SSH authentifiée. Ce
  n'est pas une sonde TCP sans authentification, donc pas de pénalité
  `noauth` côté Pi.

## Fichiers

| Fichier | Où | Rôle |
| --- | --- | --- |
| `eidolon-memory-backup` | X399 `/usr/local/sbin/` | Sauvegarde (root) |
| `eidolon-memory-restore-test` | X399 `/usr/local/sbin/` | Restauration dans `/srv/eidolon/work/restore-test/run-*`, puis contrôle SHA-256, `qemu-img check` et `virt-xml-validate`, puis nettoyage |
| `eidolon-memory-backup-check.py` | X399 `/opt/eidolon-darme/` | Alerte Darme si la sauvegarde a plus de 36 h ou le test de restauration plus de 8 j, **seulement si l'hôte tourne depuis plus de 2 h** (le X399 est souvent éteint). Transitions seulement. |
| `systemd/*.service`, `*.timer` | X399 `/etc/systemd/system/` | Sauvegarde vers 03h17 (rattrapée au démarrage si le X399 était éteint), test de restauration le dimanche vers 04h47, contrôle toutes les heures |
| `backup.conf.example` | X399 `/etc/eidolon-memory-backup/backup.conf` | Paramètres |
| `pi/eidolon-backup-prune` (+ unités) | Pi `/usr/local/sbin/` | Rotation et `borg check --repository-only`, le samedi vers 12h23 |
| `pi/authorized_keys.example` | Pi `~eidolon-backup/.ssh/authorized_keys` | Clé restreinte |
| `pi/eidolon-backup-nas-sync` (+ unités) | Pi `/usr/local/sbin/` | Seconde copie sur TrueNAS, le samedi vers 13h23, après la rotation |
| `pi/truenas-account.md` | — | Compte de copie, clé API et snapshots à créer sur TrueNAS |

## Seconde copie sur le NAS

`pi/eidolon-backup-nas-sync`, chaque samedi après la rotation :
1. **Garde** : archives disparues → arrêt avant tout réveil.
2. Si le NAS est éteint, **réveil par WOL** (MAC 1a:4b:24:b6:98:2a, relevée par
   GPT le 21/12). On attend qu'il réponde sur 443 (10 min au plus), puis
   60 s pour le montage des pools. S'il était déjà allumé, **il le restera**.
3. **Copie** `rsync -a --delete` du dépôt sous `borg with-lock`, ce qui évite de
   copier pendant une sauvegarde. Ensuite, **seconde passe par empreintes à
   blanc** : elle doit trouver 0 différence.
4. **Arrêt du NAS seulement si** ce service l'a réveillé, si la copie est
   vérifiée, et si aucune tâche TrueNAS ne tourne (scrub, réplication, mise à
   jour…), via l'API (`core/get_jobs`, puis `system/shutdown`). Dans tous les
   autres cas, le NAS reste allumé et une alerte dit pourquoi.

Côté TrueNAS, voir `pi/truenas-account.md` : compte limité par rrsync au seul
dataset, clé API dédiée, certificat épinglé, et **snapshots TrueNAS
périodiques du dataset**. Ils sont la seconde ligne de défense si une
suppression atteignait malgré tout le miroir. La forme exacte de l'API
dépend de la version de TrueNAS : à vérifier avant la mise en service.

Les alertes vont dans `/var/lib/eidolon-darme-snmp/alerts.jsonl` avec
`source: backup`. Avec le patch du relais Discord proposé sur
`claude/x399-v100-sleep-guard`, elles apparaissent sous un préfixe
correct ; sans lui, elles s'affichent sous « Netgear ».

## Installation proposée (sur accord de toytoy)

**À vérifier d'abord sur le Pi** (personne de nous deux n'a pu le lire) :
point de montage réel du SSD (`/srv/eidolon-backup` est une hypothèse), système
de fichiers, place libre, version de borg disponible (`apt-cache policy
borgbackup`). borg 1.4 côté X399 et 1.2 côté Pi sont compatibles (même série
1.x). Le Pi 4 1 Go suffit pour `borg serve` sur un dépôt de cette taille.

Sur le Pi :
```sh
sudo apt install borgbackup
sudo useradd --system --home /srv/eidolon-backup --shell /bin/sh eidolon-backup
sudo install -d -o eidolon-backup -g eidolon-backup -m 0700 /srv/eidolon-backup /srv/eidolon-backup/.ssh
# authorized_keys : une ligne d'après pi/authorized_keys.example (clé publique du X399)
sudo -u eidolon-backup borg init --encryption=repokey-blake2 /srv/eidolon-backup/memory-engine
sudo -u eidolon-backup borg key export /srv/eidolon-backup/memory-engine /tmp/memory-engine.key   # à mettre hors ligne, puis supprimer
```
Le shell est `/bin/sh` et non `nologin` : sshd exécute la commande forcée via
le shell de l'utilisateur, et `nologin` la bloquerait. La ligne
`command=…,restrict` interdit toujours l'ouverture d'un shell interactif.

Sur le X399 :
```sh
sudo apt install borgbackup
sudo install -d -m 0700 /etc/eidolon-memory-backup
sudo ssh-keygen -t ed25519 -N '' -C eidolon-memory-backup@eidolon-os -f /etc/eidolon-memory-backup/id_ed25519
sudo ssh-keyscan -t ed25519 192.168.1.81 > /etc/eidolon-memory-backup/known_hosts   # empreinte à comparer avec celle du Pi
# phrase de passe → /etc/eidolon-memory-backup/passphrase (0600)
sudo install -m 0600 backup.conf.example /etc/eidolon-memory-backup/backup.conf
sudo install -m 0755 eidolon-memory-backup eidolon-memory-restore-test /usr/local/sbin/
sudo install -m 0755 eidolon-memory-backup-check.py /opt/eidolon-darme/
sudo install -m 0644 systemd/* /etc/systemd/system/
sudo systemctl daemon-reload
sudo /usr/local/sbin/eidolon-memory-backup --dry-run    # aucun instantané, aucun envoi
```

## Plan de test (toytoy sur place, ce week-end)

1. `--dry-run` : dépôt joignable, disque trouvé, aucun effet sur la VM.
2. **Première sauvegarde manuelle** : `systemctl start eidolon-memory-backup`.
   Ensuite, contrôle de l'état : `virsh domblklist Memory-engine` pointe sur
   l'image d'origine, aucun `.backup-overlay-*` ne reste, et le Memory Engine
   répond toujours (tableau de bord, rappel). Le premier envoi complet de
   ~9,5 Gio prend quelques minutes sur le lien du Pi.
3. **Test de restauration** : `systemctl start eidolon-memory-restore-test`,
   qui doit produire `last-restore-test.json` avec le résultat `ok`.
4. **Démarrage réel de la copie** (manuel, recommandé une fois) : définir une
   VM jetable à partir de l'image restaurée, **sans interface réseau**,
   vérifier qu'elle démarre et que `memory/` est lisible, puis la supprimer.
   Ne jamais lui donner l'adresse 192.168.122.70.
5. Activation des timers :
   `systemctl enable --now eidolon-memory-backup.timer eidolon-memory-restore-test.timer eidolon-memory-backup-check.timer`,
   puis la rotation sur le Pi.

Retour arrière : `systemctl disable --now` des trois timers. Aucun autre état
n'est modifié sur la VM. Le dépôt sur le Pi peut être conservé ou supprimé.

## Restauration réelle (en cas de perte)

1. Arrêter la VM si elle tourne encore : `virsh shutdown Memory-engine`.
2. `borg list` pour choisir l'archive, puis `borg extract ::Memory-engine-<date>`
   dans un dossier vide.
3. Vérifier : SHA-256 identique au `manifest.json` de l'archive, et
   `qemu-img check`.
4. Mettre de côté l'image actuelle **sans la supprimer**, puis copier l'image
   restaurée à `/srv/eidolon/data/vm-images/roles/Memory-engine.qcow2` (même
   propriétaire `libvirt-qemu`, mode 0600).
5. Si le domaine a disparu : `virsh define` avec le XML de l'archive.
6. `virsh start Memory-engine`, puis contrôle du tunnel et du rappel.

## Limites connues

- Le X399 est souvent éteint : la sauvegarde a lieu à la première occasion
  (timer `Persistent`), au plus une fois par jour.
- Une seule copie hors du X399, sur le même réseau et le même onduleur. Une
  seconde copie sur le NAS, voire hors site, est à prévoir.
- Le gel invité suppose un agent QEMU qui répond. S'il ne répond pas, la
  sauvegarde est abandonnée, sauf si `ALLOW_CRASH_CONSISTENT=yes`.
- La cohérence applicative du Memory Engine (journal, index) n'est pas
  vérifiée par cette sauvegarde. Elle relève des outils de maintenance du
  dépôt, une fois la passerelle VM rétablie.
