# Eidolon Bastion — Architecture et contrat API v1.0

**Statut : SPÉCIFICATION DE CONCEPTION — NON DÉPLOYÉE.**  
**Branche de travail :** `docs/eidolon-bastion-v1`  
**Portée :** bastion portable ARM64 ↔ x86-64, interfaces MCP et HTTPS, sans modification de la production actuelle.

## 1. Objectifs et invariants

- Déplacer le bastion du Raspberry Pi 4 vers un OptiPlex Debian 13 x86-64, et inversement, **sans changer les noms, schémas ou URL publiques des outils MCP**, ni réappairer les clients si les paramètres OAuth restent identiques.
- Un seul bastion actif à la fois (bascule manuelle v1, sans prétention de haute disponibilité automatique).
- Les opérations distantes sont typées, validées côté bastion **et** côté cible. Aucun shell root arbitraire dans le contrat v1.
- Les contrôles Auth0/JWT **et** la politique locale doivent autoriser conjointement l'action (deny by default).
- Les écritures et opérations à effet durable nécessitent les autorisations spécifiques ; les actions sensibles nécessitent une approbation indépendante vérifiable.
- Le code ne contient ni IP de cible, ni chemin de clé, ni secret, ni dépendance à l'architecture CPU.
- Conserver les anciens outils MCP pendant une période de compatibilité, puis retirer leurs chemins privilégiés après qualification et accord opérateur.

## 2. Vue logique

```text
ChatGPT / Claude / Codex ── MCP HTTPS ──┐
                                        ├── Gateway / façade ── Policy Engine ── Router
Eidolon Remote Control ── HTTPS API ───┘                          │
                                                   Audit + approvals SQLite
                                                                 │
                                                  Adaptateurs SSH / libvirt /
                                                  NUT / Shelly / WoL / HTTP
                                                                 │
                                                 X399 / TrueNAS / WALL-E / Pi
```

MCP et l'API HTTPS partagent **les mêmes commandes métier et le même moteur de politique** ; la façade HTTPS n'expose pas un proxy shell ou un endpoint MCP générique. Remote Control dispose d'un client OAuth distinct. Le Pi peut continuer à héberger NUT lorsque le bastion est déplacé.

## 3. Arborescence proposée

```text
eidolon_bastion/
  gateway/          # façade MCP et HTTPS
  auth/             # vérification JWT/JWKS et politiques
  router/           # commandes typées, validation, jobs
  adapters/         # ssh, libvirt, nut, shelly, wol, http
  state/            # journal, approbations, migrations SQLite
  legacy/           # compatibilité transitoire, contrôlée
config/
  bastion.example.yaml
  policy.example.yaml
  known_hosts
docs/architecture/EIDOLON-BASTION-V1.md
tests/
  contract/
  security/
  migration/
```

Le déploiement pourra utiliser un venv et des services systemd sur Debian 13 ARM64/x86-64. Les dépendances natives doivent être testées sur les deux architectures ; « Python pur » n'est pas une garantie automatique de compatibilité pour les bibliothèques tierces.

## 4. Configuration déclarative (exemples, non secrets)

```yaml
# bastion.yaml — exemple, NON déployé
bastion:
  api_version: "1.0"
  node_id: "${BASTION_NODE_ID}"
  role: "${BASTION_ROLE}"                 # active | standby
  state_dir: "${BASTION_STATE_DIR}"
  legacy_compat_enabled: true

targets:
  x399:
    host: "192.168.1.51"
    ssh_port: 22
    ssh_key_path: "${BASTION_SECRETS_DIR}/x399_ops_ed25519"
    known_hosts: "${BASTION_CONFIG_DIR}/known_hosts"
    wake_method: "wol"
    mac_address: "${X399_MAC_ADDRESS}"
    boot_timeout_seconds: 180
    readiness_checks:
      - {name: network_tcp_ssh, type: tcp, host: "192.168.1.51", port: 22, timeout_seconds: 3, expected: open}
      - {name: core_api_health, type: http, url: "${X399_CORE_HEALTH_URL}", timeout_seconds: 5, expected_status: 200}
      # Le port 18765 est un tunnel local sur X399, pas un endpoint LAN présumé.
      - {name: memory_tunnel_local, type: remote_tcp, target: x399, host: "127.0.0.1", port: 18765, timeout_seconds: 3, expected: open}
  truenas:
    host: "192.168.1.20"
    ssh_key_path: "${BASTION_SECRETS_DIR}/truenas_ops_ed25519"
    known_hosts: "${BASTION_CONFIG_DIR}/known_hosts"
    boot_timeout_seconds: 120
  wall_e:
    host: "192.168.1.105"
    ssh_key_path: "${BASTION_SECRETS_DIR}/walle_ops_ed25519"
    known_hosts: "${BASTION_CONFIG_DIR}/known_hosts"
  nut_ups:
    host: "192.168.1.81"
    port: 3493
    ups_name: "${NUT_UPS_NAME}"

allowlists:
  services:
    x399: [eidolon-core-api, eidolon-darme, eidolon-verifier-guard, eidolon-memory-tunnel, ollama]
    pi4: [eidolon-power-manager, nut-server]
  # Les services exacts doivent être vérifiés sur les hôtes avant activation.

deploy_catalog:
  eidolon_core:
    repo_slug: "toytoy68/Eidolon-Bootstrap-Framework"
    allowed_refs: ["main", "release/*"]
    target: x399
    remote_command_id: deploy_eidolon_core
  eidolon_memory:
    repo_slug: "toytoy68/Eidolon-Memory-Engine"
    allowed_refs: ["refactor/architecture-v1", "main"]
    target: x399
    remote_command_id: deploy_eidolon_memory
```

