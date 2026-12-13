# Chauffage LVI / Purmo (868 MHz) : application et écoute radio

Firmware pour ESP32 + CC1101, avec sa propre application web :

- **Accueil** : la maison (température moyenne, radiateurs qui chauffent,
  puissance) et une carte par pièce. Touchez une pièce pour sa fiche.
- **Historique** : courbes par pièce sur 24 h, 48 h ou 7 jours, temps de
  chauffe et énergie estimée (d'après la puissance saisie pour chaque pièce).
- **Plus** : pièces et radiateurs, réseau Wi-Fi, mise à jour, Home Assistant,
  module, application, et **Dépannage** (écoute radio, appareils entendus,
  tests de liaison).

Le **pilotage** (modes, consignes, programmes) n'est pas encore actif : il
viendra une fois la liaison radio validée avec les essais ci-dessous. Les
températures, consignes et puissances affichées viennent de ce que les
radiateurs et les télécommandes émettent. L'historique est daté par l'heure
Internet (NTP) et gardé en mémoire flash : sauvegarde toutes les 30 min et
avant un redémarrage (au pire 30 min perdues sur une coupure de courant).

Le Dépannage sert à répondre à deux questions avant d'écrire le pilotage :

1. **Entend-on les télécommandes TempCo RF Control et les récepteurs des
   radiateurs (Epok, Tamari, Delta…) ?** Si oui, qui parle à qui, et avec
   quel format de trame.
2. **Peut-on joindre un récepteur depuis l'ESP32 ?** Il répond ou il réagit.

Il fonctionne seul, sans Home Assistant. Le code est dans
`components/tempco_probe/` (l'application : `app.html`) et la configuration
dans `listener/ecoute-radiateurs.yaml`. Le protocole connu de la Touch E3 est
décrit dans [PROTOCOL.md](PROTOCOL.md).

## Matériel

| Pièce | Remarque |
|---|---|
| ESP32 DevKitC V4 (WROOM-32U, USB-C) | Le même que pour le spa. La version **32U** n'a pas d'antenne Wi-Fi intégrée : il lui faut son **antenne 2,4 GHz** sur le connecteur IPEX. |
| Module **CC1101 868 MHz** | Vérifiez « 868 MHz » dans l'annonce : beaucoup sont en 433 MHz et entendent mal en 868. Préférez un module à **connecteur SMA** avec son antenne 868 MHz. |
| Antenne 868 MHz | Celle du module SMA, ou un fil rigide de 8,2 cm (quart d'onde) soudé sur ANT. |
| 7 fils Dupont femelle-femelle | |
| Chargeur USB-C 5 V | |

## Câblage

| CC1101 | ESP32 DevKitC |
|---|---|
| VCC | **3V3** (jamais 5V) |
| GND | GND |
| MOSI | GPIO23 |
| SCLK (SCK) | GPIO18 |
| MISO | GPIO19 |
| GDO0 | GPIO4 |
| CSN (CS) | GPIO5 |
| GDO2 | rien |

Placez le boîtier en hauteur (environ 1,5 m), antenne verticale, à quelques
mètres d'un radiateur et de sa télécommande pour les premiers essais.

## Installation

1. Dans le dépôt GitHub, onglet **Releases**, prenez la dernière version
   « Écoute radiateurs » (v0.6.0 ou plus) et téléchargez `ecoute-radiateurs-installation.bin`.
2. Sur un ordinateur avec **Chrome ou Edge**, ouvrez https://web.esphome.io,
   branchez l'ESP32 en USB, cliquez **Connect**, puis **Install** et choisissez
   le fichier.
3. Toujours sur web.esphome.io, cliquez **Configure Wi-Fi** et choisissez votre
   réseau. À défaut, l'ESP32 crée le point d'accès **Ecoute-Radiateurs** :
   connectez-vous-y depuis un téléphone et choisissez le réseau.
4. Ouvrez http://ecoute-radiateurs.local (ou son adresse IP, visible sur votre
   box). Ajoutez la page à l'écran d'accueil du téléphone pour l'ouvrir comme
   une application.

Les versions suivantes s'installent sans câble, dans **Plus › Mise à jour**.
Le module vérifie sur GitHub toutes les 6 heures si une version plus récente est
publiée ; « Rechercher une mise à jour » le fait tout de suite, puis
« Installer » la télécharge (HTTPS, empreinte contrôlée) et redémarre le module.
Sans accès à GitHub, on peut toujours envoyer le fichier
`ecoute-radiateurs-mise-a-jour.bin` depuis la même page. Les nouveautés de chaque
version sont dans `CHANGELOG.md`.

## Première mise en route : le mot de passe

Le module n'a **aucun mot de passe à l'installation**. Avant tout, dans
**Plus › Sécurité**, choisissez-en un (8 à 32 caractères). Il protège
l'application, ses réglages et la mise à jour du firmware ; le navigateur le
demande une fois, avec l'utilisateur **admin**. Le firmware n'a ni API ESPHome
ni mise à jour réseau ESPHome : rien d'autre n'écoute sur le réseau.

N'exposez jamais le module directement sur Internet (pas de redirection de
port) : pour Home Assistant, c'est lui qui se connecte (MQTT ci-dessous).

## Home Assistant par MQTT chiffré (TLS)

Le module se connecte lui-même au serveur MQTT de la résidence principale :
rien à ouvrir dans la box de la résidence secondaire.

Côté résidence principale :

1. Un serveur MQTT joignable depuis Internet **en TLS** (port 8883), par
   exemple le module complémentaire Mosquitto de Home Assistant, avec un
   **certificat d'une autorité reconnue** (Let's Encrypt) pour un nom de
   domaine à vous (DuckDNS ou autre). Le module vérifie le certificat avec les
   autorités publiques : un certificat auto-signé est refusé.
