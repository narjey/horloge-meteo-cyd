# Horloge météo pour CYD

Une horloge de bureau connectée pour l'écran ESP32-2432S028, le « Cheap Yellow Display ». Elle affiche l'heure et la météo locale, sans rien configurer d'autre que le Wi-Fi.

![L'horloge posée sur un bureau, dans son boîtier](images/horloge-bureau.jpg)

## Écrans

| Horloge | Météo |
|---|---|
| ![Écran horloge affichant 21:56](images/horloge.jpg) | ![Écran météo : 11 degrés, pluie faible](images/meteo.jpg) |

Sur l'appareil, le nom de la ville s'affiche en haut à gauche de l'écran météo. Il est masqué sur la photo.

| Écran | Contenu | Durée | Source |
|---|---|---|---|
| Horloge | Heure en style 7 segments | 60 s | NTP |
| Météo | Température, état du ciel, min/max, risque de pluie | 10 s | Open-Meteo |

## Matériel

Une carte ESP32-2432S028. Le code est réglé pour la version ST7789 (deux ports USB). Pour la version ILI9341 (un seul port micro-USB), mets `ECRAN_CYD` à `2`, ou à `0` pour la détection automatique.

## Installation

1. Dans l'IDE Arduino, installe le paquet de cartes **esp32** d'Espressif.
2. Installe les bibliothèques **LovyanGFX** et **ArduinoJson 7**.
3. Ouvre `HorlogeMeteo/HorlogeMeteo.ino` et remplis le nom et le mot de passe du Wi-Fi.
4. Choisis la carte **ESP32 Dev Module**, puis téléverse.

Aucun compte ni clé d'API n'est nécessaire.

## Choix techniques

- Localisation et fuseau horaire automatiques, gardés en mémoire flash
- Heure d'été prise en compte grâce au décalage fourni par Open-Meteo
- Dernière météo conservée si l'API ne répond plus
- Délais réseau courts, pour limiter les blocages de l'écran
- Chiffres et pictogrammes dessinés par le code, sans image à charger

## Confidentialité et limites

- Ne publie jamais ta copie remplie, ni les fichiers compilés : ils contiennent ton mot de passe Wi-Fi.
- La position est estimée à partir de l'adresse IP, vue par `geojs.io` ou `ipwho.is`, puis envoyée à Open-Meteo.
- Les certificats HTTPS ne sont pas vérifiés (`setInsecure`). C'est acceptable pour un affichage, pas pour des données sensibles.

Projet construit avec l'aide de l'IA (Claude).
