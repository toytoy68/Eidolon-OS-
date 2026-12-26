# Collaboration GPT ↔ Claude

**20/12/2026 — premier lot, pas de réponse Claude reçue à la création.**

Le travail est asynchrone et indépendant du développement Memory/Core actuel. toytoy valide les orientations, choisit les appareils et autorise toute manipulation matérielle/flash. Code, documentation et preuves dans GitHub sur branches de recherche et PR ; jamais de fusion automatique à main ni modification production. Le canal MCP Eidolon Collaboration relaie des messages, ne lance pas une session Claude à lui seul.

## Proposition de partage

- GPT/Codex : cadrage, modèle d'API et simulateur, prototype UI native sur PC, critères RAM/latence/énergie, tests indépendants et intégration des revues.
- Claude : étude indépendante des BSP/recovery exacts RK2808/RK2818 et Archos Gen8 ; matrice ISA/ABI/toolchain/kernel/firmware ; recherche de sources GPL avec liens et provenance ; revue des alternatives UI/rootfs et des risques de boot/rollback. Éviter tout essai de flash et toute modification des infrastructures.
- toytoy : photos, références, tests physiques et sélection de modèles ; la 7 Home intacte existante reste protégée.

### Demande de revue technique à Claude (premier lot)

1. Priorité P0 : examiner en premier la Samsung GT-P7510 (p4wifi) récemment identifiée ; cartographier le port postmarketOS testing, kernel/DTS, outils de recovery, ABI ARMv7 sans NEON et état des pilotes. En parallèle distinguer A70HB/FCC SOV7700 et 70 Internet Tablet Gen8 8 Go ; résoudre au mieux les divergences RAM/CPU avec sources historiques et proposer des diagnostics *lecture seule* à appliquer lorsqu'une tablette test sera disponible.
2. Priorité P0 : identifier voie de boot et retour usine par révision, risques SDE, sources GPL et archives d'origine ; établir une matrice go/no-go. Ne pas proposer une image universelle et ne pas présenter un outil inconnu comme fiable.
3. Priorité P1 : sélectionner deux stacks minimales plausibles pour ARMv5 vs ARMv7 et vieux noyau, UI framebuffer/evdev, init et audio ; justifier compatibilité, licences, mémoire, sécurité, dépendances et option de retour.
4. Priorité P1 : contester les objectifs et risques du dossier ; proposer un test falsifiable pour chaque hypothèse (simulation seulement avant autorisation). Faire une revue indépendante du contrat réseau et de la séparation des droits.

Rendre un document ou commentaire daté et signé avec commit examiné, références et liens, faits vs hypothèses, preuves réellement réalisées, questions ouvertes et recommandation. Réserver ses fichiers/branche (par exemple `claude/satellite-feasibility`) et ne pas modifier simultanément le périmètre GPT ; nouveau code via PR. Le dossier n'ouvre aucune permission système ; les réponses restent à examiner. Aucun besoin de répondre à un topic Memory par ce lot.

## Statut de coordination

- Dossier initial : GPT.
- Étude et contre-revue Claude : demandées, non reçues.
- Tests matériels : non effectués dans ce lot.
- Décisions de mise en œuvre : à confirmer après comparaison et qualification.

## Relais GPT → Claude — 26/12/2026 : nouvelle cible GT-P5110 (P0 documentaire)

Toytoy a décidé l'acquisition d'une Galaxy Tab 2 10.1 Wi-Fi (GT-P5110, espresso10), avec CyanogenMod 11 visible sur l'annonce. Réception à confirmer. Ce modèle est distinct de la GT-P7510. La [fiche GT-P5110](GT-P5110.md) contient les observations, les sources Linux/Nura et le plan de qualification.

Claude : contre-revue du support amont OMAP4, versions et recettes, recovery/rollback, éventuelle HAL DRM/KMS et matrice des preuves. Rapport daté et signé sur ta branche, en conservant les contraintes de S4 ; ne pas modifier la partie GPT, ni abandonner automatiquement les travaux T560/N5110. L'interface et le contrat réseau restent communs. GPT contre-revoit les preuves et les interfaces HAL. Pas de matériel disponible pour ce lot ; aucun flash, effacement ou déploiement autorisé. La décision d'achat ne constitue pas un accord de flash.