2. Un utilisateur MQTT dédié au module.
3. L'intégration MQTT de Home Assistant, avec la découverte activée (par
   défaut).

Côté module, **Plus › Home Assistant** : activer, adresse, port, utilisateur,
mot de passe, puis « Enregistrer et redémarrer ». Home Assistant reçoit alors
un appareil « Chauffage maison » avec, pour chaque pièce : température,
consigne, chauffe (%), « radiateur muet » et « température basse ». Si le
module se coupe, ses entités passent « indisponible » (message de dernière
volonté MQTT) : c'est l'alerte « module hors ligne ». Une automatisation Home
Assistant peut vous notifier sur chacune.

## Alertes

**Plus › Alertes** : seuil de température basse (5 °C par défaut). « Radiateur
muet » : aucune nouvelle d'un radiateur depuis 30 min (ils émettent toutes les
2,5 à 4 min). Les alertes s'affichent sur l'Accueil et dans Home Assistant.

## Les essais (Plus › Dépannage)

### Essai 1 : écouter (n'émet rien)

1. Notez l'heure, puis sur **une** télécommande : changez la consigne, puis le
   mode (confort, réduit, hors gel). Attendez 10 s entre chaque action.
2. Regardez la **fenêtre d'écoute**. Ajoutez un **repère** (✎) à chaque action :
   il apparaît à sa place dans la fenêtre et dans l'export.

Ce que vous pouvez voir :

- `F1xxxxxx -> F1yyyyyy consigne envoyée [45] : consigne 19,0 °C (confort)` :
  même format que la Touch E3. Le reste du projet sera largement réutilisable.
- `trame d'un autre format` : quelque chose émet, mais pas au format E3.
  Exportez la fenêtre d'écoute.
- Rien du tout : passez à l'essai 2.

Laissez ensuite tourner 15 minutes sans toucher à rien. Des trames
`rapport d'état [df]` qui arrivent seules veulent dire que **le récepteur émet
de lui-même**, et donc qu'on pourra lire la température du radiateur.

### Essai 2 : autres réglages radio (n'émet rien)

Si rien n'est entendu, changez **Réglage radio** et refaites l'essai 1 avec
chaque réglage. Désactivez aussi **Filtre CRC radio** : des trames abîmées
apparaissent alors, preuve qu'il y a au moins quelque chose sur la fréquence.

