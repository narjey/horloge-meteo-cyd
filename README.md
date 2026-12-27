# Horloge météo pour CYD

Une horloge de bureau connectée pour l'écran ESP32-2432S028, le « Cheap Yellow Display ». Elle affiche l'heure, la météo locale et une page de signature avec un logo et un nom. Il n'y a rien à configurer d'autre que le Wi-Fi.

![L'horloge posée sur un bureau, dans son boîtier (photo de la version précédente)](images/horloge-bureau.jpg)

## Écrans

| Horloge | Météo | Signature |
|---|---|---|
| ![Écran horloge : 14:27 en 7 segments](images/rendu-horloge.png) | ![Écran météo : 11 degrés, peu nuageux](images/rendu-meteo.png) | ![Écran signature : logo JN et nom](images/rendu-signature.png) |

Les trois images sont des rendus calculés sur PC. Les polices de la carte y sont remplacées par des polices proches.

| Écran | Contenu | Durée | Source |
|---|---|---|---|
| Horloge | Heure en style 7 segments | 40 s | NTP |
| Météo | Température, état du ciel, min/max, risque de pluie | 10 s | Open-Meteo |
| Signature | Logo et nom | 10 s | image dans `logo_jn.h` |

Les trois écrans partagent le même fond, violet nuit quadrillé.

## Matériel

Une carte ESP32-2432S028. Le code est réglé pour la version ST7789 (deux ports USB). Pour la version ILI9341 (un seul port micro-USB), mets `ECRAN_CYD` à `2`, ou à `0` pour la détection automatique.

## Installation

1. Dans l'IDE Arduino, installe le paquet de cartes **esp32** d'Espressif.
2. Installe les bibliothèques **LovyanGFX** et **ArduinoJson 7**.
3. Dans le dossier `HorlogeMeteo`, copie `secrets.exemple.h` sous le nom `secrets.h`, puis remplis le nom et le mot de passe du Wi-Fi.
4. Ouvre `HorlogeMeteo/HorlogeMeteo.ino`, choisis la carte **ESP32 Dev Module**, puis téléverse.

Aucun compte ni clé d'API n'est nécessaire.

## Mettre son propre logo

La page signature affiche l'image contenue dans `HorlogeMeteo/logo_jn.h`. Pour la remplacer, il faut un logo en deux couleurs sur fond blanc, puis lancer sous Windows :

```powershell
powershell -ExecutionPolicy Bypass -File outils\logo2h.ps1 -Src mon-logo.png -OutH HorlogeMeteo\logo_jn.h -OutPng apercu.png
```

Le script recadre l'image, la réduit à 300 × 226 pixels au plus, et produit un aperçu de la page. Sur l'écran, les deux couleurs sont remplacées par celles du tableau `ENCRE` du croquis.

## Choix techniques

- Localisation et fuseau horaire automatiques, gardés en mémoire flash
- Heure d'été prise en compte grâce au décalage fourni par Open-Meteo
- Dernière météo conservée si l'API ne répond plus
- Délais réseau courts (3 s pour la connexion, 8 s pour la négociation TLS), pour limiter les blocages de l'écran
- Chiffres et pictogrammes dessinés par le code ; seul le logo est une image
- Logo stocké avec une encre et une opacité par pixel, puis mêlé au fond quadrillé sur la carte

## Confidentialité et limites

- `secrets.h` est exclu du dépôt par `.gitignore`. Ne publie jamais ce fichier ni les fichiers compilés : ils contiennent ton mot de passe Wi-Fi.
- La position est estimée à partir de l'adresse IP, vue par `geojs.io` ou `ipwho.is`, puis envoyée à Open-Meteo.
- Les certificats HTTPS ne sont pas vérifiés (`setInsecure`). C'est acceptable pour un affichage, pas pour des données sensibles.
- Le logo occupe environ 55 Ko de mémoire flash ; le programme utilise 90 % de l'espace disponible.

Projet construit avec l'aide de l'IA (Claude).
