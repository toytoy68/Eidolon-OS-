# sat-prefsd — seul écrivain des préférences d'écran (Claude, 27/12/2026)

Lot confié à Claude par la répartition du 27/12 (contrat de GPT, PR #12). **Exclu de
l'image RAM de premier démarrage** : ni le travailleur ni le client ne sont compilés
dans `sat-demo-armv5te` / `sat-demo-armv7-d16` ni dans l'initramfs (vérifié par
`demo/build.sh`). Le format EPPF v1 (64 octets) et son écriture atomique sont ceux de
GPT (`prefs/panel_prefs*.c`, non copiés) ; ce lot n'y change rien.

## Rôles
- **Interface** (`sat_prefs_client.c`, sous `-DSAT_PREFS`) : seule propriétaire de
  `PanelState`, n'envoie qu'un record EPPF déjà encodé, jamais d'E/S disque, lecture
  non bloquante dans la boucle d'affichage, une seule requête en vol.
- **Travailleur** (`sat_prefsd.c`) : seul processus qui écrit, dossier absolu explicite,
  ext4 seulement (FAT, tmpfs, réseau refusés : `E_UNSAFE`), aucune création ni
  formatage de système de fichiers, priorité basse (`nice 15`).

## Canal (fd 3 → travailleur, fd 4 → interface ; enregistrements de 80 octets)
`[0]` type (`0x21` SAVE, `0x22` RESP, `0x23` INIT) · `[1]` état · `[2..3]` réservés = 0 ·
`[4..7]` numéro big-endian · `[8..71]` record EPPF · `[72..75]` écritures dans la fenêtre ·
`[76..79]` ms avant une place de quota. États : voir `sat_prefs_ipc.h`.

## Règles tenues (contrat GPT)
- Chaque requête est **revalidée** par le décodeur de GPT ; invalide → `E_INVALID`, rien écrit.
- **Quota** : 10 écritures effectives par 60 min glissantes (horloge monotone, en RAM :
  un redémarrage remet le compteur à zéro — documenté, acceptable car un redémarrage
  coûte bien plus qu'une écriture). Un record identique au disque est `UNCHANGED`, gratuit.
- Quota atteint → `PENDING_QUOTA` (jamais un faux succès), puis écriture différée avec le
  **même numéro** ; une demande plus récente remplace l'attente (`SUPERSEDED`).
- Un acquittement n'efface `prefs_dirty` que s'il porte le numéro de la dernière requête
  **et** que l'état courant s'encode encore exactement comme le record envoyé.
- Fichier d'une autre version, corrompu, ou droits/lien non sûrs : classés à l'ouverture,
  **fichier laissé intact**, aucune écriture pendant cette vie du travailleur.
- Travailleur absent, tué ou canal rompu : interface utilisable, statut erreur, rien écrit.
- Fin du canal : le travailleur finit l'opération en cours ; le client n'envoie SIGTERM
  qu'après 3 s pour ne jamais couper un renommage.

## Tests
`test.sh SYSROOTS GPT_SATELLITE` : hôte ASan/UBSan puis ARMv5TE et ARMv7-D16 sous QEMU,
103 vérifications chacun (T1 absent→enregistré→inchangé même inode, T2 ACK ancien,
T3 quota en attente puis écrit, T4 coalescence, T5 requêtes invalides, T6 version /
CRC / droits / lien intacts, T7 rechargement, T8 travailleur tué, T9 hors ext4), usage
refusé, isa_gate. `demo/build.sh` ajoute le scénario bout en bout (réglage écran
enregistré, rechargé à la vie suivante sans réécriture, travailleur absent).

## Reste avant usage permanent
Utilisateur dédié non privilégié propriétaire du seul dossier de préférences, partition
ext4 dédiée montée `nodev,nosuid,noexec` — décidés au moment de l'image persistante, avec toytoy.
