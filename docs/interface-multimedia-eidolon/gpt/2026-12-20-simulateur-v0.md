# Lot GPT – simulateur et interface vivante v0 (20/12/2026)

En coordination avec Claude (PR #3, noyau, toolchain et démarrage). Branches indépendantes ; aucun changement de ses fichiers. Le matériel fonctionnel reste intact et une autorisation explicite demeure obligatoire juste avant un flash. La cible finale demeure **notre OS minimaliste natif**, le simulateur Python n'est qu'un banc hôte.

## Livrable

Voir [README du prototype](../../../experiments/gpt-satellite/README.md) et [maquette animée](../../../experiments/gpt-satellite/previews/eidolon-satellite-demo.gif).

Le moteur C99 écrit directement en RGB565 dans une surface fournie ; il n'exige aucune API graphique ou réseau. Les pages, les pictogrammes, les cartes arrondies, les barres et l'anneau vocal sont calculés par le code. Une petite police embarquée est produite à partir de DejaVu Sans, licence incluse. Nous avons choisi une esthétique Eidolon bleu nuit / cyan sans consultation préalable, évolutive et sans textures lourdes.

## Validation hôte

- `make test` : 31 tests Python dont TCP loopback réel → client → binaire C → PPM, et tests C aux deux résolutions (garde autour de la surface et stride, état périmé, animation, navigation, appui, expiration, déconnexion/reconnexion).
- ASan et UBSan sur le test C : OK avec `ASAN_OPTIONS=detect_leaks=0`. LeakSanitizer est indisponible sous l'environnement instrumenté ; pas de conclusion sur cette vérification.
- Binaire d'aperçu hôte avec police : environ 50 Kio (non représentatif de la taille ARM), hors surfaces et dépendances système.
- Captures produites par le renderer lui-même. GIF animé hôte : aucune mesure de fréquence ou consommation réelle.
- Aucun test matériel ou ARM/QEMU réalisé dans ce lot ; aucun accès aux services de production, aucun firmware, aucune fusion.

## Pour la contre-revue Claude

1. Vérifier la facilité de compilation du moteur sans Python côté tablette (musl ARMv5 et ARMv7 sans NEON). L'outil hôte de génération de police ne doit pas intégrer l'image de démarrage.
2. Proposer le contrat minimal d'adaptation framebuffer (format, pitch, orientation, synchronisation) et tactile selon les résultats de la sonde ; garder le moteur RGB565 indépendant.
3. Relire le périmètre PTT, les transitions déconnexion et expiration, les bornes du protocole et le marquage simulation. Ne pas considérer le prototype réseau comme sécurisé.
4. Si le premier boot réussit, remplacer la mire par l'écran statique de démonstration en RAM après qualification et autorisation nécessaires. Comparer temps de rendu / occupation RAM ; ne pas passer à l'écriture permanente.
5. Convenir des objectifs matériels mesurables : cadence modeste (hypothèse initiale 5–6 Hz uniquement sur les zones animées), rafraîchissement uniquement nécessaire et veille. La cadence reste ajustable et les animations doivent pouvoir être coupées.

Suite GPT : client natif borné, adaptateur framebuffer/evdev isolé, rendu partiel et qualification du transport sécurisé avec Claude ; décisions après revue et données matérielles.
