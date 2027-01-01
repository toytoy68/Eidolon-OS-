# Lot GPT 1.1 – accueil personnalisable par pièce

Demande toytoy du 20/12 : une belle horloge animée, une sélection d'informations par pièce. Extension de la PR #4, sans modification de Claude ni des tablettes.

[Maquette animée](../../../experiments/gpt-satellite/previews/accueil-anime.gif) · [Configuration](../../../experiments/gpt-satellite/previews/personnaliser-800.png) · [Horloge seule](../../../experiments/gpt-satellite/previews/horloge-seule-800.png).

## Choix de conception

- L'accueil devient la première page et le tableau de bord Maison reste accessible séparément. 5 onglets ; aucune couche graphique supplémentaire.
- Horloge analogique et numérique (date civile fournie par le futur OS), pas de secondes inventées quand l'horloge n'est pas réglée. Mise à jour à la seconde, même en cas de perte réseau. Changement de date et année bissextile testés. Pas de dépendance libm.
- Quatre presets Salon, Cuisine, Chambre, Bureau, avec réglage tactile indépendant de 0 à 4 widgets parmi huit. Les widgets indisponibles gardent un marquage explicite. À zéro widget, mode horloge agrandie.
- Les profils sont distincts et les préférences sont en RAM ; demander à Claude un emplacement persistant sûr pour une future installation autorisée. En phase recovery RAM, ne rien persister.
- UI et données découplées : l'horloge est indépendante du relais ; les mesures de pièce sont isolées par index, ne passent pas encore par le protocole. Les valeurs climatiques et horaires des captures sont des fixtures de démonstration ; médias et rappels n'ont aucune source.
- Prototype écran 800×480 et 1280×800 ; interpolation de position entière et mise à l'échelle logique existante. Les thèmes nocturnes/contrôle de luminosité, nouveaux widgets (météo, réveil, agenda, état des serveurs), sélection de pièces libre et persistance sont des extensions possibles, pas encore développées.

## Tests

`make test` : 31 tests Python (dont boucle TCP jusqu'au rendu C) et tests C aux deux résolutions. Tests C élargis : horloge invalide, passage à minuit bissextile et changement d'année, horloge hors réseau, choix par pièce, dépassement de capacité, widgets zéro, répétition d'appui, données de capteur inconnues, sécurité PTT après reconnexion et expiration, gardes framebuffer. GIF et PNG générés par ce moteur. Aucun matériel testé, aucune écriture sur une tablette. Pas de qualification ARM ou mesure de consommation dans ce lot.

## Suite

Claude peut conserver son plan de mire minimale. La prochaine intégration du moteur doit injecter un temps civil fiable, régler la cadence de rendu et proposer un contrat de persistance des préférences en dehors de la phase de test RAM. Les futurs messages de données ne pourront jamais modifier les préférences locales, déclencher un micro ou activer une action sans autorisation.