### Essai 3 : identifier chaque radiateur (n'émet rien)

Une télécommande après l'autre, changez la consigne et ajoutez un repère.
Chaque paire « télécommande -> récepteur » correspond à une pièce. Dans
l'onglet **Appareils**, **Nommer** donne un nom à un appareil, et **Créer une
pièce** crée la pièce avec ce radiateur et sa télécommande : il reste à saisir
la puissance du radiateur.

### Essai 4 : joindre un récepteur (émet)

À faire sur un seul radiateur, après les essais 1 et 3.

1. **ID émetteur** et **ID récepteur** sont remplis automatiquement au premier
   échange entendu. Sinon, utilisez **Reprendre les IDs du dernier échange**,
   ou saisissez-les (8 caractères, par exemple `F14F8B6C`).
2. Activez **Autoriser l'émission**.
3. **Tester : interroger le récepteur** : l'ESP32 envoie une « demande de
   rapport » au récepteur, au nom de sa télécommande, une fois par seconde
   pendant 5 s. Il ne change aucun réglage.
   - **Interrogation réussie** : le récepteur répond. On peut le piloter et
     lire sa température sans toucher à l'appairage.
   - **Aucune réponse** : le récepteur n'écoute peut-être qu'en sens unique.
4. **Tester : rejouer la dernière trame** : l'ESP32 renvoie, à l'identique, la
   dernière trame de la télécommande vers ce récepteur. C'est la consigne déjà
   en place, donc rien ne change ; regardez seulement si le radiateur réagit
   (voyant) ou si une réponse radio arrive.
5. Désactivez **Autoriser l'émission**. Elle se désactive aussi à chaque
   redémarrage.

Ces essais ne modifient ni l'appairage ni les télécommandes.

### Essai 5 : appairer un radiateur au module (émet, change l'appairage)

L'Epok fait partie des radiateurs compatibles Touch E3 : son récepteur peut
être appairé directement à une centrale. Le module se fait passer pour une
Touch E3, comme le projet d'origine avec ses Yali Digital (procédure décrite
dans [PROTOCOL.md](PROTOCOL.md#pairing)).

Dans **Plus › Dépannage › Tests et appairage** :

1. Activez **Autoriser l'émission**.
2. Touchez **Lancer l'appairage** : le module appelle une fois par seconde
   pendant 2 min, avec son propre identifiant (affiché, dans la plage `F14F…`
   de la Touch E3).
3. Sur le récepteur du radiateur, maintenez le bouton 5 s : le voyant
   clignote orange.
4. « Appairage réussi » s'affiche au premier rapport du radiateur. Touchez
   **Créer la pièce avec ce radiateur**, puis saisissez sa puissance.

Le module corrige tout seul l'écart de fréquence de son CC1101 à partir des
trames entendues (affiché sous « Correction de fréquence »). Faites le premier
essai avec le module à 1 ou 2 m du radiateur.

Après l'appairage, la télécommande ne pilote plus ce radiateur. Pour revenir
en arrière : récepteur, bouton 5 s (voyant orange) ; télécommande, OK 10 s,
« + » jusqu'à « rF INI », OK.

**Le pilotage depuis l'application n'est pas encore actif** : une fois appairé,
le radiateur garde ses derniers réglages et continue de se réguler seul, et
l'application affiche ce qu'il renvoie (température, consigne, chauffe).

**Tester un récepteur démonté** : il se branche sur le 230 V. Ne l'alimentez
que dans son boîtier fermé, avec un câble et une prise adaptés, et faites
réaliser le branchement par une personne compétente si vous avez un doute.

## Envoyer les résultats

Dans la fenêtre d'écoute : **Copier**, **Exporter** (fichier texte) ou
**Partager** (menu de partage du téléphone). Le fichier contient les appareils,
les pièces, chaque trame et vos repères. Le module garde les 400 dernières
trames depuis son démarrage : en ouvrant la page, on les récupère toutes.
