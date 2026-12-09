# Écoute des radiateurs LVI / Purmo (868 MHz)

Firmware d'essai pour ESP32 + CC1101. Il sert à répondre à deux questions
avant d'écrire le pilotage :

1. **Entend-on les télécommandes TempCo RF Control et les récepteurs des
   radiateurs (Epok, Tamari, Delta…) ?** Si oui, qui parle à qui, et avec
   quel format de trame.
2. **Peut-on joindre un récepteur depuis l'ESP32 ?** Il répond ou il réagit.

Il fonctionne seul, sans Home Assistant : tout se fait dans son interface web.
Le code est dans `components/tempco_probe/` et la configuration dans
`listener/ecoute-radiateurs.yaml`. Le protocole connu de la Touch E3 est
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
   « Écoute radiateurs » et téléchargez `ecoute-radiateurs-installation.bin`.
2. Sur un ordinateur avec **Chrome ou Edge**, ouvrez https://web.esphome.io,
   branchez l'ESP32 en USB, cliquez **Connect**, puis **Install** et choisissez
   le fichier.
3. Toujours sur web.esphome.io, cliquez **Configure Wi-Fi** et choisissez votre
   réseau. À défaut, l'ESP32 crée le point d'accès **Ecoute-Radiateurs** :
   connectez-vous-y depuis un téléphone et choisissez le réseau.
4. Ouvrez http://ecoute-radiateurs.local (ou son adresse IP, visible sur votre
   box). Le journal s'affiche en bas de la page.

Les versions suivantes s'installent depuis cette page, avec
`ecoute-radiateurs-mise-a-jour.bin`, sans câble.

## Les essais

### Essai 1 : écouter (n'émet rien)

1. Notez l'heure, puis sur **une** télécommande : changez la consigne, puis le
   mode (confort, réduit, hors gel). Attendez 10 s entre chaque action.
2. Regardez **Appareils entendus** et **Dernière trame**, et le journal.

Ce que vous pouvez voir :

- `F1xxxxxx -> F1yyyyyy consigne envoyée [45] : consigne 19,0 °C (confort)` :
  même format que la Touch E3. Le reste du projet sera largement réutilisable.
- `trame d'un autre format` : quelque chose émet, mais pas au format E3.
  Copiez le journal.
- Rien du tout : passez à l'essai 2.

Laissez ensuite tourner 15 minutes sans toucher à rien. Des trames
`rapport d'état [df]` qui arrivent seules veulent dire que **le récepteur émet
de lui-même**, et donc qu'on pourra lire la température du radiateur.

### Essai 2 : autres réglages radio (n'émet rien)

Si rien n'est entendu, changez **Réglage radio** et refaites l'essai 1 avec
chaque réglage. Désactivez aussi **Filtre CRC radio** : des trames abîmées
apparaissent alors, preuve qu'il y a au moins quelque chose sur la fréquence.

### Essai 3 : identifier chaque radiateur (n'émet rien)

Une télécommande après l'autre, changez la consigne et notez l'heure. Chaque
paire « émetteur -> récepteur » qui apparaît correspond à une pièce. Le bouton
**Écrire le récapitulatif dans le journal** liste tout ce qui a été entendu.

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

## Envoyer les résultats

Copiez le journal de la page web (ou faites des captures), avec les heures et
les actions notées. Retirez le nom de votre réseau Wi-Fi s'il apparaît.
