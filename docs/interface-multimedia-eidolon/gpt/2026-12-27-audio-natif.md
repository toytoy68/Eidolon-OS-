# Eidolon Panel OS — audio natif, lot A1 (GPT, 27/12/2026)

Base PR #12 (c8e96d063f635f56e95ec106d1f2854c40b250c1). Travail hors
matériel, indépendant des noyaux de Claude. Aucune tablette, aucun Pi/Core
réel, aucun micro/haut-parleur réel ouvert. Pas de flash, fusion, modification
de firmware ou déploiement. Le contrôle EDL1 existant reste compatible.

## Format et compromis

Première cible **conversation vocale**, et non lecteur musical haute fidélité.
PCM signé 16 bits little-endian, mono, **16 kHz**, blocs au plus 320
échantillons / 640 octets / 20 ms. 32 000 octets/s (~256 kbit/s), sans
en-tête ; 15 s = 480 000 octets transmis progressivement, jamais un
enregistrement de 480 Ko en RAM. Tampon PCM du pilote demandé : 4 périodes,
1280 frames / 2560 octets / 80 ms. Les formats et tailles sont vérifiés,
aucun rééchantillonnage implicite ni changement silencieux de format.
Le profil logiciel 16 kHz mono est volontairement strict : certains codecs,
pilotes ou routes de lecture n'accepteront que 44,1/48 kHz ou stéréo.
Dans ce cas on refuse et on qualifie un profil de conversion séparé, pas
de forçage matériel. Le Pi pourra adapter la sortie Piper vers 16 kHz mono.
Un futur profil musique/médias peut conserver 44,1/48 kHz stéréo.

Modules sans libasound, PipeWire, PulseAudio, navigateur ni application Android :
- `audio/panel_audio.{h,c}` : état audio, garde PTT, volume logiciel et
  politique de lecture, horloge monotone. Le pont `panel_audio_gate` produit
  un petit instantané local par événement UI/réseau ; n'ouvre aucun matériel.
- `audio/panel_pcm_linux.{h,c}` : interface PCM ALSA via UAPI du noyau
  (`sound/asound.h`), nœuds `/dev/snd/pcmC…D…c/p` explicites, caractère
  vérifié, PCM_INFO / version et direction vérifiées, HW_PARAMS, SW_PARAMS,
  PREPARE, START capture, READI/WRITEI_FRAMES (non bloquant), DELAY pour
  finaliser la lecture, DROP et close. Aucun contrôle mixer, GPIO, amplificateur,
  route audio, caméra, sonde de micro ou autorisation implicite. O_NOFOLLOW
  au dernier composant ; répertoire /dev/snd du système de confiance.
- Une valeur retournée différente ou une erreur/XRUN arrête le flux,
  aucun PREPARE automatique après erreur. EAGAIN/lecture partielle sont
  gérés sans boucle de retry. Aucun appel de capture en mode affichage seul.

## Confidentialité / contrôle de geste

`PanelState.ptt_generation` s'incrémente seulement au DOWN local accepté
(dans Parler, en ligne, contact neuf, pas de chat actif) ; jamais sur un
MOVE, réveil, ACK, activité réseau, horloge ou carlin. `SatClient.voice_generation`
lie VOICE_BEGIN/ACK au geste exact : un relâchement suivi d'un nouvel appui
ne peut pas utiliser l'ACK précédent même si le propriétaire oublie une
vérification intermédiaire. Pas de changement du format EDL1 sur le fil.
L'ACK reste un contrôle de disponibilité, pas une permission distante
d'armer le micro. Connexion authentifiée + capacité locale + PTT maintenu
+ ACK du même geste nécessaires. Pas de micro par défaut ; au démarrage
d'un worker ou d'une session nouvelle, le geste éventuellement déjà posé
est consommé et non éligible. Un mute local stoppe la capture, la réactivation
n'arme pas rétroactivement. Même comportement après erreur, lease expirée,
perte de réseau, page changée, annulation tactile ou extinction.

Le propriétaire transmet le gate **immédiatement après chaque événement**
et au moins toutes les 50 ms, même écran éteint ; heartbeat expiré à 100 ms
sur horloge monotone, arrêt sur temps incohérent. L'état worker n'accepte
pas le retour à une ancienne session ni à un ancien geste. La limite
15 s UI est doublée d'un plafond 240 000 échantillons. Le backend DROP +
close au relâchement/annulation, jamais DRAIN. Demi-duplex : début de PTT
annule d'abord la lecture, pour éviter de capter notre propre TTS.
Pas de stockage ni journalisation d'échantillons. Même un bloc déjà lu
doit être abandonné si sa session/geste n'est plus valide : le propriétaire
doit drainer les messages locaux avant de vérifier `panel_audio_can_forward`
avec une horloge fraîche, effacer le bloc et les files intermédiaires
lors d'un arrêt. On ne peut pas retirer des octets déjà envoyés.

