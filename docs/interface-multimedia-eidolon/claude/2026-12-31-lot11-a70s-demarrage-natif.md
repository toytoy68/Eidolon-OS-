# Lot 11 — Archos A70S : voie de démarrage natif (étude, Claude, 31/12/2026)

Étude **sans aucune écriture sur la tablette**. Rien ne sera installé ni flashé sans un
« oui » explicite de toytoy au moment même (R11).

## 1. Voie retenue : la « Special Developer Edition » (SDE) d'Archos

Sources publiques recoupées (wiki Qt « Archos gen8 », notice SDE reprise par TechSpot,
CNX Software 2010–2012, XDA) :

- La SDE est un firmware **officiel** d'Archos (`firmware_archos_android_gen8.aos`, environ
  66 Mo), installé par le menu de récupération d'origine (« Update firmware »).
- **Double démarrage.** L'image Android d'origine reste en place. Au démarrage, un menu
  propose Android, Developer Edition ou Recovery (marche + volume bas).
- **Réversible** par « Developer Edition Menu → Uninstall Developer Edition ». Une
  réinstallation d'Android ne retire pas la SDE.
- **Ce qui ne s'annule pas.** Archos considère l'installation comme une annulation de
  garantie, et l'appareil garde une marque indiquant que la SDE a été installée une fois.
  Pour Gen8, la notice ne mentionne aucune autre perte de fonction ; la perte de lecture
  DRM est documentée pour d'autres générations (Gen6, Gen9).
- **Notre image.** Le menu SDE « Flash kernel and initramfs » attend exactement deux
  fichiers, `zImage` et `initramfs.cpio.gz`, copiés sur la clé USB que la tablette expose
  au PC. C'est la forme de notre image RAM (archive cpio gzip). Pas de rootfs :
  l'initramfs Eidolon est autonome.

## 2. Noyau : trois options

| Option | Source | Pour | Contre |
|---|---|---|---|
| **A (recommandée)** — noyau de la SDE elle-même | dans le `.aos` signé Archos | même pilote omapfb et même tactile que l'Angstrom de la SDE ; aucun portage | extraction du conteneur `.aos` à faire en lecture seule ; configuration exacte inconnue (devtmpfs absent : traité, voir §3) |
| B — noyau GPL Archos 2.6.29 | `gen8-gpl-froyo.tgz` (archos.com, disponibilité actuelle inconnue) | reconstructible, configuration maîtrisée | un développeur XDA signale que `board-archos-a70s` était presque vide dans les sources (écran inachevé) : risque de portage élevé |
| C — noyau communautaire 3.2.1 | `calcprogrammer1/archos-gen8-kernel-3.2.1` (GitHub, 2012) | plus récent, devtmpfs | non maintenu, prise en charge de l'A70S non prouvée |

Le dépôt KDAB `OpenEmbedded-Archos` cité par le wiki Qt n'est plus accessible depuis
cette session.

## 3. Préparé dans ce lot (banc uniquement)

- **Repli /dev pour les noyaux < 2.6.32** (`sat_init.c`, `dev_populate`). devtmpfs n'existe
  qu'à partir de 2.6.32. Sans lui, sat-init monte un tmpfs (ou un ramfs) sur `/dev`, puis
  recrée des nœuds **caractère seulement** à partir de `/sys/class/{graphics,input,mem,tty}`.
  - Noms filtrés : `fbN` (aussi sous `graphics/fbN`), `input/eventN`, `null`, `zero`,
    `urandom`, `random`, `console`, `tty0`…`tty9`, `ttySN`, `ttyGSN`.
  - Ni `kmem`, ni `mem`, ni `ptmx`, ni nœud bloc (R10).
  - Testé dans `test_touch` : 6 nœuds attendus, 7 refusés.
- Le profil `armv7-d16-compat`, le HAL tactile « Win7 » (deux captures réelles rejouées)
  et la qualification de l'interface sur la géométrie A70S sont faits (lots 10 et 11).

