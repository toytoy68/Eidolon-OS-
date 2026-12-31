# Eidolon Satellite — simulateur et interface native v0

**Prototype de laboratoire.** Les mesures sont fictives ; ni accès à Eidolon Maison ni capture micro/caméra ni flash.

![Accueil du salon, 800×480](previews/accueil-salon-800.png)

[Accueil animé et profils](previews/accueil-anime.gif) · [Chambre 1280×800](previews/accueil-chambre-1280.png) · [Bureau](previews/accueil-bureau-800.png) · [Personnaliser](previews/personnaliser-800.png) · [Horloge seule](previews/horloge-seule-800.png)

[Voir la démonstration animée](previews/eidolon-satellite-demo.gif) · [Conversation 1280×800](previews/voix-1280.png) · [Médias](previews/medias-800.png) · [État hors connexion](previews/etat-800.png)

## Lancer sur un PC Linux

Depuis ce dossier, avec un compilateur C99 et Python 3 :

```sh
make test
python3 relay/relay.py --port 8765
```

Dans un deuxième terminal, dans ce même dossier :

```sh
python3 relay/demo.py --resolution 800x480 --room salon > /tmp/eidolon-accueil.ppm
python3 relay/demo.py --page 0 > /tmp/eidolon-maison.ppm
python3 relay/demo.py --resolution 1280x800 --page 1 > /tmp/eidolon-voix.ppm
python3 relay/demo.py --offline > /tmp/eidolon-hors-ligne.ppm
```

Ouvrir les PPM dans un visualiseur d'images. Le client de démonstration reçoit une mesure fictive via TCP loopback et appelle l'exécutable C de rendu. Aucun serveur ne tourne sur la tablette. Aucun navigateur, GPU, GTK, Qt, SDL, FreeType ou Python ne sont nécessaires **au moteur graphique C**.

Pour régénérer les captures et les GIF sur le PC hôte : `make && python3 tools/render_previews.py` (Pillow requis seulement pour cet outil). Le GIF enchaîne réception fictive, anneau vocal au repos, appui local simulé et perte de connexion. Il est constitué de véritables captures du renderer, pas d'une maquette dessinée séparément. Le GIF d'accueil présente une horloge fictive, des valeurs climatiques d'exemple et les différents profils de pièce. La cadence sur tablette reste à mesurer.

## Interface

- Palette bleu nuit, cyan Eidolon, ambre solaire, bleu consommation ; texte clair, tactiles larges et police DejaVu Sans rasterisée 2 bits (licence jointe).
- Cinq pages principales et une page de réglages : Accueil, Maison (PV, consommation, batterie, Darme), Parler (anneau animé, bouton maintenir/relâcher), Médias (pas de lecteur implémenté), État.
- Surface RGB565 à stride explicite, 800×480 (768 000 octets) ou 1280×800 (2 048 000 octets), hors alignement matériel. Aucun tampon secondaire dans `panel_draw`. Coordonnées logiques 800×480 transformées vers la surface physique ; le léger changement de ratio est un compromis du prototype.
- L'état d'animation vient de `panel_tick`, appelé périodiquement par l'hôte. En v0 le rendu complet est recalculé ; à optimiser par rectangles sales et suspension des animations en veille avant validation ARMv5.
- Déconnexion : annulation immédiate de l'appui vocal, données affichées comme anciennes ; reconnexion : pas de réutilisation comme mesures fraîches. Péremption à 10 s. PTT limité à 15 s, relâchement n'importe où. Aucune capture réelle.

## Accueil personnalisable (lot 1.1)

- La page d'accueil est la page affichée au démarrage du moteur. Horloge analogique, trotteuse à un pas/seconde, heure 24 h et date en français. Sans widgets, le cadran et l'heure occupent seuls la carte principale.
- Bouton « Personnaliser » : choisir Salon, Cuisine, Chambre ou Bureau, puis cocher jusqu'à quatre informations parmi solaire, consommation, batterie, Darme, température, humidité, médias et rappels. Retirer un choix avant d'en ajouter un cinquième. « Terminer » revient à l'accueil du profil choisi. Chaque profil conserve son propre masque de widgets **en RAM seulement**. L'adaptateur OS devra enregistrer/restaurer les préférences locales (format versionné, validation, sans écriture flash durant le boot de qualification).
- La date/heure civile est injectée via `panel_set_clock`, ancrée au temps monotone et indépendante de la connexion. Sans heure réglée, affiche --:--; resynchroniser avant 48 h et lors des changements d'heure/fuseau. Le programme hôte hors captures utilise l'heure locale du PC ; en mode sample, la date et les températures sont fixes et fictives.
- `panel_room_snapshot` reçoit des données climatiques distinctes pour chaque profil, bornées et horodatées. Le relais v0 ne fournit pas ces mesures ; les captures les simulent explicitement. Les widgets médias et rappels signalent leur source non connectée. Aucun accès à des calendriers ou capteurs réels.
- Gestes locaux uniquement ; les répétitions d'un même appui ne basculent pas les choix (un relâchement est exigé). La connexion ne change ni la pièce ni les préférences. Une déconnexion conserve les dernières valeurs avec marquage, jamais comme fraîches après reconnexion.
- Aucun recours à libm ni aux flottants pour le cadran : table trigonométrique entière de 60 positions. Optimiser ensuite le rafraîchissement par zones, 1 Hz pour la trotteuse, sans GPU. Mode veille/luminosité à ajouter.