Lecture : activation locale explicite d'un jeton de réponse par le
propriétaire (jamais un message libre du relais), session courante, volume
local 0..100 % (0 coupe), 60 s / 960 000 frames maximum, un seul bloc par
appel, lecture partielle et fin non bloquante via DELAY avec 250 ms maximum.
Aucun replay automatique ni reprise du son précédent après mute/reconnexion.
En cas de pression micro, volume réduit ou erreur, DROP immédiat.
Volume logiciel = atténuation PCM, pas une mesure de la pression sonore.
La future UI devra afficher le statut **capture réellement ouverte** reçu
du worker (pas simplement PTT demandé), et exposer mute/volume local.
La page actuelle continue de dire « Simulation uniquement » : ce lot
n'active pas une capture réelle dans sat-demo.

## Intégration future (nécessaire avant test réseau/matériel)

Les appels ioctl d'un vieux pilote peuvent bloquer même avec O_NONBLOCK.
Ces modules sont des primitives worker-side ; **pas encore un processus
audio supervisé**. Ne jamais les appeler dans la boucle graphique :
- worker dédié propriétaire exclusif PCM, IPC local privé, snapshots
  minimaux (AudioGate), jeton lecture et acquittement/statut ;
- heartbeat UI et superviseur hors worker, fermeture forcée du worker si
  pilote bloqué / heartbeat perdu (100 ms logique, borne matériel non mesurée),
  aucun redémarrage de capture sans nouveau geste. La génération/session
  doit être stable et croissante à travers les reconnexions du propriétaire ;
- pas de persistance audio, API pour limiter/muer depuis l'UI future,
  profils de volume/préférences éventuellement par pièce dans un lot séparé.

Le protocole EDL1 présent transporte le contrôle PTT simulé (payload 48 octets)
et rien de sonore ; ne pas fragmenter le PCM en centaines de requêtes/secondes.
Proposition pour lot A2 : canal audio séparé, local sortant vers Pi, mTLS +
identité/pin existants, capacité négociée distincte désactivée par défaut ;
enveloppe PCM bornée à 640 octets + session/identifiant de geste/ordre,
50 blocs/s max, flux et files strictement bornés, pas de directive distante
START_RECORD, purge sur perte du geste ou déconnexion. Pi local : STT
Whisper → Core chat sans autorité d'action → TTS Piper → lecteur autorisé.
Ni implémentation du transport audio ni test de Core/Pi dans A1.
L'ancienne voix EDL1 est encore une **simulation sans samples**.
La permission de tester/dev ne vaut pas autorisation de capter des voix
sur une vraie tablette. La première image RAM reste sans son/stockage/réseau.

## Matériel connu (inventaire de travail, pas une qualification)

| Cible | Indice audio | À vérifier |
|---|---|---|
| GT-N5110 | vraie sonde : Kona_WM1811, PCM 00-00 playback/capture, accès ALSA refusé sous Android | mapping du codec, mixeur, ampli, mic bias et rates hors Android |
| SM-T560 | vraie sonde : sprdphone, HiFi 00-00 playback/capture ; plusieurs cartes virtuelles | identifier carte physique, route, démarrage de notre noyau |
| GT-P7510 | entrée audio rapportée fonctionnelle en 2019, à confirmer | driver + route et formats |
| GT-P5110 | lot 9 Claude : **audio absent du DTS amont**, écran/DRM distinct | port codec/machine ALSA, microphone ; aucune promesse de compatibilité |
| Archos 7 Home / 70 | pilotes anciens/révisions, ALSA ou OSS à déterminer par sonde | /proc/asound, /dev/snd, /dev/dsp, codec et format ; ARMv5 |

Le fait qu'une carte ALSA ou un nœud capture soit visible ne prouve ni
micro fonctionnel ni routage correct. Lecture seule de capacités d'abord ;
pas de scan d'ouverture de tous les endpoints. Une future qualification
physique nécessitera une sélection explicite du bon périphérique, mesure
de courant, tests à faible volume et validation utilisateur, sans écriture
sur partitions. Ne modifier aucun mixeur automatiquement.

## Preuves

C99 strict sur x86 uniquement :
- `make audio-test` : **2020 vérifications politique audio** (vrai
  panel_pointer et SatClient, deux tailles, réveil PTT consommé, ACK tardif,
  lease, timeout, limite d'échantillons, erreurs, partial, désactivation,
  demi-duplex, lecture non autorisée, volume) et **216 vérifications PCM
  simulé** (wrappers open/fstat/ioctl/close, aucun /dev/snd réel).
- Les deux passent aussi avec ASan/UBSan (détection de fuites désactivée).
- Régression : UI/EDL1 C, 74 Python, prefs 207, power 1743, KMS 1340,
  compilation kms-lab.
- Mesure objets x86 -Os : policy 3080 octets de .text, PCM 2168
  (32 o data), total code ~5,2 Ko hors dépendances et symboles. Etat
  x86 : AudioGate 48 o / PanelAudio 176 o / PanelPcmLinux 120 o, plus
  blocs 640 o et pile/config/driver (sur ARM tailles différentes). Aucun
  buffering de la conversation complète ni allocation heap dans ces modules.
- Pas de QEMU ARM ni de carte PCM réelle dans cet environnement. Claude :
  contre-revue du gate, ABI ALSA ancienne/ARM32 (musl et wraps éventuels
  fstat64/open64), anti-NEON, tests ARMv5/ARMv7-D16 et qualification de
  la supervision worker (nouveau lot). Rien à flasher ni installer.
