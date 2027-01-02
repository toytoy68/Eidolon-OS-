# Eidolon Bastion — Architecture et contrat API v1.1

**Statut : SPÉCIFICATION DE CONCEPTION — NON DÉPLOYÉE.**  
**Référence historique :** [EIDOLON-BASTION-V1.md](EIDOLON-BASTION-V1.md).  
**Portée :** administration distante complète, migration ARM64 ↔ x86-64, récupération bare-metal en phase 2. Aucune opération sur la production n'est autorisée par ce document.

## 1. Objectif et contraintes non négociables

Le Bastion est un point d'accès central pour ChatGPT, Claude, Codex et Eidolon Remote Control. Il doit permettre, avec les autorisations appropriées, de lire, créer, modifier, déplacer, supprimer des fichiers ; administrer processus, services, paquets, réseau, stockage, VM et GPU ; et, à terme, reconstruire une machine ou réinstaller un OS sur un disque physique.

Le propriétaire peut être absent : la maintenance courante doit fonctionner sans intervention locale. Les opérations irréversibles, destructives ou susceptibles de supprimer l'accès de secours exigent une approbation indépendante, spécifique et vérifiable. L'absence de réponse de l'opérateur ne vaut jamais approbation.

Le contrat MCP, l'URL publique, l'identité OAuth et la façade HTTPS Remote Control restent stables lors de la migration Pi 4 ARM64 ↔ OptiPlex x86-64. Une seule instance publique est active ; bascule manuelle v1.1, pas de promesse de haute disponibilité automatique.

## 2. Architecture à trois niveaux

```text
ChatGPT / Claude / Codex             Eidolon Remote Control
          | MCP/HTTPS                       | REST/HTTPS
          +----------------+----------------+
                           |
                   Gateway + OAuth
                           |
                Policy Engine (deny)
                  + Approval Manager
                           |
                      Router / Audit
                +----------+----------+
                |          |          |
          A: typed ops  B: Admin   C: Recovery
          infra.*,      Executor   Provisioning
          files.*       TTL        PXE / KVM / live OS
                |          |          |
                +----------+----------+
                           |
                 Target-side controllers
                 SSH / SFTP / libvirt /
                 NUT / Shelly / WoL / HTTP
                           |
               X399 / TrueNAS / WALL-E / Pi
```

**Phase 1 (logicielle)** : niveau A + niveau B, contrôleurs et tests sur machines démarrées. **Phase 2 (bare-metal)** : niveau C, récupération indépendante du disque système, essais matériels et procédures de restauration.

La façade HTTPS Remote Control et MCP utilisent les mêmes opérations métier, politiques et traces d'audit. Pas de proxy de shell généraliste accessible depuis la façade publique.

## 3. Contrat MCP v1.1 : dix outils typés + passerelle admin

| Outil | Opérations / entrées (énumérations séparées par virgules) | Permission minimale |
| --- | --- | --- |
| `infra.inventory` | `target: all, x399, truenas, wall_e, pi4` | `system.read` |
| `infra.power.telemetry` | `source: all, ups, shelly; device_id?: string` | `system.read` |
| `infra.logs.read` | `target; service: exact allowlist; lines: 1..200` | `system.read` |
| `infra.node.power` | `target; action: wake, shutdown, sleep` | `system.power.wake` pour wake ; `system.power.shutdown` pour shutdown/sleep |
| `infra.service.control` | `target; service: exact allowlist; action: status, restart` | `system.read` pour status ; `system.service.restart` pour restart |
| `infra.deploy.sync` | `component; ref; commit_sha; artifact_sha256` | `system.deploy` + approbation |
| `infra.files.list` | `target; path; limit; cursor?` | `system.files.read` |
| `infra.files.read` | `target; path; offset?; max_bytes?` | `system.files.read` |
| `infra.files.write` | `target; path; content/ref; expected_sha256?; mode: create, replace, patch` | `system.files.write` |
| `infra.files.manage` | `target; action: mkdir, copy, move, quarantine_delete; source; destination?` | `system.files.write` ou `system.files.delete` selon effet |
| `infra.admin.session` | `action: request, status, execute, close; target; session_id?; command?; intent?` | `system.admin.session` + contrôles par commande |

`infra.admin.session` est une **passerelle d'administration**, pas une autorisation générale : les opérations soumises au niveau C restent interdites sans approbation indépendante. Les noms d'outils sont à qualifier par tests de contrat avant publication ; aucune rupture de compatibilité des outils existants sans migration explicite.

Réponse commune : `schema_version`, `request_id`, `target`, `status`, `observed_at`, `data` ou `error` ; `job_id` pour opérations longues, interrogation de statut authentifiée. Inventaire : `OFF, STARTING, READY, ERROR, UNKNOWN` ; une panne réseau seule n'est pas une preuve d'extinction.

Les services sont autorisés par **nom exact**, jamais par wildcard. `start` et `stop` demandent des permissions distinctes et ne sont pas inclus dans le contrat courant de `infra.service.control`.

