# Journal des versions — Écoute radiateurs

La version vient de `listener/ecoute-radiateurs.yaml` (`esphome: project: version`).
Chaque envoi sur `main` publie la version `v<version>` sur GitHub, avec le
fichier `manifest.json` que le module lit pour proposer la mise à jour.
Pour publier une nouvelle version : augmenter ce numéro et ajouter sa section ici.

## 0.13.1
- Correction : depuis la 0.13.0, changer le mode ou la consigne sur la page
  d'une pièce n'envoyait rien (erreur dans l'application, avant l'envoi au
  module). Tous les boutons de commande ont été vérifiés.

## 0.13.0
- **Présentation reprise du spa** (même feuille de style) : en-tête avec état et
  heure, menu Plus en groupes (Chauffage, Module, Assistance), pages avec bouton
  retour, la pièce s'ouvre en page complète (anneau, réglage, boost, réglages
  avancés, 24 h).
- **Affichage de l'accueil** (Plus) : nom affiché, **ordre des pièces**, pièces
  masquées, éléments affichés (résumé, mode de la maison, alertes). Enregistré
  dans le module, pour tous les téléphones.
- **Icône fenêtre** sur la tuile quand la détection est cochée pour la pièce ;
  bleue, tuile encadrée, quand une fenêtre ouverte est détectée.
- **Radiateur sans réponse** : après 10 min sans nouvelles (3 rapports
  manqués), tuile grisée « Sans nouvelles · 14 min », bandeau, et sur la page de
  la pièce valeurs grisées avec leur heure et bouton « Lui demander son état ».
  « Liaison perdue » en orange. Le capteur Home Assistant « radiateur muet »
  passe aussi à 10 min (au lieu de 30).
- **Dépannage protégé par le code 0000**, comme le spa, avec Verrouiller.
- **Références Touch E3 supprimées** : identifiant F1 et réglages radio retirés
  de l'application et de l'export, appairage uniquement comme les
  télécommandes, option des balises Touch E3 retirée.

## 0.12.0
- **Fonctions du radiateur** (Configurer la pièce) : détection fenêtre ouverte
  et limitation de puissance, à cocher seulement si le radiateur les prend en
  charge (décochées par défaut). Sans elles, le module envoie la trame courte de
  la télécommande simple. Le réglage global « Envoyer les réglages avancés »
  disparaît. Les réglages avancés des pièces repartent des valeurs par défaut.
- **Correction de la sonde** par pièce (−3 à +3 °C) : ajoutée à la température
  affichée, à l'historique, aux alertes et à Home Assistant. La régulation du
  radiateur n'est pas touchée.
- **Boost** (fiche de la pièce) : 30 min, 1 h ou 2 h à la température max de la
  pièce (mode 04 avec sa minuterie `5b 00 <min>`, comme la grosse
  télécommande), puis retour au mode d'avant. Arrêt possible à tout moment.
- Correction : « Configurer la pièce » et « Voir l'historique » depuis la fiche
  d'une pièce ouvraient une page vide.
- **Test de la sonde** (Tests et appairage) : envoie une température pièce
  fictive, pour savoir si le radiateur règle sur la température de son maître.

## 0.11.0
- **Appairage comme la télécommande Deco/Delta** (capture du 14/12/2026) : le
  module appelle une fois par seconde avec `<module> c6 d0000000 00 00` (au lieu
  des balises Touch E3, ignorées par le récepteur), accepte la demande du
  récepteur en 80 ms (`01 00`), l'accepte une seconde fois après sa
  confirmation, puis lui envoie aussitôt le rapport de la pièce (son dernier
  ordre, sinon confort). Les balises Touch E3 restent en option.

## 0.10.2
- Appairage : appels au format **D0 seulement** par défaut (comme les
  télécommandes Deco/Delta), une fois par seconde. Les appels au format Touch E3
  (F14F…) restent disponibles en option (Tests et appairage).

## 0.10.1
- Les envois complets du module se présentent comme la **télécommande
  bidirectionnelle** (`8e 0a 24 17`) et non plus comme la 5B ECOD
  (`8e 0a 24 5f`). Observé le 14/12/2026 : un récepteur appairé à la 5B ECOD
  (télécommande sans retour) n'envoie plus aucun rapport. Le module a besoin de
  ces rapports (température, état, confirmation des ordres). La limitation de
  puissance et la détection fenêtre ouverte restent envoyées.

## 0.10.0
- **Réglages avancés par pièce** (fiche de la pièce › Réglages avancés), comme
  la télécommande à réglages avancés (5B ECOD) :
  - **détection fenêtre ouverte** (oui par défaut) : envoyée au radiateur
    (champ `bb`, 81 = active, 80 = désactivée) ;
  - **limitation de puissance** 55, 70 ou 100 % : envoyée au radiateur (champ
    `e1 00 pp 00 00`) ;
  - **température max** (5,5 à 30 °C) : plafond de la consigne confort, appliqué
    par le module, comme la télécommande, qui ne la transmet pas.
- Les envois du module reprennent la trame complète de cette télécommande, à
  l'octet près (vérifié sur ses trames du 14/12/2026). Plus › Pièces › « Envoyer
  les réglages avancés » revient aux trames courtes de la télécommande simple.
- **Liaison perdue** : quand un radiateur passe à un rapport par minute (au
  lieu de toutes les 3 minutes), alerte dans l'Accueil et dans Home Assistant
  (« liaison perdue »), et le module lui renvoie aussitôt son état.
- L'écoute décode ces réglages : « limite de puissance 70 % », « détection
  fenêtre active ».
- Correction : supprimer une pièce décale aussi les températures et réglages
  des pièces suivantes.

