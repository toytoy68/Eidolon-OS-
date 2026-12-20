# Eidolon Satellite — simulateur et interface native v0

**Prototype de laboratoire.** Les mesures sont fictives ; ni accès à Eidolon Maison ni capture micro/caméra ni flash.

![Accueil natif, 800×480](previews/maison-800.png)

[Voir la démonstration animée](previews/eidolon-satellite-demo.gif) · [Conversation 1280×800](previews/voix-1280.png) · [Médias](previews/medias-800.png) · [État hors connexion](previews/etat-800.png)

## Lancer sur un PC Linux

Depuis ce dossier, avec un compilateur C99 et Python 3 :

```sh
make test
python3 relay/relay.py --port 8765
```

Dans un deuxième terminal, dans ce même dossier :

```sh
python3 relay/demo.py --resolution 800x480 > /tmp/eidolon-maison.ppm
python3 relay/demo.py --resolution 1280x800 --page 1 > /tmp/eidolon-voix.ppm
python3 relay/demo.py --offline > /tmp/eidolon-hors-ligne.ppm
```

Ouvrir les PPM dans un visualiseur d'images. Le client de démonstration reçoit une mesure fictive via TCP loopback et appelle l'exécutable C de rendu. Aucun serveur ne tourne sur la tablette. Aucun navigateur, GPU, GTK, Qt, SDL, FreeType ou Python ne sont nécessaires **au moteur graphique C**.

Pour régénérer les quatre captures et le GIF sur le PC hôte : `make && python3 tools/render_previews.py` (Pillow requis seulement pour cet outil). Le GIF enchaîne réception fictive, anneau vocal au repos, appui local simulé et perte de connexion. Il est constitué de véritables captures du renderer, pas d'une maquette dessinée séparément. La cadence sur tablette reste à mesurer.

## Interface

- Palette bleu nuit, cyan Eidolon, ambre solaire, bleu consommation ; texte clair, tactiles larges et police DejaVu Sans rasterisée 2 bits (licence jointe).
- Quatre pages : Maison (PV, consommation, batterie, Darme), Parler (anneau animé, bouton maintenir/relâcher), Médias (pas de lecteur implémenté), État.
- Surface RGB565 à stride explicite, 800×480 (768 000 octets) ou 1280×800 (2 048 000 octets), hors alignement matériel. Aucun tampon secondaire dans `panel_draw`. Coordonnées logiques 800×480 transformées vers la surface physique ; le léger changement de ratio est un compromis du prototype.
- L'état d'animation vient de `panel_tick`, appelé périodiquement par l'hôte. En v0 le rendu complet est recalculé ; à optimiser par rectangles sales et suspension des animations en veille avant validation ARMv5.
- Déconnexion : annulation immédiate de l'appui vocal, données affichées comme anciennes ; reconnexion : pas de réutilisation comme mesures fraîches. Péremption à 10 s. PTT limité à 15 s, relâchement n'importe où. Aucune capture réelle.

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
