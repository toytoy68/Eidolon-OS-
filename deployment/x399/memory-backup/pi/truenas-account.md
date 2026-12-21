# Compte de copie sur TrueNAS (à créer par toytoy, sur accord)

- Dataset dédié, par exemple `tank/eidolon-backup/memory-engine`, avec des
  snapshots TrueNAS périodiques (protection contre une copie qui écraserait
  l'historique : `--delete` de rsync reflète la rotation du Pi).
- Utilisateur `eidolon-backup-copy`, sans mot de passe, shell `/bin/sh`, clé
  publique du Pi restreinte à ce dataset :
  `command="/usr/bin/rrsync /mnt/tank/eidolon-backup/memory-engine",restrict,from="192.168.1.81" ssh-ed25519 AAAA…`
  (vérifier le chemin de rrsync sur la version de TrueNAS).
- Clé API dédiée pour `core.get_jobs` (lecture) et `system.shutdown`. Elle
  est placée sur le Pi dans `/etc/eidolon-backup/truenas-auth-header` (0600,
  propriétaire eidolon-backup), sous la forme
  `Authorization: Bearer <clé>`. Le certificat du NAS est épinglé dans
  `/etc/eidolon-backup/truenas-ca.pem`.
- À vérifier selon la version de TrueNAS : disponibilité de l'API REST
  v2.0 (dépréciée au profit de l'API websocket sur les versions récentes),
  forme de `system/shutdown` (paramètre `reason`), filtre
  `core/get_jobs?state=RUNNING`.