## 0.9.2
- Liaison entretenue : intervalle **réglable** (Plus › Pièces : 5, 10, 15, 20,
  30 min ou jamais), **20 min par défaut** (un tiers du délai d'environ une
  heure observé), et chaque rapport est envoyé **2 fois** à 0,5 s d'intervalle,
  comme la télécommande.

## 0.9.1
- **Liaison entretenue** : comme la télécommande, le module envoie à chaque
  radiateur un rapport toutes les 4 minutes (même trame que le rapport
  périodique de la télécommande, sans demande de réponse), avec l'état voulu
  pour la pièce. Sans cela, le récepteur se mettait à clignoter vite (liaison
  perdue) au bout d'environ une heure sans consigne.

## 0.9.0
- « Réduit » devient **Eco**, partout (Accueil, écoute, Home Assistant).
- Chaque pièce garde **sa température pour chaque mode**, avec les règles de la
  télécommande : confort 5,5 à 30 °C ; eco 5,5 à 19 °C et au plus confort
  − 0,5 °C (baisser le confort fait suivre l'eco) ; hors gel 5 à 10 °C
  (7 °C par défaut). Pas de 0,5 °C. Choisir un mode envoie la température de la
  pièce pour ce mode ; +/− la modifie.
- **Mode de la maison** : Confort, Eco, Absence (= hors gel) ou Arrêt, chaque
  radiateur avec les températures de sa pièce.
- Une consigne changée ailleurs (sur le radiateur) met à jour la température de
  la pièce pour ce mode.
- **Fenêtre ouverte** : quand un radiateur passe de lui-même en hors gel alors
  que le module avait demandé confort ou eco, l'Accueil l'indique (alerte,
  pastille, fiche) ; il reviendra seul au mode précédent à la fermeture.

## 0.8.0
- Nom réseau du module : **http://lvi.local** (au lieu d'ecoute-radiateurs.local).
  Le Wi-Fi et les réglages sont conservés.
- Au démarrage, le module demande leur état à tous les radiateurs des pièces :
  l'Accueil est à jour en quelques secondes.
- Après chaque consigne, le module redemande l'état du radiateur 2 s plus tard :
  la fiche passe à « confirmé » tout de suite, sans attendre son rapport des
  3 minutes.
- Flamme et « chauffent » d'après l'indicateur de chauffe envoyé par le
  radiateur (Deco/Delta).
- Tests de liaison : émetteur et récepteur se choisissent dans la liste des
  appareils connus (module, radiateurs des pièces, appareils entendus), ou en
  saisissant un identifiant.
- Écoute : corrigé, une même trame pouvait apparaître plusieurs fois.

## 0.7.0
- **Pilotage depuis l'Accueil** : dans la fiche d'une pièce, mode (confort,
  réduit, hors gel, arrêt) et consigne au demi-degré, envoyés au radiateur par le
  module (comme sa télécommande). La fiche indique « en attente » puis
  « confirmé par le radiateur ».
- **Mode de la maison** : confort, réduit (16 °C), absence (hors gel 7 °C) ou
  arrêt, envoyé à tous les radiateurs, l'un après l'autre.
- Radiateurs Deco/Delta : température de leur sonde, consigne et mode lus dans
  leurs rapports (toutes les 3 minutes) ; chauffe calculée par leur compteur de
  temps de chauffe ; la valeur aberrante du premier rapport est ignorée.
- **Mise à jour comme le spa** : « Nouvelle version disponible » avec ses
  nouveautés, installation automatique (activée par défaut, réglable) et
  « Revenir à une autre version » (installer une version antérieure désactive
  l'installation automatique).
- L'émission est autorisée par défaut, et le choix fait dans l'application est
  conservé au redémarrage.
- L'identifiant du module est affiché tel que les radiateurs le voient
  (D0…), et le module apparaît dans « Appareils », où on peut le nommer.

## 0.6.2
- Appairage : le message de réussite donne le nom du récepteur (« Chambre
  Rouge ») et l'identité de télécommande prise par le module.

## 0.6.1
- Mise à jour en ligne : tampon de réception porté à 8 Ko, car GitHub envoie un
  en-tête de plus de 4 Ko qui aurait pu faire échouer la vérification.

## 0.6.0
- Mise à jour en ligne : le module vérifie sur GitHub toutes les 6 heures si une
  nouvelle version est publiée. Plus › Mise à jour affiche la version disponible,
  « Rechercher une mise à jour » et « Installer » (téléchargement en HTTPS,
  certificat vérifié, empreinte contrôlée). L'envoi d'un fichier reste possible.
- Home Assistant (MQTT) : une entité « Firmware » signale les mises à jour.
- Versions numérotées (v0.6.0…) au lieu de « ecoute-N ».
- Écoute : les trames émises par le module (appairage, tests) apparaissent dans
  la fenêtre et l'export (« ÉMIS par le module »), avec l'identifiant du module,
  l'état de l'émission et le résultat du dernier test en tête d'export.

## 0.5.0
- Test « Envoyer une consigne » (confort, réduit, hors gel) : la trame est
  construite comme celle de la télécommande, validée octet pour octet sur une
  vraie trame.
- Appairage des récepteurs Deco/Delta (liaison à sens unique) : la demande
  adressée à l'identifiant d0 du module est acceptée.

## 0.4.1
- Home Assistant : mode, puissance et dernière nouvelle de chaque pièce en
  attributs MQTT (carte chauffage-card).

## 0.4.0
- Mot de passe, heure Internet, historique conservé en mémoire, alertes, MQTT
  chiffré vers Home Assistant.
