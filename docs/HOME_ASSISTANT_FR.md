# Home Assistant : tableau de bord et alertes

Dans `homeassistant/` :

- `chauffage-card.js` : une carte qui reprend le design de l'application du
  module (Accueil, Historique, Plus, fiche d'une pièce, thème clair ou sombre
  selon Home Assistant). Sans HACS.
- `tableau-de-bord-chauffage.yaml` : le tableau de bord « Chauffage » qui
  affiche cette carte en pleine page, pour Meschers.
- `automatisation-alertes-chauffage.yaml` : une notification sur le téléphone
  quand une alerte dure 5 min, quand le module est hors ligne depuis 10 min, et
  quand il revient.

## Installer la carte

1. Copier `chauffage-card.js` dans `/config/www/` (créer le dossier s'il
   n'existe pas ; avec l'extension File editor ou Samba).
2. Paramètres › Tableaux de bord › ⋮ › Ressources › Ajouter une ressource :
   `/local/chauffage-card.js`, type « Module JavaScript ». (Le menu
   Ressources n'apparaît qu'avec le mode avancé activé dans votre profil.)
3. Paramètres › Tableaux de bord › Ajouter un tableau de bord › « Nouveau
   tableau de bord à partir de zéro », nom « Chauffage ».
4. Ouvrir ce tableau de bord, ⋮ › Modifier › ⋮ › Éditeur de configuration
   brute, coller `tableau-de-bord-chauffage.yaml`, enregistrer.
5. Après une mise à jour du fichier : recharger la page en vidant le cache
   (sur l'application mobile : Paramètres de l'appli › Débogage › Vider le
   cache du frontend).

## Ce qu'il faut adapter

**Les prises.** Chaque pièce peut avoir `prise:`, l'entité de la prise Tuya
qui alimente son radiateur (Outils de développement › États, filtre
« switch. »). Elle sert à l'interrupteur « Prise du radiateur » de la fiche
d'une pièce et à l'onglet Plus. Couper la prise demande une confirmation.

**Les pièces.** La carte déduit les entités du nom de la pièce, sans accents
ni espaces, et du préfixe `chauffage_maison` (le nom de l'appareil MQTT,
« Chauffage maison », réglé dans Plus › Module de l'application) :

| Pièce | Température |
|---|---|
| Salle de bain | `sensor.chauffage_maison_salle_de_bain_temperature` |
| Chambre verte | `sensor.chauffage_maison_chambre_verte_temperature` |

Puis `_consigne`, `_chauffe`, `_radiateur_muet`, `_temperature_basse`. Les noms
des pièces dans la carte doivent donc être ceux du module. Si une entité porte
un autre nom, on peut l'indiquer pour la pièce : `temperature:`, `consigne:`,
`chauffe:`, `muet:`, `froid:`. `puissance:` remplace la puissance réglée dans
le module.

## Ce que la carte montre, et d'où ça vient

- **Accueil** : moyenne des pièces, radiateurs qui chauffent, puissance
  instantanée estimée (chauffe × puissance du radiateur), tuiles des pièces
  avec le mode lu par le module. Les alertes en haut : prise coupée,
  radiateur muet, température basse, module hors ligne (toutes les entités
  indisponibles).
- **Historique** : les statistiques de Home Assistant (moyennes sur 5 min
  pendant 10 jours, puis horaires). Sur une installation neuve, l'historique
  commence le jour où le module est relié.
- **Plus** : les prises, l'état du module, un lien vers son application
  (`module_url:`, joignable seulement par le VPN).

Le mode de la maison et le réglage des consignes sont affichés mais grisés :
ils viendront quand le pilotage radio sera validé sur place.

Le module doit être en version 0.4.1 ou plus : c'est elle qui envoie le mode
et la puissance à Home Assistant.

## L'automatisation d'alertes

Les pièces sont celles de Meschers. Remplacer
`notify.mobile_app_mon_telephone` par le service de votre téléphone (Outils de
développement › Actions, chercher « notify. »).
