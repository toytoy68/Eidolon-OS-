# Eidolon Panel OS — écran et préférences par pièce (GPT, 26/12/2026)

Lot incrémental sur la PR #11, pas une fusion ni un déploiement. La HAL DRM
de Claude et les noyaux de diagnostic restent indépendants. Aucun périphérique
réel, Pi de production, stockage de tablette ou firmware n'a été modifié.

## Interface

Accueil → Personnaliser → Écran et veille. Les quatre profils indépendants
sont Salon, Cuisine, Chambre, Bureau. Une pièce sélectionnée devient la
pièce courante de la tablette. Les valeurs sont prévisualisées et appliquées
par la politique d'écran dès le prochain cycle actif de la HAL.

| Pièce | Actif | Atténué | Atténuation | Veille écran |
|---|---:|---:|---:|---:|
| Salon | 70 % | 25 % | 2 min | 10 min |
| Cuisine | 75 % | 30 % | 2 min | 10 min |
| Chambre | 30 % | 8 % | 45 s | 2 min |
| Bureau | 65 % | 20 % | 3 min | 15 min |

Les boutons +/− avancent par 5 points et bornent les niveaux à 1..100 %,
avec atténuation ≤ actif (réduction du plafond si nécessaire). Choix de
durées : 15, 30, 45 s ; 1, 2, 3, 5, 10, 15, 30 min ; 1, 2, 24 h ;
Jamais. Les couples invalides (deux délais non nuls avec veille ≤
atténuation) sont sautés. Toujours allumé met les deux délais à zéro.
Pas d'extinction matérielle par une valeur de luminosité 0 : seul l'état
de veille gère cela. Il s'agit de veille **écran**, pas de suspend CPU.

Enregistrer et Terminer demandent une sauvegarde ; une sortie vers une
autre page également si les préférences ont changé. Retour revient à
Personnaliser sans déclencher d'écriture. Pas d'enregistrement à chaque
pression. Les utilisateurs voient RAM seulement / modifications en
attente / enregistré / sauvegarde non confirmée. L'interface reste utilisable
sans stockage. Pas de changement du protocole EDL1.

## Source de vérité et stockage

`PanelState.screen[ROOM_COUNT]` est l'unique source côté UI, l'ancienne
copie `PanelPower.rooms` disparaît. `panel_power_init` conserve les
préférences déjà chargées. Le toucher réveille d'abord l'écran, sans
actionner le contrôle situé sous le doigt ; le réseau ne réveille pas.
Le carlin est masqué dans la nouvelle page, comme dans la personnalisation.

`prefs/panel_prefs.c` encode uniquement : pièce active, masque de quatre
widgets maximum par pièce, carlin, quatre profils luminosité/délais.
Format EPPF v1 de 64 octets, little-endian, CRC32, version/longueur/valeurs
réservées strictes. CRC32 détecte la corruption, ce n'est pas une signature.
Aucun texte de chat, jeton, horloge, état réseau, image, identifiant matériel,
ou état de capture ne peut être encodé.

`prefs/panel_prefs_linux.c` est optionnel. Pas de chemin par défaut, pas
de mkdir automatique : l'intégrateur fournit un répertoire absolu explicite
privé (0700, propriétaire UID effectif, pas de symlink terminal), sur un
volume de données autorisé. Verrou consultatif exclusif au répertoire ;
seul écrivain et parents de confiance requis. Le fichier est régulier privé
0600, sans lien multiple, strictement de 64 octets. Ouvrir ne crée aucun
fichier ; une erreur ou version inconnue laisse les valeurs RAM et ne répare
jamais automatiquement le fichier.

La sauvegarde est différée tant qu'un contact est posé, le PTT engagé ou
une requête chat en cours. Un record inchangé ne réécrit rien. Écriture
d'un temporaire exclusif, fsync, contrôle de l'ancienne version, rename
atomique, fsync du répertoire. En cas d'échec avant rename l'ancien record
est conservé (sous les hypothèses du FS et du seul écrivain). En cas de
doute sur la durabilité après rename, état d'erreur, pas de nouvelle écriture
dans cette session. Une coupure réelle n'a pas été simulée ; la protection
dépend du support/FS et du respect de fsync. Un reste de temporaire privé
peut être supprimé lors d'une nouvelle sauvegarde ; un lien/dossier est refusé.

## Intégration future

Avant input/réseau : panel_init → panel_prefs_store_open si mode persistant
autorisé → panel_power_init. Après événement local complet : service de
sauvegarde, avec statut retourné à l'UI. Le service livré est synchrone et
testé sur hôte : **ne jamais mettre fsync dans la boucle d'affichage réelle** ;
séparer le travail disque et passer un snapshot immuable et un acquittement
au thread UI lors de l'intégration. Aucun accès concurrent à PanelState.
La première image RAM doit exclure entièrement le backend fichier, et
afficher « En mémoire seulement ». Pas d'écriture sur Android, RECOVERY,
ou eMMC d'une tablette tant que son volume de données n'a pas été défini
et autorisé. Pas de changement à la branche de Claude.

## Vérification

Sur PC, compilations C99 strictes : make prefs-test (207 vérifications),
power-test (1743), kms-test (1340), kms-lab (compilation uniquement),
make test (UI, EDL1, 74 tests Python). Tests de roundtrip, invalidation de
chaque octet, CRC recalculé avec données invalides, deux résolutions,
sélection des pièces et des contrôles, restauration, absence de réécriture,
tmp interrompu, fichier/lien/FIFO/droits/versions invalides, verrou,
changement externe, sauvegarde différée. Pas de qualification ARM ni
de vraie tablette dans ce lot ; demander à Claude la requalification et
la revue du contrat d'interface.
