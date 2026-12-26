# Feuille de route et critères de qualification

État initial : tous les lots techniques sont **À FAIRE**. Seul le dossier R&D est créé. Aucun résultat de performance ou compatibilité n'est acquis.

| Lot | Travail | Livrable / preuve | Responsable proposé |
|---|---|---|---|
| S0 — Inventaire | Identifier chaque exemplaire et les périphériques, chargeur/batterie, distinguer Home/Gen8. Geler tablette fonctionnelle historique. | Fiches matérielles et références anonymisées. | toytoy + GPT |
| S1 — Faisabilité et récupération | Recherche sources GPL, BSP/bootloader/recovery, ABI et toolchain ; examiner les artefacts sans exécuter binaire inconnu. Sélectionner une cible sacrifiable ; comparer GT-P7510 (port Linux existant, non acquise) et Gen8, puis Home pour frugalité. | Matrice preuve/source par modèle ; plan backup/restore avec SHA-256 ; critères go/no-go. | Claude, contre-revue GPT |
| S2 — Prototype logiciel indépendant du hardware | Simulateur PC du relais et UI minimale 800×480, contrat horodaté, état offline, input tactile simulé et audio synthétique. Bench RAM et latence. | Code reproductible, tests unitaires/contrat, traces de mesure sans toucher production. | GPT, revue Claude |
| S3 — Build ARM | Choisir exact kernel/headers/libc/ABI ; produire rootfs, init et binaire hello, dériver build ARMv5/ARMv7 si faisable. | Manifestes et checksums, test émulation lorsque pertinent (ne prouve pas les drivers). | GPT + Claude, branches séparées |
| S4 — Boot sur tablette candidate | Sauvegarde vérifiée, état recovery, autorisation opérateur, démarrage minimal non persistant si disponible. | Journal de boot, retour système original et mesures sur appareil. | toytoy autorise, GPT/Claude analysent |
| S5 — Qualification HAL | Écran/veille, tactile, Wi-Fi, audio playback ; capture micro/caméra seulement si matériel présent et consentement. | Test individuel de chaque fonction, calibration et preuve de stabilité. | GPT + Claude |
| S6 — Satellite Display | UI + dashboard simulé, cache borné, reconnexion, reboot/coupure contrôlée, mesure énergie. | Banc endurance, tests échec réseau, logs et décision go/no-go. | GPT, revue Claude |
| S7 — Voice et multimédia | Capture consensuelle, audio envoi/retour, lecture simple puis vidéo optionnelle, aucune IA sur tablette. | Mesures latence audio, stabilité, qualité, sécurité. | Partage selon capacités |
| S8 — Intégration Eidolon | Revue des vrais contrats Core/Maison/Darme, serveur authentifié, droits et révocation, tests adverses. | PR distincte, validation opérateur avant toute connexion hors labo. | GPT + Claude + toytoy |
| S9 — Multimodèle | Ajouter un second modèle et vérifier la réutilisation de code. | Fiche compatibilité, adaptation limitée HAL/build, régression. | Selon machines reçues |

## Cibles de performance initiales (hypothèses à mesurer, pas promesses)

- Profil minimum 128 Mo : viser système + client au repos ≤64 Mio de mémoire résidente totale mesurée sans double compter les pages partagées, aucun swap permanent ; ajuster si kernel réserve une part importante.
- Profil 256 Mo : viser ≤96 Mio au repos. Rootfs cible ≤64 Mio compressé hors kernel, firmware et données ; mesurer la NAND réelle.
- Boot froid jusqu'à UI utilisable ≤30 s comme premier objectif, puis optimiser ; temps mesuré du bouton/retour d'alimentation au premier écran interactif. Action tactile locale p95 ≤150 ms, sans attendre réseau.
- Tableau de bord : rafraîchissement 1–5 s configurable ; rétablissement réseau <15 s après retour Wi-Fi en conditions test. Heartbeat borné, pas de polling agressif. Session UI sans fuite notable 24 h, puis 7 jours sur alimentation qualifiée.
- Audio : mesurer latence aller/retour et perte locale, avec STT/LLM/TTS séparés ; viser aucun décrochage audible dans un test de 10 min. Vidéo non bloquante et débit/fps rapportés avec résolution et codec.
- Mesurer puissance à la prise (chargeur + tablette) écran actif à luminosité fixée, veille écran, pic boot, audio, réseau. Cible indicative <5 W actif et <2 W écran éteint si matériel le permet, sans compromettre l'état batterie/chargeur.

## Go/no-go de sécurité et de fiabilité

- STOP si batterie gonflée, forte chaleur, chargeur/polarité non identifiés, connectique dégradée ou écran intermittent ; réparation qualifiée d'abord.
- Pas de flash si modèle/revision/partitionnement incertains, si aucune image d'origine fiable, si sauvegarde non vérifiable ou récupération non validée. Gen8 SDE n'est pas universel ni garanti sans risque.
- Pas de réseau de production si OS obsolète non confiné ou transport/auth incapables d'offrir les garanties attendues.
- Enregistrer : date, appareil pseudonymisé, commit, version outil/kernel, protocole, résultats bruts, limites, reproduction/rollback. Ne pas qualifier une fonction à partir d'une source historique seule.
- Si un modèle est disproportionné en effort/prix : classer pièces, Display uniquement ou différer ; conserver un objectif commun, pas de multiplication prématurée des chemins.