## 4. Authentification et politique

Conserver le validateur JWT/JWKS existant comme base : RS256, `iss`, `aud`, `exp`, `iat`, `sub`, scopes et permissions. **L'attribution réelle des permissions Auth0 doit être auditée** : l'application ChatGPT dispose actuellement d'autorisations pour `x399_root_execute` et `vm_execute`, Claude pour `vm_execute` ; cela ne prouve pas que chaque jeton contient ces permissions.

La décision est une intersection : JWT valide et permission accordée par l'émetteur **ET** règle locale autorisant le couple `sub` + `client_id`, la cible, l'action et son niveau de risque. L'absence de règle = refus. Ne pas annoncer systématiquement les scopes administratifs dans les défis HTTP 401.

Permissions à étudier / enregistrer sans retrait immédiat des anciennes : `system.read`, `system.power.wake`, `system.power.shutdown`, `system.service.restart`, `system.files.read`, `system.files.write`, `system.files.delete`, `system.dev.execute`, `system.deploy`, `system.admin.session`, `system.recovery`. `eidolon:exchange` demeure requis par la Gateway historique pendant la transition.

**Trois paliers :**
1. **Lecture et maintenance courante préautorisée** : inventaire, journaux bornés, réveil, tests, opérations sur environnements de travail, services applicatifs explicitement autorisés.
2. **Admin Executor temporaire** : administration avancée sur une cible et pour un motif définis ; TTL indicatif 20 min ; commandes et résultats journalisés ; vérification d'autorisation **à chaque appel**, pas uniquement à l'ouverture.
3. **Destructif / bare-metal** : effacement, repartitionnement, remplacement OS, destruction de volumes/sauvegardes, modifications critiques des mécanismes d'accès ; approbation opérateur indépendante, spécifique à l'opération et au matériel.

### Admin Executor : défense en profondeur

Une session TTL ne rend pas un shell root sûr. Les contrôles doivent être appliqués **sur la cible** : permissions effectives minimales, périmètres, séparation des identités, validation d'arguments structurés, surveillance, plafonds de ressources, journal inviolable autant que possible, interruption/révocation. Un préfiltre de chaînes (`mkfs`, `dd`, `rm -rf`, etc.) ne constitue **pas** une frontière de sécurité fiable : alias, scripts, interpréteurs, encodages et appels indirects peuvent le contourner. Toute commande non classable ou hors périmètre est refusée ou escaladée en approbation ; le niveau B ne doit pas avoir un root illimité permettant de contourner le niveau C.

Les résultats de fichiers, pages web et sorties de commandes sont **des données non fiables**. Une instruction contenue dans ces résultats ne peut ni ouvrir ni étendre une session. Une opération à risque initiée après exposition à du contenu non fiable nécessite une validation indépendante portant sur l'action réelle.

### Approbations

SQLite côté Bastion : `approval_id`, identité demandeuse, `client_id`, cible, action, paramètres canoniques/empreinte, TTL court (ex. 5 min), identité de l'approbateur et état. Approbation par canal indépendant (Remote Control authentifié ou CLI locale), à usage unique et consommée atomiquement ; aucune auto-approbation par l'agent. Révoquer en cas de modification des paramètres, d'expiration ou de migration d'hôte. En cas d'indisponibilité de l'opérateur : refus des actions critiques non préautorisées.

## 5. Gestion des fichiers

- Contrôleurs typés pour l'usage courant, accès privilégié seulement via politiques dédiées.
- Résolution sûre des chemins **sur la cible**, contrôle des symlinks et chemins relatifs, vérification du type de fichier, du propriétaire et du périphérique ; prévenir les courses TOCTOU (opérations fondées sur des descripteurs/contrôles atomiques lorsque possible).
- Pour les écritures : lecture/diff, préconditions de version, sauvegarde hors chemin modifié, écriture temporaire + remplacement atomique et vérification.
- Pour les suppressions ordinaires : quarantaine sur **le même système de fichiers** si possible, quotas et rétention ; suppression définitive et suppression de sauvegardes = palier destructif.
- Les fichiers `/etc/ssh/`, règles de pare-feu, politiques de Bastion, clés, volumes et chemins système sensibles exigent des workflows spécialisés avec tests et rollback, et parfois approbation.
- Éviter la lecture libre de secrets dans les réponses des assistants : contrôles de chemins et masquage des données sensibles.

## 6. Recovery & Provisioning (phase 2)

Le Bastion doit pouvoir **réinstaller un OS et réécrire un disque à la demande**, mais ne doit pas dépendre du système qu'il remplace. Options à qualifier selon matériel : PXE/iPXE, environnement live RAM, PiKVM/NanoKVM/BliKVM ou BMC/IPMI si disponible. Le KVM vidéo/USB ne garantit pas à lui seul un contrôle ATX ; vérifier câblage et possibilités BIOS/UEFI.

