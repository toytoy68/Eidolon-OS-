# Interface multimédia Eidolon — Eidolon Panel OS

**Dossier R&D — ouvert le 20/12/2026, actualisation cible le 26/12/2026 — aucun portage matériel validé.**

## Vision

Transformer de vieilles tablettes (objectif d'acquisition ~5 € par appareil) en interfaces multimédias fixes et intelligentes pour Project Eidolon, plutôt que de les mettre au rebut. Le produit visé est **notre propre OS embarqué minimaliste, ultra léger et rapide**, sans Android ni bureau généraliste à terme. Nom retenu : **Eidolon Panel OS**.

Le satellite est un client léger, pas une machine d'inférence : il affiche, écoute à la demande (si microphone), parle, relaie les interactions tactiles et multimédias. Le Core, les modèles IA, la mémoire et les traitements lourds restent sur l'infrastructure Eidolon locale. Le Raspberry Pi peut être le relais permanent et fournir l'état des services même quand le serveur IA est indisponible.

## Usages

- Tableau de bord Eidolon Maison : état énergétique, capteurs, services et alertes Darme.
- Terminal conversationnel : texte, bouton parler, restitution vocale, transcript et état d'écoute visibles.
- Interface multimédia : musique et sons locaux/streaming LAN, photos, vidéo basse résolution si décodage qualifié, notifications.
- Variante **Display** pour matériel ancien avec tactile/haut-parleurs mais sans micro ; variante **Voice** avec micro ; variante **Vision** optionnelle avec caméra et consentement explicite. Une seule application commune, capacités détectées par profil.
- Appareil fixe alimenté sur secteur, écran avec luminosité adaptée et veille ; autonomie de la batterie secondaire, sûreté électrique impérative.

Non-objectifs : faire tourner un LLM sur la tablette, moderniser Android comme produit final, fournir un accès root/MCP direct au terminal, exposer des données privées ou des services publics. Aucun accès cloud requis par le produit.

## Dossier

- [MATÉRIEL](MATERIEL.md) : inventaire, familles Archos, critères d'achat et de qualification.
- [GT-P5110 (Galaxy Tab 2 10.1)](GT-P5110.md) : cible espresso10, sources Linux amont, qualification et demande de revue Claude.
- [ARCHITECTURE](ARCHITECTURE.md) : couches OS, modes de portage, interface, réseau, audio/vidéo, sécurité.
- [ROADMAP](ROADMAP.md) : expériences, critères d'arrêt, objectifs mesurables.
- [COLLABORATION](COLLABORATION.md) : répartition GPT/Claude, questions de revue et règles de travail.
- [SOURCES](SOURCES.md) : références et incertitudes.

Cible de référence proposée au cadrage initial si acquisition et état confirmés : Samsung GT-P7510 (1 Go, piste postmarketOS existante) ; Archos 7 Home/70 comme profils contraints et tests de frugalité. Le code commun doit rester optimisé pour la cible la plus faible.

**Actualisation 26/12/2026 :** la GT-P5110 (achat décidé, réception en attente) devient candidate P0 pour un noyau Linux maintenable. Son DTS espresso10 est dans l'arbre Linux amont. Voir la fiche dédiée ; aucun pilote n'est encore qualifié sur cet exemplaire. Les autres portages continuent dans leurs branches dédiées.

Choix du noyau, libc, toolkit graphique, codec et protocole à suivre dans les PR d'implémentation ; ce cadrage ne se substitue pas aux preuves des lots ultérieurs. Avant d'annoncer un support matériel, produire des preuves sur appareil identifié. La tablette 7 Home fonctionnelle existante est exclue des essais de modification ; aucun flash ni déploiement sans validation de toytoy.