## Contrat tactile (révision après contre-revue)

`panel_pointer(s,w,h,x,y,event,now_ms)` reçoit désormais un événement explicite :
- `PANEL_DOWN` une seule fois après contact neuf ; même hors écran, le contact est verrouillé jusqu'au relâchement.
- `PANEL_MOVE` pour tout déplacement : ne déclenche jamais une action, ne change pas de page et ne modifie aucun widget. Si un appui vocal quitte la zone PTT, il est annulé ; rentrer à nouveau n'autorise pas de reprise.
- `PANEL_UP` uniquement lorsque **tous** les contacts sont relâchés, même hors écran. Coordonnées ignorées. Tous les boutons ordinaires (navigation, carlin, clavier, réglages et chat) ne valident leur action qu’à ce moment, après un DOWN sur leur cible. Un CANCEL, un second DOWN ou un MOVE hors de la cible annule définitivement la tape. PTT seul réagit immédiatement au DOWN. Un changement de disposition, de page ou de pièce invalide une tape armée ; Envoyer et Arrêter restent des actions distinctes.
- `PANEL_CANCEL` (multitouch, perte d'événements, mise en veille, rotation ou géométrie modifiée, erreur de calibration) annule le PTT et bloque toute activation jusqu'à un `PANEL_UP` confirmant l'absence de contact. L'adaptateur doit resynchroniser l'état physique après perte d'événements, et ne jamais synthétiser de UP présumé.

Tous les appels reçoivent le temps monotone, en millisecondes, **lu au moment de distribuer l'événement**, dans la même base que `panel_tick`. Le moteur met lui-même son temps à jour lors de chaque événement. Aucune heure civile réseau pour la limite PTT de 15 s. Un timestamp régressif, un événement invalide ou un faux DOWN répété annule le PTT par précaution. Le tick de sécurité doit rester actif même entre les rendus ; annuler le PTT avant de suspendre l'écran. Ne pas traiter des événements physiques anciens accumulés comme un nouvel appui.

L'adaptateur de Claude reste responsable du format fbdev, stride, orientation et calibration. Pour cette révision, le moteur accepte toujours uniquement 800×480 et 1280×800 ; une taille inattendue doit être refusée, et qualifiée ensuite plutôt que déformée arbitrairement. Le PTT est seulement un état de simulation : un futur module audio devra appliquer ses propres garde-fous en plus.

Police : table de points de code générée avec les masques de glyphes. Un caractère UTF-8 valide non pris en charge produit un seul « ? » ; un octet invalide progresse sans débordement. `make test` vérifie la couverture de toutes les chaînes C pour les polices de texte et des formats numériques dans les polices spécialisées ; pas de dépendance à Pillow en CI.

[Capture du bouton enfoncé corrigé](previews/voix-appui-800.png).

## Protocole labo

TCP sur 127.0.0.1 uniquement, longueur big endian 32 bits suivie d'un objet JSON UTF-8 (1 à 16 384 octets). Une requête en cours par session, champs stricts, compteurs monotones, identifiant de session aléatoire **non authentifiant** ; erreur de validation = fermeture. Les valeurs sont déterministes, synthétiques.

| Client | Réponse relais |
|---|---|
| hello (capabilities display / voice) | welcome (lab_only) |
| snapshot.get | dashboard.snapshot (synthetic) |
| ping | pong |
| voice.begin / voice.end / voice.cancel | voice.ack (active) |

Aucun push, aucune commande serveur vers le microphone ou les actionneurs, aucun audio. Le prototype Python teste l'autorisation locale ; le moteur C traite séparément le geste tactile. Le transport vocal C n'est pas encore câblé. Si relâchement avant réponse ou expiration en cours de demande, l'intégrateur devra fermer le transport ; le simulateur ne manipule aucune capture réelle.

**Ne pas exposer sur le réseau domestique ou Internet** : aucune authentification, aucun TLS, aucun accès métier. Délais absolus, autorisation, TLS et épinglage, intégration serveur et contexte de sécurité devront être validés avant un vrai satellite. Le prochain lot doit adapter framebuffer, évènements tactiles (y compris drag, calibration, multitouch et annulations), cadence et transport à la plateforme qualifiée par Claude.

### Revue d'intégration HAL (Claude)

[Rapport et commande de reproduction](../../docs/interface-multimedia-eidolon/gpt/2026-12-20-revue-hal-lot3.md) :
`tests/hal_contract_review.c` est une suite de conformité hôte séparée (HAL sur une autre branche, fbdev simulé, pipe). Elle reproduit quatre incompatibilités du commit HAL 15f4f43. Elle doit passer avec la HAL corrigée avant qualification tactile sur tablette ; ne pas la confondre avec les tests autonomes du moteur.

## Réseau natif EDL1 (lot indépendant)

Voir [contrat v1, qualification et plan Raspberry Pi](../../docs/interface-multimedia-eidolon/gpt/2026-12-20-client-reseau-natif.md). Le nouveau protocole binaire et le client C cohabitent avec l'ancien simulateur JSON v0 (qui reste loopback et non sécurisé).
- `make test` : moteur, cœur réseau portable et tests relais Python, sans OpenSSL côté cœur.
- `make tls-test` : banc **hôte** réel C ↔ relais Python sur TCP loopback et TLS 1.3 mutuel, CA et certificats privés temporaires ; nécessite Python 3, données de fuseaux, OpenSSL avec ses en-têtes et pkg-config.
- `relay/pi_relay.py` est le futur relais lab du Pi ; aucune API métier, aucune capture, aucune installation système. Le backend OpenSSL est uniquement le backend de qualification hôte. Portage embarqué à qualifier avec Claude, pas de fallback non chiffré.

## Chat natif et visuels (laboratoire)

Le bouton **Chat** propose un clavier tactile AZERTY et un dernier échange
en RAM, avec un encart graphique natif. Extension EDL1 facultative : texte
UTF-8 fragmenté, réponse par polling et graphique de deux puissances.
Le mode chat est désactivé par défaut ; le banc TLS active explicitement
`--chat-lab` et le mode `chat` du client hôte. **Tout est fictif** :
aucun appel à Eidolon Core, aucune installation sur le Raspberry Pi.
Voir [le rapport](../../docs/interface-multimedia-eidolon/gpt/2026-12-20-chat-natif.md).

Aperçus générés par le moteur : [800×480](previews/chat-800.png),
[clavier](previews/chat-keyboard-800.png), [1280×800](previews/chat-1280.png).

### Visuels étendus (lot suivant)
Extension optionnelle `SAT_CAP_VISUAL` : courbe, histogramme et image
RGB565 (320×240 maximum, 150 KiB d'arène fournie par l'intégrateur). Le
toucher ouvre l'encart dans une page agrandie ; pas de décodeur PNG/JPEG
ni de moteur Web embarqué. Le relais convertit éventuellement des fichiers
locaux avec Pillow ; le labo ne sert que des données synthétiques.
[Contrat, limites, tests et intégration](../../docs/interface-multimedia-eidolon/gpt/2026-12-20-visuels-chat.md).

Aperçus réels du moteur après réception TLS : [image](previews/visuel-image-800.png),
[image agrandie](previews/visuel-image-plein-ecran-1280.png),
[courbe](previews/visuel-courbe-800.png),
[courbe agrandie](previews/visuel-courbe-plein-ecran-1280.png),
[histogramme](previews/visuel-histogramme-800.png).

## Eidolon Panel OS — raccordement Core (labo isolé)

Nom retenu par toytoy : **Eidolon Panel OS**. Le mode opt-in
`--core-chat-lab CONFIG_PRIVEE` relie le chat à l'API conversation du Core
via un port loopback sur le Pi (futur tunnel SSH). Aucun changement du
protocole EDL1, aucun déploiement, aucune commande soumise. Le mode synthétique
reste indépendant et activable comme avant. Le banc Core utilise le vrai
code du Core, avec modèle simulé, état vierge et certificats temporaires.

`make core-test CORE_SRC=/chemin/eidolon-core/src` (checkout Core qualifié
860a33e). Voir [le rapport](../../docs/interface-multimedia-eidolon/gpt/2026-12-20-passerelle-core.md)
pour les limites et prérequis. Le fichier `relay/core-bridge.example.json`
est un exemple volontairement non utilisable ; ne commettre aucune clé ni
configuration privée.

Après un résultat non confirmé ou le 16e tour confirmé, le relais livre le
texte et DONE, puis ferme la connexion. La supervision réseau se reconnecte ;
la prochaine question volontaire ouvre une nouvelle conversation. Aucun rejeu
automatique. Ce plafond de laboratoire ne remplace pas un quota par appareil.

## Mascotte carlin (24/12/2026)

Sur l'accueil Salon, un carlin pixel art original se promène dans la bande
libre au-dessus de la navigation. Dans les autres pages autorisées, il se
promène dans le haut de l'écran. Dans **Personnaliser**, basculer « Carlin »
pour chaque pièce, indépendamment des quatre widgets. Salon actif par défaut ;
Cuisine, Chambre et Bureau désactivés tant qu'on ne les active pas.

Il marche à 5 Hz, s'assoit, dort, salue quand on le touche, réagit brièvement
au nombre d'alertes Darme qui augmente, et réfléchit dans l'en-tête pendant
l'attente d'une réponse. Il n'est jamais présent sur le clavier, la page
vocale, les visuels plein écran ni les réglages (hors bouton de préférence).
Aucun son, accès réseau ou actionneur. Préférences en RAM comme les widgets.

Retouche du 30/12 : robe fauve crème plus claire, masque et oreilles foncés
conservés, queue courte et plaquée sur la croupe (au lieu de la spirale
saillante). Les sept poses utilisent le même atlas 40 × 28, 4 bits/pixel,
et le même rendu agrandi à 60 × 42 sur A70S. Aucun coût mémoire ou cadence
supplémentaire ; zones tactiles et animation inchangées.

Aperçu : [animation](previews/carlin-anime.gif) · [poses](previews/carlin-poses.png) ·
[personnalisation](previews/carlin-personnalisation.png).
Voir [la note technique](../../docs/interface-multimedia-eidolon/gpt/2026-12-24-carlin.md).

## Sortie DRM/KMS de laboratoire (optionnelle)

Pour les cibles Linux récentes comme espresso10/GT-P5110, le moteur RGB565
existant peut être raccordé à deux dumb buffers DRM/KMS (16 ou 32 bpp,
rotation 0/90/180/270), sans GPU 3D ni libdrm au runtime. Aucun changement
du backend framebuffer actuel. Compilez le banc avec `make kms-test kms-lab`
(en-têtes DRM UAPI nécessaires ; adapter `DRM_CFLAGS` au sysroot). Les tests
utilisent exclusivement un faux DRM. La démo réelle est réservée à une carte
DRM inactive et dédiée, après qualification et autorisation ; elle n'est
ni lancée par les tests ni incluse dans l'image RAM. Elle affiche hors réseau
et sans capture. Voir [rapport, limites et intégration HAL](../../docs/interface-multimedia-eidolon/gpt/2026-12-26-drm-kms.md).

## Politique de rétroéclairage et veille (optionnelle)

`make power-test` vérifie la politique par pièce, dim/veille/réveil
tactile consommé, les trames fraîches après réveil et le backend sysfs
avec un faux pilote. L'intégration de laboratoire dans KMS est facultative
et sans tactile réel, pas une image de démarrage. La veille ne suspend
ni la tablette ni le réseau. Voir [rapport écran et raccordement HAL](../../docs/interface-multimedia-eidolon/gpt/2026-12-26-veille-retroeclairage.md).

### Préférences locales (écran et veille)

Page 8 de l'aperçu : `Accueil → Personnaliser → Écran et veille`.
Quatre profils indépendants, luminosité active/réduite, atténuation,
veille écran et toujours allumé. Le moteur est autonome sans stockage ;
le backend optionnel `prefs/` encode les choix locaux en 64 octets.
`make prefs-test` couvre le vrai parcours tactile et la restauration dans
un répertoire privé temporaire. Pas d'écriture matérielle, ni chemin de
stockage implicite. Ne pas lier ce backend dans l'image RAM de diagnostic ;
le futur programme persistant doit isoler le travail disque de la boucle UI.

### Audio natif (lot A1)

`make audio-test` : politique locale PTT/lecture et PCM ALSA simulé en
16 kHz mono S16_LE (blocs de 20 ms), sans libasound. Aucun périphérique
réel ouvert par les tests, pas de stockage audio. Désactivé par défaut ;
les modules worker-side `audio/` ne sont pas reliés à sat-demo ni au
réseau PCM réel. Ne pas les lier à la première image RAM. Le contrat
appelle une supervision indépendante et une liaison audio authentifiée
dans un lot suivant. Voir le rapport GPT 2026-12-27.

## Archos A70S — 800 × 480 natif (30/12/2026)

Le moteur accepte déjà cette résolution. Le profil compact agrandit le
carlin de 40 × 28 à 60 × 42 pixels (échelle entière 3:2 par intervalles,
sans nouvel atlas), conserve 5 Hz et réserve une piste libre de y=364 à 405
au-dessus de la navigation. Les cartes et l'horloge sont légèrement resserrées.
L'en-tête dispose également d'une zone dédiée ; aucun chevauchement avec Chat.
Les boutons de personnalisation, de veille et le clavier AZERTY sont agrandis
à au moins 40 pixels de haut. Les coordonnées de toucher suivent le rendu.
Les préférences et la politique PTT sont inchangées.

[Aperçu accueil A70S](previews/a70s-accueil-800.png) ·
[Carlin animé (extrait, 5 Hz)](previews/a70s-carlin-800.gif) ·
[Chat, clavier, veille et graphique](previews/a70s-chat-reglages-800.png).
Toutes les valeurs et dates visibles sont des exemples de laboratoire.

Validation hôte : `make test power-test kms-test`, dont 34 zones clavier,
4 000 positions du carlin et appuis en bordure des nouveaux boutons.
Comparaison de 88 rendus déterministes 1280 × 800 avec la version antérieure :
identiques octet pour octet. Pas de modification d'ABI, HAL, réseau, audio ni
persistance ; aucun binaire ARM ou essai matériel de cette révision. La HAL
du A70S devra copier le RGB565 du moteur vers le framebuffer ARGB 32 bits
(800 × 480, stride mesuré 3 200 octets), en tampon unique au premier essai.
Le calibrage MT type A et les mesures de fluidité restent à réaliser sur la
tablette ; la qualification ARM avec le profil compat et sa garde TP relève
du banc de Claude. Aucun flash nécessaire pour ce lot.

## Batterie locale du terminal (30/12/2026)

Le bandeau présente le pourcentage du terminal, indépendant du champ
`battery_pct` (batterie maison) transmis par le Pi. À droite : batterie + 
pourcentage, éclair seulement si le noyau rapporte Charging, coche pour Full,
pause pour Not charging, point d'interrogation pour état inconnu. Niveau
critique (≤15 %) orange hors charge ; une donnée absente s'affiche `--%`.
Aucune commande de charge, d'arrêt, de veille ou de réseau n'est ajoutée.

`panel_set_local_battery()` prend une valeur locale typée après le tick
monotone ; `panel_local_battery()` expire la mesure après 90 s.
`power/panel_battery_linux.c` lit uniquement les attributs sysfs
`type`, `present` (facultatif si ENOENT), `capacity` et `status` du
périphérique explicitement sélectionné. Sur A70S sous Android :
`/sys/class/power_supply/battery`, capacity=71, status=Charging.
Ce relevé réel est seulement un exemple ; jamais une valeur par défaut.

Le lecteur Linux est optionnel, sans écriture ; il ne doit **pas** être appelé
sur la boucle d'affichage/tactile : un pilote ancien peut bloquer sur read().
Le raccordement sat-demo/sat-init appartient à la HAL (Claude). Proposition :
rafraîchissement toutes les 30 s hors boucle graphique, refus des réponses
périmées, publication UI sur le fil propriétaire, aucune lecture si aucun
périphérique batterie vérifié. Au boot de test sans pilote batterie, l'état
reste inconnu. L'API et l'état UI changent : reconstruire ensemble tous les
consommateurs de panel.h, aucune modification du protocole EDL1 ou des
préférences persistées.

Le bouton Chat se trouve désormais en x logique 374..467. Le carlin garde
son parcours complet sous les cartes sur l'accueil et une piste d'en-tête
raccourcie (x max bord droit 367 en 800, 371 en 1280 avant mise à l'échelle).
Les pages clavier/PTT/réglages ne gagnent aucun geste. 
`make battery-test` : lecteur sysfs simulé, états invalides, indépendance
de la maison et du réseau, expiration, rendu borné à l'indicateur sur
neuf pages × deux résolutions × cinq états.
[Aperçu Archos, 71 % en charge (fixture)](previews/a70s-batterie-800.png) ·
[États du voyant](previews/batterie-etats-800.png).
