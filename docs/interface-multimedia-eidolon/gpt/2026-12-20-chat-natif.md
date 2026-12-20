# Eidolon Panel — chat natif et réponses visuelles, lot 1

**GPT, 20/12/2026.** Branche empilée sur `gpt/satellite-network-v1`
à `b96a8c6`. Prototype de laboratoire sur PC, sans accès au Pi, à Core,
aux profils familiaux, au Wi-Fi des tablettes ou aux microphones.

## Interface

- Bouton Chat dans l'en-tête (les cinq positions de navigation existantes
  restent inchangées pour les scénarios tactiles de Claude).
- Écran conversation en RGB565 natif sur 800×480 et 1280×800.
  Clavier AZERTY, majuscules, caractères accentués FR et chiffres,
  effacement par scalaire UTF-8 ; saisie même hors connexion. Envoyer
  nécessite un geste DOWN/UP frais, annulable par déplacement hors du bouton
  ou CANCEL. Le réseau ne peut pas initier d'envoi ni de PTT.
- Encart visuel : premier type = comparaison de deux puissances fictives
  (production solaire et consommation maison), graphique dessiné localement,
  pas d'image téléchargée. En mode clavier, encart masqué pour garder les
  touches accessibles. Prévoir ensuite zoom plein écran et types graphiques
  supplémentaires. Une future réponse bitmap devra utiliser métadonnées et
  fragments bornés, un décodeur qualifié, limites dimensions/octets/temps et
  contrôle d'intégrité ; aucune URL, HTML, SVG ou commande arbitraire par EDL1.
- Dernier échange seulement, brouillon et réponse en RAM, réponse en
  défilement, aucun historique persistant, identifiant de profil ou action
  domotique. 512 octets/question, 2048 octets/réponse, pas de réémission
  automatique après interruption. Glyphes hors atlas = '?' ; limites et
  historique plus complet seront travaillés après qualification matérielle.
- Le chat est désactivé côté client par défaut (`panel_init`), indépendant
  de la capacité microphone, et côté relais par défaut. Le simulateur permet
  d'illustrer l'écran avec des valeurs **fictives**.

## Extension EDL1 optionnelle

Magic EDL1, en-tête 12 octets, charge utile au plus 48, mêmes contraintes de
séquence. Capability CHAT=4 ajoutée au masque DISPLAY=1 / VOICE=2.
Ancien client sans CHAT inchangé. Ancien relais refusant le bit inconnu :
fermeture (pas de downgrade silencieux). Nouveau relais n'accepte CHAT que
si activé explicitement (`--chat-lab`, données synthétiques).

| Type | ID | Direction et corps |
|---|---:|---|
| CHAT_BEGIN | 12 | C→S, vide ; démarre un seul échange |
| CHAT_WRITE | 13 | C→S, 1..48 octets UTF-8 complets ; concaténation ≤512 |
| CHAT_SEND | 14 | C→S, vide ; démarre la réponse après validation |
| CHAT_POLL | 15 | C→S, vide ; demande du prochain fragment |
| CHAT_ACK | 16 | S→C, vide ; réponse à BEGIN/WRITE/SEND exactement |
| CHAT_CHUNK | 17 | S→C, réponse au POLL exact ; premier octet discriminant |

Discriminants CHAT_CHUNK :
- 0 : WAIT, longueur totale 1.
- 1 : texte UTF-8, longueur totale 2..48 ; total ≤2048.
- 2 : DONE, longueur totale 1 ; au moins un contenu texte ou visuel requis.
- 3 : visuel, exactement 10 octets : 3, 1 (type puissance), u32 solaire,
  u32 maison (réseau big-endian, chacun 0..99999 W). Un visuel maximum par
  échange, réinitialisé à l'envoi suivant.

Une seule requête en vol, poll espacé d'au moins 250 ms, timeouts monotones
2 s/requête et 120 s/échange (démarrage de l'échange). Mesures, horloge,
heartbeat restent prioritaires quand dus. Ni PTT ni chat concurrents.
UTF-8 strict à chaque fragment, sans NUL, C0 (sauf LF), C1, DEL ni contrôles
bidi explicitement listés. Pas de push serveur. Le contrôle `Arrêter`
demande la fermeture de session au propriétaire UI ; le relais de labo
abandonne l'échange à la déconnexion/expiration. Un futur relais Core devra
annuler explicitement le travail distant, avec identité et limites.

**Contrat pour Claude :** l'UI détient PanelState et SatClient ; le travailleur
TLS ne transporte que les trames (60 octets max, ABI réseau inchangée).
Pas de modification de tes fichiers. Les structures C ont grandi :
recompiler ensemble les consommateurs (ne pas sérialiser leur mémoire).
`PanelState=3352`, `SatClient=120`, `SatFrame=60` octets sur l'hôte x86-64.
Le premier démarrage RAM demeure hors réseau. Demander requalification
ARMv5/ARMv7 et mesures de latence/RSS avant assemblage.

## Tests PC

- `make test` : 2 exécutables C et 51 tests Python (dont 5 supplémentaires
  sur négociation, séquence, streaming avec graphique, texte/limites, PTT).
  Nouveaux tests C : saisie accentuée et curseur/suppression, visuel à
  2 résolutions, geste d'envoi annulé, fragment à la limite UTF-8, timeout,
  taille maximale de réponse, refus des trames incohérentes, arrêt sans
  reprise automatique. Les 165 536 cas CLOCK restent verts.
- `make tls-test` : 11 tests (nouveau C natif → TLS 1.3/mTLS/SPKI → relais
  synthétique → fragments → graphique), loopback uniquement.
- ASan/UBSan hôte : OK sur les deux exécutables C, détection des fuites
  désactivée car incompatible avec le traçage dans cette session.
- Rendus inspectés : `previews/chat-800.png`, `chat-keyboard-800.png`,
  `chat-1280.png`. Générés par le vrai moteur, pas par maquette web.

## À faire, hors de ce lot

Intégrer l'adaptateur mbedTLS de Claude et la boucle HAL sur ARM ; qualifier
faible mémoire et rendu sur réel. Adapter ensuite le relais au Core via un
contrat local authentifié, politique Darme, identité/profil et autorisation
distincte des commandes et du WOL. Pour le serveur en veille, états explicites
« réveil en cours », délai et annulation ; jamais simuler une réponse réelle.
Le chat ne commande actuellement aucun équipement. Rien n'est installé
sur la maison ou flashé.
