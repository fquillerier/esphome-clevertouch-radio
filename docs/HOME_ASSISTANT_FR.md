# Home Assistant : tableau de bord et alertes

Deux fichiers prêts à coller, dans `homeassistant/` :

- `tableau-de-bord-chauffage.yaml` : un tableau de bord « Chauffage » en
  cartes standard (sans HACS), avec trois colonnes :
  - **Alertes** : « module hors ligne », puis une ligne rouge par radiateur muet
    ou pièce trop froide ; « ✅ Aucune alerte » sinon ;
  - **Pièces** : température, chauffe et consigne de chaque pièce ;
  - **Historique** : températures sur 24 h et sur 7 jours, chauffe sur 24 h.
- `automatisation-alertes-chauffage.yaml` : une notification sur le téléphone
  quand une alerte dure 5 min, quand le module est hors ligne depuis 10 min, et
  quand il revient.

## Adapter les identifiants

Les pièces des fichiers (Salon, Cuisine, Chambre 1, Chambre 2, Bureau) sont des
exemples. Home Assistant forme l'identifiant à partir du nom de l'appareil
(« Chauffage maison », le nom affiché du module, réglé dans Plus › Module) et
du nom de la pièce, sans accents ni espaces :

| Pièce dans le module | Identifiant de sa température |
|---|---|
| Salon | `sensor.chauffage_maison_salon_temperature` |
| Chambre 1 | `sensor.chauffage_maison_chambre_1_temperature` |
| Séjour | `sensor.chauffage_maison_sejour_temperature` |

Les autres entités d'une pièce finissent par `_consigne`, `_chauffe`
(capteurs), `_radiateur_muet` et `_temperature_basse` (capteurs binaires).
Vérifiez-les dans Paramètres › Appareils et services › MQTT › Chauffage maison,
puis faites un « rechercher et remplacer » dans les fichiers.

Le module hors ligne est détecté sur la température de la première pièce :
toutes ses entités passent « indisponible » quand il se coupe.

Remplacez aussi `notify.mobile_app_mon_telephone` par le service de
notification de votre téléphone (Outils de développement › Actions, cherchez
« notify. »).
