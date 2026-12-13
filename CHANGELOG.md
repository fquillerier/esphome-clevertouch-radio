# Journal des versions — Écoute radiateurs

La version vient de `listener/ecoute-radiateurs.yaml` (`esphome: project: version`).
Chaque envoi sur `main` publie la version `v<version>` sur GitHub, avec le
fichier `manifest.json` que le module lit pour proposer la mise à jour.
Pour publier une nouvelle version : augmenter ce numéro et ajouter sa section ici.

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