Les motifs de branches `release/*` ne concernent **que les références Git** ; aucune wildcard n'est autorisée pour les services ou commandes. Les variables doivent être résolues et validées au démarrage (schéma strict, champs inconnus rejetés). Les identités SSH sont provisionnées par hôte, pas copiées aveuglément.

```yaml
# policy.yaml — exemple, NON déployé
authorization:
  default_effect: deny
  rules:
    - name: assistant-externe-standard
      match:
        sub: "${AUTH0_OWNER_SUB}"
        client_ids: ["${CHATGPT_CLIENT_ID}", "${CLAUDE_CLIENT_ID}"]
      allow_permissions: [system.read, system.power.wake]
      allowed_targets: [x399, truenas, wall_e, nut_ups]
    - name: remote-control-operateur
      match:
        sub: "${AUTH0_OWNER_SUB}"
        client_ids: ["${REMOTE_CONTROL_CLIENT_ID}"]
      allow_permissions: [system.read, system.power.wake, system.power.shutdown, system.service.restart]
      require_bastion_approval: [system.power.shutdown]
    - name: agent-deploiement-admin
      match:
        sub: "${AUTH0_OWNER_SUB}"
        client_ids: ["${CODEX_ADMIN_CLIENT_ID}"]
      allow_permissions: [system.read, system.deploy]
      require_bastion_approval: [system.deploy]
```

La décision effective est l'intersection : signature JWT RS256/JWKS valide, `iss`, `aud`, `exp`, `iat`, `sub`, client OAuth reconnu, permission correspondante effectivement accordée par l'émetteur, règle locale explicite, cible et action autorisées. Les scopes publiés dans `WWW-Authenticate` ne constituent **pas** des permissions et ne doivent pas annoncer automatiquement les droits administratifs. Vérifier la configuration RBAC Auth0 réelle avant migration.

## 5. Contrats MCP v1

Les six noms ci-dessous sont **des identifiants de contrat à figer**, non des outils actuellement déployés. Toute évolution incompatible nécessite une nouvelle version ; tests de schéma sur ARM64 et x86-64.

| Outil | Entrée typée | Permission |
| --- | --- | --- |
| `infra.inventory` | `target: all, x399, truenas, wall_e, pi4` | `system.read` |
| `infra.power.telemetry` | `source: all, ups, shelly; device_id?: str` | `system.read` |
| `infra.logs.read` | `target; service: exact allowlist; lines: 1..200` | `system.read` |
| `infra.node.power` | `target; action: wake, shutdown, sleep` | `system.power.wake` pour wake, `system.power.shutdown` pour shutdown/sleep (ou permission dédiée ultérieure) |
| `infra.service.control` | `target; service: exact allowlist; action: status, start, stop, restart` | `system.read` pour status, `system.service.restart` pour restart ; start/stop désactivés v1 sauf permission dédiée explicitement définie |
| `infra.deploy.sync` | `component: eidolon_core, eidolon_memory; ref; commit_sha; artifact_sha256` | `system.deploy` + approbation |

Réponses normalisées : `schema_version`, `request_id`, `target`, `status`, `observed_at`, `data` ou `error` (code stable, message non sensible). Les opérations longues retournent un `job_id` et disposent d'un suivi authentifié. Inventaire : `OFF, STARTING, READY, ERROR, UNKNOWN` ; l'indisponibilité réseau ne suffit pas à affirmer `OFF`.

