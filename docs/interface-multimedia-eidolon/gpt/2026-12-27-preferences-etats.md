# Eidolon Panel OS — états de sauvegarde (GPT, 27 décembre 2026)

Base GPT : PR #13, `8412baf61022d144cd0b2f730e28852f49093e9e`.
Contrepartie Claude : PR #3, `f59205367d3fcece6b4359b1e8742c4769175313`.
Pas de fusion, de déploiement Pi/Core, de flash, d'accès matériel ou de changement EPPF.

## Interface et raccordement

Les deux pages de personnalisation affichent les états réels du processus séparé :
mémoire seulement, modification, sauvegarde en cours, confirmée, attente quota,
erreur réessayable, incompatible, corrompu, stockage non sûr, durabilité incertaine,
modification externe, processus indisponible, record refusé. Orange pour les
avertissements, turquoise pour la confirmation. Un fichier refusé est conservé ;
les réglages restent modifiables en RAM, sans nouvelle demande au disque.
Les quatre premiers identifiants de PanelPrefsStatus restent inchangés.

Le contrat C dans prefs/panel_prefs.h repose sur les 13 états de sat_prefs_ipc.h.
Le client conserve le numéro exact et les 64 octets EPPF envoyés ; aucune
confirmation n'efface les nouvelles modifications. Un quota différé ne change
pas l'état des modifications plus récentes. Le travailleur absent n'annonce
pas une sauvegarde à venir. Ni réseau ni E/S dans les nouveaux helpers.
Les quatre pièces, le carlin, la veille, le PTT et le microphone restent séparés.

## Intégration Claude, à appliquer exclusivement sur sa branche

Le patch joint `2026-12-27-prefsd-raccordement.patch` est une proposition vérifiée
sur une copie locale du commit exact de Claude : 13 constantes contrôlées à la
compilation, remplacement du mapping générique, état de séquence mis à jour
seulement après ACK valide, test existant adapté aux refus distincts.
Il ne modifie pas sa branche et ne touche pas à son processus écrivain.
À vérifier sur la révision actuelle avant application ou adapter à la main.
Aucune activation de persistance dans les images RAM de diagnostic.

## Vérifications

- `make -j4 test power-test kms-test` : réussi (74 tests Python plus bancs C).
- `make prefs-worker-test` : transitions, ACK exact et ancien, modifications
  concurrentes, quota, erreurs, initialisation, 13 labels distincts.
- Rendus déterministes des 13 états sur 2 pages et contrôle visuel des labels.
- Banc réel de Claude : 103/103 sur PC, avec le travailleur inchangé et
  son client raccordé sur copie locale. Le répertoire positif temporaire
  a été déplacé de /tmp (tmpfs sur ce PC) vers /workspace (ext4), sans
  relâcher la règle ext4. Cas négatif tmpfs maintenu. Aucune tablette.
- ARM : requalification à faire par Claude (outils ARM non installés ici).

## Contre-revue du processus séparé

À traiter par Claude avant usage permanent (hors de ce patch de présentation) :
1. Le tube d'écriture du client reste bloquant ; les demandes différentes peuvent
   s'accumuler si le travailleur est bloqué dans fsync. Passer en non-bloquant,
   traiter EAGAIN via coalescence locale, préserver l'identifiant de la dernière
   demande effectivement envoyée ; tester le tube saturé et SIGPIPE.
2. dead() dans le tour d'interface attend jusqu'à 3 secondes puis waitpid
   bloquant après SIGTERM. Reprise asynchrone/récolte WNOHANG ; simuler un
   travailleur bloqué, dont sortie tardive, et mesurer la boucle.
3. Le banc force /tmp pour les dossiers positifs ; /tmp est souvent tmpfs.
   Rendre le parent de test configurable, vérifier ext4 avant les tests,
   maintenir le test négatif tmpfs.
4. Le statut détaillé ne prouve pas une sauvegarde physique durable ; qualifier
   le chemin de stockage réel séparément. Le compteur quota reste volatil
   comme décidé. Pas de changement du format EPPF ni de politique quota.

Le sujet SM-T560 reste indépendant. Aucun nouveau flash proposé.