## 4. Critères stop/go proposés (à valider par toytoy)

1. **Constat sans risque, par toytoy.** Tablette éteinte, démarrer en maintenant volume bas.
   Si un menu « Android / Developer Edition / Recovery » apparaît, la SDE est déjà
   installée. Sinon, le menu de récupération s'affiche ; on n'y valide **rien** et on le
   quitte. On note les entrées visibles, puis on redémarre Android.
2. **Obtention de la SDE**, uniquement si toytoy le décide.
   - De préférence l'adresse Archos d'origine.
   - À défaut, un miroir, mais seulement avec : empreinte identique entre deux miroirs
     indépendants, **plus** la vérification de signature faite par le recovery Archos
     lui-même (un `.aos` non signé par Archos est refusé par l'appareil).
   - Toujours sans exception à la règle « pas de firmware de miroir non vérifié » sans
     accord explicite.
3. **Installation de la SDE** : accord distinct de toytoy, batterie au-dessus de 50 %, sur
   secteur. Stop si le recovery affiche une erreur de signature.
4. **Premier démarrage Eidolon** : noyau A + notre `initramfs.cpio.gz` compat, par « Flash
   kernel and initramfs ». Encore un accord distinct.
   - **Go** si la mire ou l'interface s'affiche et que le tactile répond.
   - **Stop et retour Android** par le menu de démarrage dans tous les autres cas.
     Android n'est pas touché.
5. **Retour arrière documenté** : menu de démarrage → Android ; à terme « Uninstall
   Developer Edition ».

## 5. Questions ouvertes

- Taille maximale acceptée pour l'initramfs par le recovery SDE (le nôtre fait environ
  158 Ko).
- Ligne de commande du noyau SDE (console `ttyS2` selon le wiki Ubuntu : le journal ira
  sur le port série, pas à l'écran).
- Le noyau SDE monte-t-il tmpfs (`CONFIG_TMPFS`) ? Le repli ramfs couvre le cas contraire.

## 6. Mise à jour du 31/12 après-midi

- **Constat de toytoy** : menu de récupération d'origine, la SDE n'est **pas** installée.
- **Fichier SDE** : deux copies trouvées (MediaFire et Softpedia), identiques à l'octet
  près. 68 973 736 o, SHA-256 `32627508…0cedb`. Je l'ai relu en lecture seule depuis le
  PC de toytoy. Structure : `AOS2`, puis un bloc `SIG1` de 128 octets (signature RSA-1024
  d'Archos), puis un bloc `CIPH` et une charge **chiffrée** (entropie 8,0 bits par octet).
  Le contenu ne peut pas être inspecté, et je n'essaie pas de le déchiffrer. Seul le
  recovery de la tablette vérifie la signature.
- **Option A abandonnée.** Le noyau de la SDE est inaccessible (chiffré), et la SDE
  demande de flasher un couple noyau + initramfs.
- **Option B réalisée.** Les sources GPL officielles sont sur GitHub
  (`archos-sa/archos-gpl-gen8-kernel`), avec une carte A70S complète (1 478 lignes) et le
  `linux.config` d'Archos. Le `zImage` se construit et il est reproductible
  (`kernel-a70s/`, `6b3e0702…eeb9`, 2 383 488 o). Voir son README.
- **sat-init** attend désormais jusqu'à 10 s l'écran tactile USB, en recréant les nœuds
  si `/dev` est le repli. Initramfs compat : 169 880 o, `d52617ac…8ea3`, reproductible.
- **Couple prêt pour le premier essai (non transmis, aucun flash) :** `zImage-a70s` et
  `initramfs-armv7-d16-compat.cpio.gz`, à renommer `zImage` et `initramfs.cpio.gz` pour
  le menu SDE. Il reste soumis aux étapes 3 et 4 du §4.