Les lectures de journaux appliquent une allowlist exacte, une limite de volume et une politique de masquage des secrets ; ne pas supposer que le simple filtrage de variables d'environnement suffit.

### Approbations indépendantes

Pour `system.power.shutdown` et `system.deploy`, créer une demande côté Bastion dans SQLite (TTL court, par exemple 5 minutes) associée au sujet, client, cible, action et empreinte canonique des paramètres. Approbation par canal opérateur indépendant, authentifié et distinct du jeton de l'agent demandeur ; usage unique, consommation atomique, refus en cas de modification des paramètres, expiration ou changement d'identité. Le champ `confirm_token` fourni par l'agent n'est **jamais** une preuve suffisante. Prévoir journal d'audit et protection anti-rejeu.

### Déploiement

`infra.deploy.sync` ne reçoit **aucun `git_repo` libre**. Le dépôt provient de `deploy_catalog` ; le commit SHA doit appartenir à une ref approuvée, l'artefact être immuable et vérifié par SHA-256, et le contrôleur distant à commande SSH forcée vérifier indépendamment composant, révision, intégrité, destination et préconditions. Snapshot, validation post-déploiement et rollback testés avant activation. Aucune commande shell libre côté client.

## 6. Compatibilité, migration et sécurité

1. Auditer RBAC Auth0 (identités `sub`, `client_id`, permissions réellement émises), sans divulguer de jetons.
2. Tester les nouveaux contrôleurs et leur politique en environnement isolé ; maintenir la Gateway existante en production.
3. Vérifier toutes les dépendances des anciens outils, notamment `x399_root_execute`, `vm_execute` et les opérations de fichiers.
4. Mettre les nouveaux outils en parallèle sans leur donner un accès root arbitraire. Utiliser des clés dédiées à `command="..."`, `restrict`, `from=` et des validateurs côté cible ; les privilèges `sudo` doivent être minimisés.
5. Conserver un accès administratif de secours indépendant du Bastion, du Pi et du tunnel public.
6. Préparer l'OptiPlex avec la même version du contrat et les mêmes URLs publiques ; tester les services, le stockage d'état, les identités OAuth et les clés spécifiques à cet hôte.
7. Bascule manuelle : figer les écritures, sauvegarder/restaurer l'état cohérent, désactiver l'ancien bastion, activer le nouveau, basculer le tunnel public, vérifier les opérations MCP et HTTPS, puis valider le rollback. Une VIP/keepalived seule ne garantit pas l'absence de split-brain.
8. Ne retirer les outils hérités privilégiés qu'après tests de non-régression et accord explicite.

NUT peut rester physiquement connecté au Pi et être interrogé par le Bastion OptiPlex via réseau local sous politique NUT restreinte. Si le Pi est indisponible, le Bastion doit signaler la télémétrie UPS comme indisponible, sans inventer d'état.

## 7. Critères d'acceptation

- Contrats MCP et HTTPS identiques entre hôtes ARM64 et x86-64, URL publique stable.
- Tests JWT (signature, issuer, audience, expiration, scopes, sub/client_id) et politique locale : refus par défaut.
- Tests d'approbation : expiration, anti-rejeu, refus de modification des paramètres, approbateur indépendant.
- Tests des allowlists exactes et refus de commandes arbitraires.
- Tests de reprise des jobs, de cohérence d'état et de migration Pi → x86-64 → Pi.
- Vérification d'un accès de secours indépendant ; tests de rollback.
- **Aucun déploiement, redémarrage, modification de permissions SSH ou changement Auth0 dans ce lot documentaire.**

## 8. État de référence audité (non conforme à la cible v1)

Gateway actuelle sur Pi 4 : `eidolon-gateway.service`, compte `eidolon-mcp`, JWT RS256/JWKS, contrôles de scopes, mais `x399_root_execute` transmet une commande arbitraire via SSH au compte `toytoy` sur X399 avec `sudo -n /bin/bash -lc`. La clé concernée est `/run/dev/id_ed25519`, autorisée sur X399 depuis le Pi sans commande forcée ; le compte distant dispose de `NOPASSWD: ALL`. La politique de délivrance effective des scopes dans Auth0 reste à contrôler. Le Power Manager observé ne déclenche pas directement d'arrêt ou de réveil. Ces éléments sont des constats d'audit, **pas** des fonctionnalités approuvées pour la cible Bastion v1.