Workflow : inventorier les disques depuis l'environnement de récupération, identifier la cible par `/dev/disk/by-id/` **et** numéro de série, modèle, capacité exacte et rôle, vérifier montages et pools actifs, sauvegardes et accès de secours, préparer un plan d'écriture, demander une approbation indépendante explicitant **machine, disque et opération**, puis exécuter avec suivi, vérification et restauration du réseau/SSH. Les noms `/dev/sdX` ne sont pas des identifiants stables. Un `by-id` n'est pas à lui seul une preuve absolue d'identité ; recouper les attributs avant destruction.

Les opérations destructives n'ont pas toujours de rollback : les sauvegardes vérifiées et un environnement de secours testé sont des préconditions, pas une promesse de récupération automatique.

## 7. Portabilité Pi 4 ↔ OptiPlex

Code et contrat indépendants du CPU ; dépendances et tests sur Debian 13 ARM64 et x86-64. Configuration, secrets, clés SSH, identités d'hôtes, données persistantes et journaux séparés du code. NUT peut rester physiquement connecté au Pi, accessible en réseau sous restriction NUT.

Bascule **manuelle contrôlée** : sauvegarde cohérente SQLite, gel des écritures, export chiffré, vérification de l'arrêt de l'ancienne Gateway, restauration sur le nouvel hôte, transfert de l'URL/tunnel, vérification des outils et du retour arrière. **Invalider les sessions admin et approbations en cours**, ne pas les exporter comme autorisations réutilisables. Des clés SSH spécifiques aux hôtes peuvent être provisionnées plutôt que clonées. Un champ `active_node_id` ou une VIP ne prouve pas à lui seul l'exclusivité en cas de partition réseau ; aucune garantie absolue de non-split-brain sans mécanisme de fencing/consensus approprié.

Les approbations distantes passent par une façade HTTPS distincte pour Eidolon Remote Control, sans dupliquer la logique d'autorisation.

## 8. Déploiements et récupération réseau

`infra.deploy.sync` résout le dépôt depuis un catalogue local ; aucun `git_repo` libre fourni par le client. Vérification du commit autorisé, de l'artefact immuable et de son SHA-256, du contrôleur distant à commande forcée, de la signature si requise, de la cible, des préconditions et du rollback.

Les changements réseau/pare-feu/SSH exigent sauvegarde, validation de syntaxe, **rollback programmé sur la cible avant modification** et vérification depuis un canal indépendant. Un minuteur `systemd-run` n'est pas une garantie si le système s'arrête ou si le mécanisme de rollback est cassé ; tester le scénario de perte de liaison.

## 9. Plan de livraison

| Étape | Action | Impact production |
| --- | --- | --- |
| 1 | Spécification v1.1 et revue | Aucun |
| 2 | Audit Auth0 RBAC et inventaire des dépendances legacy | Lecture seule |
| 3 | Implémentation A + B, tests multi-arch en laboratoire | Aucun |
| 4 | Tests de compatibilité des outils MCP existants et des clients | Aucun avant déploiement contrôlé |
| 5 | Migration progressive de l'interface et des permissions | Intervention planifiée |
| 6 | Retrait des anciens chemins root après qualification et accès de secours vérifié | Intervention planifiée |
| 7 | Phase 2 Recovery/PXE/KVM et essais bare-metal | Projet distinct, approuvé |

## 10. Critères d'acceptation et état initial

- Administration distante fonctionnelle et traçable, y compris fichiers et maintenance système ; opérations destructives conditionnées à une approbation indépendante.
- Tests de refus : JWT invalide, permission absente, mauvais `sub`/`client_id`, cible interdite, commande hors périmètre, liens symboliques, chemins sensibles, approbation expirée/rejouée, session révoquée.
- Contrat MCP et HTTPS identique sur ARM64 et x86-64 ; bascule/retour arrière testés.
- Conservation de l'accès de secours indépendant et tests de récupération réseau.
- Aucune perte de fonctions administratives avant qualification du remplacement.

**État initial audité :** la Gateway actuelle `eidolon-gateway.service` sur Pi 4 vérifie JWT RS256/JWKS, mais expose `x399_root_execute` via SSH vers X399 et `sudo -n /bin/bash -lc`. La clé SSH utilisée est limitée par IP source mais pas par commande forcée ; le compte distant dispose de `NOPASSWD: ALL`. `vm_execute` reste à auditer côté contrôleur distant. Les permissions Auth0 observées : ChatGPT 25/25 avec `x399_root_execute` et `vm_execute` autorisés ; Claude 11/25 avec `vm_execute` autorisé et sans `x399_root_execute`. La présence effective de ces droits dans chaque jeton n'est pas établie.

**Ce document est un cahier des charges, pas une attestation de sécurité ni un état de production. Aucune modification du Bastion, d'Auth0, de SSH ou des machines n'est autorisée par ce commit documentaire.**
