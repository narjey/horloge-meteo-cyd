/*
  HorlogeMeteo — CYD ESP32-2432S028
  ---------------------------------------------------------------
  Écran 1 : horloge 7 segments (style Digital-7), 40 s
  Écran 2 : météo locale (API publique Open-Meteo), 10 s
            position trouvée seule par l'adresse IP, aucun lieu à saisir
  Écran 3 : signature, logo « JN » et nom (image logo_jn.h), 10 s
  Puis on recommence : 40 s / 10 s / 10 s / 40 s ...

  Bibliothèques à installer une fois (Outils > Gérer les bibliothèques) :
    - LovyanGFX    (lovyan03)
    - ArduinoJson  (Benoit Blanchon), version 7.x
  Carte : "ESP32 Dev Module" (paquet esp32 d'Espressif).
  Données : API publiques Open-Meteo, geojs.io et ipwho.is, sans compte ni clé.
  Wi-Fi : identifiants dans secrets.h (modèle : secrets.exemple.h).
*/

// =====================================================================
//  À RENSEIGNER
// =====================================================================
#include "secrets.h"                       // WIFI_SSID et WIFI_PASS
#include "logo_jn.h"                       // logo « JN » et nom, en image

// =====================================================================
//  LOCALISATION AUTOMATIQUE
//  Au démarrage, la position est déduite de l'adresse IP de la box
//  (précision : la ville ou l'agglomération, suffisante pour la météo).
//  Les services sont essayés dans l'ordre ; ils renvoient tous
//  "latitude", "longitude" et "city". La dernière position trouvée est
//  gardée en mémoire flash : la météo marche même si ces services tombent.
//  Le fuseau horaire est donné par Open-Meteo pour cette position.
// =====================================================================
const char* URL_GEOLOC[] = {
  "https://get.geojs.io/v1/ip/geo.json",
  "https://ipwho.is/",
};

// =====================================================================
//  ÉCRAN
//  0 = détection automatique (recommandé)
//  1 = forcer ST7789  (CYD à 2 ports USB-C + micro-USB)
//  2 = forcer ILI9341 (CYD à 1 port micro-USB)
// =====================================================================
#define ECRAN_CYD 1

// =====================================================================
//  BIBLIOTHÈQUES
// =====================================================================
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <time.h>

#if ECRAN_CYD == 0
  #define LGFX_AUTODETECT          // LovyanGFX reconnaît la CYD et son contrôleur
#endif
#include <LovyanGFX.hpp>

// =====================================================================
//  TYPES
//  (déclarés avant toute fonction : Arduino IDE génère les prototypes
//   des fonctions en tête de fichier et ces types y sont utilisés)
// =====================================================================
struct Pt  { float x, y; };                                 // point d'un polygone
enum Ecran { HORLOGE, METEO, SIGNATURE };                   // écran affiché
enum Icone { CLAIR, PEU_NUAGEUX, COUVERT, BROUILLARD, PLUIE, NEIGE, ORAGE };  // pictogramme météo

struct Meteo {
  bool  valide = false;      // au moins une réponse reçue
  float temp   = NAN;        // température actuelle (°C)
  float tmin   = NAN;        // minimale du jour
  float tmax   = NAN;        // maximale du jour
  int   code   = -1;         // code météo WMO
  bool  jour   = true;       // false la nuit : lune au lieu du soleil
  int   pluie  = -1;         // risque de pluie du jour (%), -1 = inconnu
  char  heure[6] = "--:--";  // heure du relevé
};

// =====================================================================
//  PILOTE D'ÉCRAN MANUEL (seulement si ECRAN_CYD = 1 ou 2)
//  Les valeurs sont transmises à la bibliothèque au démarrage.
// =====================================================================
#if ECRAN_CYD != 0
  class LGFX : public lgfx::LGFX_Device {
  #if ECRAN_CYD == 1
    lgfx::Panel_ST7789  _panel;
  #else
    lgfx::Panel_ILI9341 _panel;
  #endif
    lgfx::Bus_SPI   _bus;
    lgfx::Light_PWM _light;
  public:
    LGFX() {
      {
        auto cfg = _bus.config();
        cfg.spi_host    = SPI2_HOST;        // port HSPI de l'ESP32
        cfg.spi_mode    = 0;
        cfg.freq_write  = 40000000;
        cfg.freq_read   = 16000000;
        cfg.spi_3wire   = false;
        cfg.use_lock    = true;
        cfg.pin_sclk = 14;
        cfg.pin_mosi = 13;
        cfg.pin_miso = 12;
        cfg.pin_dc   = 2;
        _bus.config(cfg);
        _panel.setBus(&_bus);
      }
      {
        auto cfg = _panel.config();
        cfg.pin_cs       = 15;
        cfg.pin_rst      = -1;
        cfg.pin_busy     = -1;
        cfg.panel_width  = 240;
        cfg.panel_height = 320;
  #if ECRAN_CYD == 2
        cfg.offset_rotation = 2;
  #endif
        cfg.readable   = true;
        cfg.bus_shared = false;
        _panel.config(cfg);
      }
      {
        auto cfg = _light.config();
        cfg.pin_bl      = 21;
        cfg.invert      = false;
        cfg.freq        = 12000;
        cfg.pwm_channel = 7;
        _light.config(cfg);
        _panel.setLight(&_light);
      }
      setPanel(&_panel);
    }
  };
#endif

// =====================================================================
//  RÉGLAGES
// =====================================================================
const uint32_t DUREE_HORLOGE_MS   = 40000;   // écran horloge   : 40 s
const uint32_t DUREE_METEO_MS     = 10000;   // écran météo     : 10 s
const uint32_t DUREE_SIGNATURE_MS = 10000;   // écran logo + nom : 10 s
const uint32_t PERIODE_METEO_MS   = 600000;  // appel Open-Meteo : toutes les 10 min
const uint32_t RELANCE_ECHEC_MS   = 15000;   // nouvel essai tant qu'aucune donnée n'est reçue
const uint32_t RELANCE_GEOLOC_MS  = 300000;  // nouvel essai de localisation si une position est déjà connue
const uint32_t RELANCE_WIFI_MS    = 20000;   // nouvelle tentative de connexion Wi-Fi
const uint16_t DELAI_HTTP_MS      = 8000;    // délai maximal d'une requête
const int32_t  DELAI_CONNEXION_MS = 3000;    // serveur injoignable : abandon après 3 s
const uint32_t DELAI_TLS_S        = 8;       // poignée de main TLS : 8 s max (120 s par défaut)
const uint32_t PAUSE_BOUCLE_MS    = 50;      // pause à chaque tour de loop()
const uint8_t  ROTATION           = 1;       // 1 ou 3 : paysage (3 = retourné de 180°)
const bool     INVERSER_COULEURS  = false;   // true si les couleurs sortent en négatif
const uint8_t  LUMINOSITE         = 255;     // rétroéclairage 0..255
const bool     ZERO_INITIAL       = true;    // true : 09:05   false : " 9:05"

// Couleurs (RGB565) : texte #b9d6f2 sur fond violet nuit #15122e quadrillé (#23244a),
// le fond du logo « nj », sur toutes les pages
const uint16_t COUL_TEXTE  = 0xBEBE;
const uint16_t COUL_FOND   = 0x1085;
const uint16_t COUL_GRILLE = 0x2129;
const int      PAS_GRILLE  = 16;           // pas du quadrillage, en pixels

const int LARGEUR_ECRAN = 320;               // largeur en paysage
const int MARGE_G = 12, MARGE_D = 12;
const lgfx::GFXfont* POLICE        = &fonts::FreeSerif18pt7b;
const lgfx::GFXfont* POLICE_PETITE = &fonts::FreeSerif12pt7b;  // en-tête et bas de l'écran météo

// =====================================================================
//  GÉOMÉTRIE HORLOGE (maquette « variante 90 % », écran 320 x 240)
// =====================================================================
const int   NB_CHIFFRES = 4;                         // H H : M M
const int   CH_W = 55, CH_H = 110;                   // cellule d'un chiffre
const int   CH_Y = 65;                               // haut des chiffres
const int   CH_X[NB_CHIFFRES] = {23, 88, 177, 242};  // gauche de chaque chiffre
const float SEG_T = 9.0f;                            // épaisseur des segments
const float SEG_G = 1.2f;                            // jeu entre segments
const int   MAX_PTS = 6;                             // points maximum d'un segment
const int   DP_X = 156, DP_Y1 = 96, DP_Y2 = 135, DP_S = 9;  // deux-points

// Segments allumés par chiffre : bit0=a (haut), b, c, d, e, f, bit6=g (milieu)
const uint8_t MASQUE_CHIFFRE[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};
const uint8_t MASQUE_TIRET = 0x40;
const uint8_t MASQUE_VIDE  = 0x00;

// =====================================================================
//  ÉCRAN MÉTÉO (pictogramme, température 7 segments, textes FreeSerif)
// =====================================================================
const int   MT_CASES = 3;                            // signe, dizaines, unités
const int   MT_W = 44, MT_H = 88, MT_Y = 48;
const int   MT_X[MT_CASES] = {124, 176, 228};
const float MT_T = 8.0f, MT_G = 1.1f;                // épaisseur et jeu des segments
const int   DEG_X = 288, DEG_Y = 56;                 // centre du « ° »
const int   ICO_X = 65, ICO_Y = 92;                  // centre du pictogramme
const int   BASE_ENTETE = 26, BASE_ETAT = 178, BASE_BAS = 224;  // lignes de base des textes

// =====================================================================
//  ÉCRAN SIGNATURE (logo « JN » et nom, image générée dans logo_jn.h)
//  L'image d'origine est marine et bleu sur blanc ; sur le fond violet,
//  le marine (initiales, nom) devient un bleu soutenu et le bleu (hexagone) est éclairci.
// =====================================================================
const uint8_t ENCRE[2][3] = {
  {0x1d, 0x3a, 0x9e},                                // marine -> bleu foncé #1d3a9e (initiales, nom)
  {0x6f, 0x9b, 0xff},                                // bleu   -> bleu clair #6f9bff (hexagone)
};
const uint8_t RVB_FOND[3]   = {0x15, 0x12, 0x2e};    // mêmes valeurs que COUL_FOND
const uint8_t RVB_GRILLE[3] = {0x23, 0x24, 0x4a};    // et COUL_GRILLE

// =====================================================================
//  VARIABLES
// =====================================================================
LGFX        lcd;
LGFX_Sprite sprChiffre(&lcd);   // un chiffre de l'horloge

Ecran    ecran      = HORLOGE;
uint32_t debutEcran = 0;                       // instant où l'écran affiché est apparu

uint8_t  masqueAffiche[NB_CHIFFRES] = {};      // segments actuellement dessinés
uint32_t dernierEssaiWifi = 0;

Meteo    meteo;
bool     premierAppelMeteo = false;
uint32_t dernierAppelMeteo = 0;

Preferences memoire;                           // flash : dernière position et décalage horaire
float    latitude  = NAN, longitude = NAN;     // NAN = position inconnue
char     ville[17] = "";                       // nom affiché (sans accents, 16 caractères max)
int32_t  decalage  = 0;                        // décalage avec l'heure UTC, en secondes
bool     lieuTrouve        = false;            // localisation réussie depuis le démarrage
bool     premierEssaiGeoloc = false;
uint32_t dernierEssaiGeoloc = 0;

// ---------------------------------------------------------------------
//  Segments
// ---------------------------------------------------------------------

// Polygone du segment s (0=a 1=b 2=c 3=d 4=e 5=f 6=g) dans une boîte W x H.
// t = épaisseur, g = jeu entre segments. Retourne le nombre de points.
int polygoneSegment(uint8_t s, float W, float H, float t, float g, Pt* p) {
  const float m = H / 2.0f;
  switch (s) {
    case 0:  // a (haut)
      p[0] = {g, 0};        p[1] = {W - g, 0};      p[2] = {W - t - g, t};  p[3] = {t + g, t};
      return 4;
    case 1:  // b (haut droite)
      p[0] = {W, g};        p[1] = {W - t, t + g};  p[2] = {W - t, m - t / 2 - g};
      p[3] = {W - t / 2, m - g};                     p[4] = {W, m - t / 2 - g};
      return 5;
    case 2:  // c (bas droite)
      p[0] = {W, m + t / 2 + g};  p[1] = {W - t / 2, m + g};  p[2] = {W - t, m + t / 2 + g};
      p[3] = {W - t, H - t - g};  p[4] = {W, H - g};
      return 5;
    case 3:  // d (bas)
      p[0] = {t + g, H - t};  p[1] = {W - t - g, H - t};  p[2] = {W - g, H};  p[3] = {g, H};
      return 4;
    case 4:  // e (bas gauche)
      p[0] = {0, m + t / 2 + g};  p[1] = {t / 2, m + g};  p[2] = {t, m + t / 2 + g};
      p[3] = {t, H - t - g};      p[4] = {0, H - g};
      return 5;
    case 5:  // f (haut gauche)
      p[0] = {0, g};  p[1] = {t, t + g};  p[2] = {t, m - t / 2 - g};
      p[3] = {t / 2, m - g};              p[4] = {0, m - t / 2 - g};
      return 5;
    default: // g (milieu)
      p[0] = {t / 2 + g, m};      p[1] = {t + g, m - t / 2};  p[2] = {W - t - g, m - t / 2};
      p[3] = {W - t / 2 - g, m};  p[4] = {W - t - g, m + t / 2};  p[5] = {t + g, m + t / 2};
      return 6;
  }
}

// Remplit un polygone convexe : un pixel est allumé si son centre est dans le polygone.
// Rendu identique d'une bibliothèque à l'autre (géométrie exacte de la maquette).
// g : l'écran ou un sprite.
void remplirPolygone(lgfx::LovyanGFX& g, const Pt* p, int n, uint16_t couleur) {
  float yMin = p[0].y, yMax = p[0].y;
  for (int i = 1; i < n; i++) { yMin = fminf(yMin, p[i].y); yMax = fmaxf(yMax, p[i].y); }
  for (int j = (int)floorf(yMin); j <= (int)ceilf(yMax); j++) {
    float yc = j + 0.5f, xg = 1e9f, xd = -1e9f;
    for (int i = 0; i < n; i++) {
      const Pt& a = p[i];
      const Pt& b = p[(i + 1) % n];
      if ((a.y <= yc && yc < b.y) || (b.y <= yc && yc < a.y)) {
        float x = a.x + (yc - a.y) * (b.x - a.x) / (b.y - a.y);
        xg = fminf(xg, x);
        xd = fmaxf(xd, x);
      }
    }
    if (xg < xd) {
      int x0 = (int)ceilf(xg - 0.5f), x1 = (int)floorf(xd - 0.5f);
      if (x1 >= x0) g.drawFastHLine(x0, j, x1 - x0 + 1, couleur);
    }
  }
}

// Segments du masque dans une case W x H placée en (x, y) ; le fond est déjà effacé
void dessinerSegments(lgfx::LovyanGFX& g, int x, int y, float W, float H, float t, float jeu,
                      uint8_t masque) {
  Pt p[MAX_PTS];
  for (uint8_t s = 0; s < 7; s++) {
    if (!(masque & (1 << s))) continue;
    int n = polygoneSegment(s, W, H, t, jeu, p);
    for (int i = 0; i < n; i++) { p[i].x += x; p[i].y += y; }
    remplirPolygone(g, p, n, COUL_TEXTE);
  }
}

// Fond commun : violet nuit et quadrillage, sur tout l'écran
void dessinerFond() {
  lcd.fillScreen(COUL_FOND);
  for (int x = 0; x < lcd.width(); x += PAS_GRILLE)  lcd.drawFastVLine(x, 0, lcd.height(), COUL_GRILLE);
  for (int y = 0; y < lcd.height(); y += PAS_GRILLE) lcd.drawFastHLine(0, y, lcd.width(), COUL_GRILLE);
}

// Même fond dans le sprite d'un chiffre posé en (x, y) : le quadrillage se raccorde
void fondSprite(LGFX_Sprite& s, int x, int y) {
  s.fillSprite(COUL_FOND);
  for (int i = (PAS_GRILLE - x % PAS_GRILLE) % PAS_GRILLE; i < s.width(); i += PAS_GRILLE)
    s.drawFastVLine(i, 0, s.height(), COUL_GRILLE);
  for (int j = (PAS_GRILLE - y % PAS_GRILLE) % PAS_GRILLE; j < s.height(); j += PAS_GRILLE)
    s.drawFastHLine(0, j, s.width(), COUL_GRILLE);
}

void dessinerChiffre(int x, int y, uint8_t masque) {
  fondSprite(sprChiffre, x, y);
  dessinerSegments(sprChiffre, 0, 0, CH_W, CH_H, SEG_T, SEG_G, masque);
  sprChiffre.pushSprite(x, y);
}

// ---------------------------------------------------------------------
//  Écran 1 : horloge
// ---------------------------------------------------------------------
void calculerMasques(uint8_t m[NB_CHIFFRES]) {
  struct tm t;
  if (!getLocalTime(&t, 0)) {             // heure pas encore reçue : --:--
    for (int i = 0; i < NB_CHIFFRES; i++) m[i] = MASQUE_TIRET;
    return;
  }
  m[0] = (t.tm_hour / 10 == 0 && !ZERO_INITIAL) ? MASQUE_VIDE : MASQUE_CHIFFRE[t.tm_hour / 10];
  m[1] = MASQUE_CHIFFRE[t.tm_hour % 10];
  m[2] = MASQUE_CHIFFRE[t.tm_min / 10];
  m[3] = MASQUE_CHIFFRE[t.tm_min % 10];
}

// Redessine les chiffres qui ont changé (tous si forcer)
void majHorloge(bool forcer) {
  uint8_t m[NB_CHIFFRES];
  calculerMasques(m);
  for (int i = 0; i < NB_CHIFFRES; i++) {
    if (forcer || m[i] != masqueAffiche[i]) {
      dessinerChiffre(CH_X[i], CH_Y, m[i]);
      masqueAffiche[i] = m[i];
    }
  }
}

void afficherHorloge() {
  dessinerFond();
  lcd.fillRect(DP_X, DP_Y1, DP_S, DP_S, COUL_TEXTE);
  lcd.fillRect(DP_X, DP_Y2, DP_S, DP_S, COUL_TEXTE);
  majHorloge(true);
}

// ---------------------------------------------------------------------
//  Écran 2 : météo
// ---------------------------------------------------------------------

// Petit cercle creux « ° »
void degre(int x, int y, int r) {
  lcd.fillCircle(x, y, r, COUL_TEXTE);
  lcd.fillCircle(x, y, r / 2, COUL_FOND);
}

// Température arrondie au degré : -99 à 99, sinon « -- »
void dessinerTemperature(float v) {
  uint8_t m[MT_CASES] = {MASQUE_VIDE, MASQUE_TIRET, MASQUE_TIRET};
  if (!isnan(v) && v > -99.5f && v < 99.5f) {
    int t = lroundf(v), a = abs(t);
    m[2] = MASQUE_CHIFFRE[a % 10];
    if (a >= 10) { m[1] = MASQUE_CHIFFRE[a / 10]; m[0] = t < 0 ? MASQUE_TIRET : MASQUE_VIDE; }
    else         { m[1] = t < 0 ? MASQUE_TIRET : MASQUE_VIDE; }
  }
  for (int i = 0; i < MT_CASES; i++) dessinerSegments(lcd, MT_X[i], MT_Y, MT_W, MT_H, MT_T, MT_G, m[i]);
  degre(DEG_X, DEG_Y, 7);
}

// Nuage centré sur (x, y) ; marge > 0 dessine un contour plus large (halo)
void nuage(int x, int y, int marge, uint16_t c) {
  lcd.fillCircle(x - 18, y + 4, 16 + marge, c);
  lcd.fillCircle(x + 2, y - 6, 22 + marge, c);
  lcd.fillCircle(x + 22, y + 6, 14 + marge, c);
  lcd.fillRoundRect(x - 34 - marge, y + 4 - marge, 70 + 2 * marge, 16 + 2 * marge, 8 + marge, c);
}

void soleil(int x, int y, int r) {
  lcd.fillCircle(x, y, r, COUL_TEXTE);
  for (int k = 0; k < 8; k++) {
    float a = k * PI / 4, ca = cosf(a), sa = sinf(a);
    lcd.drawWideLine(x + ca * (r + 5), y + sa * (r + 5), x + ca * (r + 12), y + sa * (r + 12), 1.6f, COUL_TEXTE);
  }
}

void lune(int x, int y, int r) {
  lcd.fillCircle(x, y, r, COUL_TEXTE);
  lcd.fillCircle(x + r * 9 / 20, y - r * 3 / 10, r * 17 / 20, COUL_FOND);
}

void astre(int x, int y, int r, bool jour) {
  if (jour) soleil(x, y, r); else lune(x, y, r + 6);
}

Icone iconeMeteo(int c) {
  if (c == 0) return CLAIR;
  if (c == 1 || c == 2) return PEU_NUAGEUX;
  if (c == 45 || c == 48) return BROUILLARD;
  if ((c >= 71 && c <= 77) || c == 85 || c == 86) return NEIGE;
  if (c >= 95) return ORAGE;
  if (c >= 51) return PLUIE;
  return COUVERT;
}

void dessinerIcone(int code, bool jour) {
  const int x = ICO_X, y = ICO_Y;
  Icone ic = iconeMeteo(code);
  switch (ic) {
    case CLAIR:
      astre(x, y, 18, jour);
      return;
    case PEU_NUAGEUX:
      astre(x + 14, y - 16, 13, jour);
      nuage(x - 4, y + 10, 3, COUL_FOND);           // halo : détache le nuage de l'astre
      nuage(x - 4, y + 10, 0, COUL_TEXTE);
      return;
    case COUVERT:
      nuage(x, y, 0, COUL_TEXTE);
      return;
    case BROUILLARD:
      for (int k = 0; k < 3; k++)
        lcd.fillRoundRect(x - 36 + (k % 2) * 8, y - 22 + k * 18, 64, 8, 4, COUL_TEXTE);
      return;
    default:
      break;
  }
  // Pluie, neige, orage : nuage en haut, précipitations dessous
  nuage(x, y - 14, 0, COUL_TEXTE);
  for (int k = 0; k < 3; k++) {
    int px = x - 18 + k * 18, py = y + 24;
    if (ic == PLUIE) {
      lcd.drawWideLine(px + 3, py - 6, px - 3, py + 8, 1.6f, COUL_TEXTE);
    } else if (ic == NEIGE) {
      for (int b = 0; b < 3; b++) {
        float a = b * PI / 3, dx = cosf(a) * 7, dy = sinf(a) * 7;
        lcd.drawWideLine(px - dx, py - dy, px + dx, py + dy, 1.0f, COUL_TEXTE);
      }
    }
  }
  if (ic == ORAGE) {                                 // éclair
    lcd.fillTriangle(x + 6, y + 8, x - 10, y + 30, x + 2, y + 28, COUL_TEXTE);
    lcd.fillTriangle(x + 1, y + 24, x + 10, y + 26, x - 6, y + 46, COUL_TEXTE);
  }
}

// Libellés sans accents : la police FreeSerif n'en a pas (d'où « Verglas »)
const char* libelleMeteo(int c, bool jour) {
  switch (c) {
    case 0:                     return jour ? "Ciel clair" : "Nuit claire";
    case 1:                     return "Peu nuageux";
    case 2:                     return "Nuageux";
    case 3:                     return "Couvert";
    case 45: case 48:           return "Brouillard";
    case 51: case 53: case 55:  return "Bruine";
    case 56: case 57:
    case 66: case 67:           return "Verglas";
    case 61:                    return "Pluie faible";
    case 63:                    return "Pluie";
    case 65:                    return "Forte pluie";
    case 71:                    return "Neige faible";
    case 73:                    return "Neige";
    case 75:                    return "Forte neige";
    case 77:                    return "Grains de neige";
    case 80: case 81:           return "Averses";
    case 82:                    return "Fortes averses";
    case 85: case 86:           return "Averses de neige";
    case 95: case 96: case 99:  return "Orage";
    default:                    return "";
  }
}

// Écrit s à partir de x (ligne de base y) et retourne la position suivante
int ecrire(const char* s, int x, int y) {
  lcd.drawString(s, x, y);
  return x + lcd.textWidth(s);
}

// « 11° » ou « --° »
int ecrireTemp(float v, int x, int y) {
  char t[16];
  if (isnan(v)) snprintf(t, sizeof t, "--");
  else          snprintf(t, sizeof t, "%ld", lroundf(v));
  x = ecrire(t, x, y);
  degre(x + 5, y - 14, 3);
  return x + 10;
}

void afficherMeteo() {
  dessinerFond();
  lcd.setTextColor(COUL_TEXTE);

  // En-tête : lieu à gauche, heure du relevé à droite
  lcd.setFont(POLICE_PETITE);
  lcd.setTextDatum(lgfx::textdatum::baseline_left);
  lcd.drawString(ville, MARGE_G, BASE_ENTETE);
  if (meteo.valide) {
    char maj[12];
    snprintf(maj, sizeof maj, "MAJ %s", meteo.heure);
    lcd.setTextDatum(lgfx::textdatum::baseline_right);
    lcd.drawString(maj, LARGEUR_ECRAN - MARGE_D, BASE_ENTETE);
  }

  // Pictogramme et température
  if (meteo.valide) dessinerIcone(meteo.code, meteo.jour);
  dessinerTemperature(meteo.temp);

  // État du ciel, centré
  lcd.setFont(POLICE);
  lcd.setTextDatum(lgfx::textdatum::baseline_center);
  lcd.drawString(meteo.valide ? libelleMeteo(meteo.code, meteo.jour) : "Connexion...",
                 LARGEUR_ECRAN / 2, BASE_ETAT);
  if (!meteo.valide) return;

  // Bas : min / max à gauche, risque de pluie à droite (goutte + %)
  lcd.setFont(POLICE_PETITE);
  lcd.setTextDatum(lgfx::textdatum::baseline_left);
  int x = ecrire("Min ", MARGE_G, BASE_BAS);
  x = ecrireTemp(meteo.tmin, x, BASE_BAS);
  x = ecrire("   Max ", x, BASE_BAS);
  ecrireTemp(meteo.tmax, x, BASE_BAS);

  if (meteo.pluie >= 0) {
    char pc[16];
    snprintf(pc, sizeof pc, "%d %%", meteo.pluie);
    int xp = LARGEUR_ECRAN - MARGE_D - lcd.textWidth(pc);
    ecrire(pc, xp, BASE_BAS);
    int gx = xp - 12, gy = BASE_BAS - 7;               // goutte
    lcd.fillCircle(gx, gy, 5, COUL_TEXTE);
    lcd.fillTriangle(gx - 5, gy - 1, gx + 5, gy - 1, gx, gy - 13, COUL_TEXTE);
  }
}

// ---------------------------------------------------------------------
// ---------------------------------------------------------------------
//  Écran 3 : signature (logo « JN » et nom)
// ---------------------------------------------------------------------

// Logo centré : chaque pixel mêle son encre au fond (violet ou quadrillage) selon son opacité
void afficherSignature() {
  dessinerFond();
  const int ox = (LARGEUR_ECRAN - LOGO_W) / 2, oy = (lcd.height() - LOGO_H) / 2;
  lcd.startWrite();
  for (int y = 0; y < LOGO_H; y++) {
    for (int x = 0; x < LOGO_W; x++) {
      uint8_t d = pgm_read_byte(&LOGO_JN[y * LOGO_W + x]);
      uint8_t a = d & 0x7F;
      if (!a) continue;                               // transparent : fond déjà posé
      int px = ox + x, py = oy + y;
      const uint8_t* f = (px % PAS_GRILLE == 0 || py % PAS_GRILLE == 0) ? RVB_GRILLE : RVB_FOND;
      const uint8_t* e = ENCRE[d >> 7];
      uint8_t c[3];
      for (int k = 0; k < 3; k++) c[k] = f[k] + ((int)e[k] - f[k]) * a / 127;
      lcd.writePixel(px, py, lcd.color565(c[0], c[1], c[2]));
    }
  }
  lcd.endWrite();
}

// ---------------------------------------------------------------------
//  Requête HTTPS commune : corps de la réponse, ou chaîne vide si échec
// ---------------------------------------------------------------------
String requeteHttps(const char* nom, const String& url) {
  WiFiClientSecure client;
  client.setInsecure();                   // pas de vérification du certificat (usage perso)
  client.setHandshakeTimeout(DELAI_TLS_S);  // 120 s par défaut : bloquerait l'écran
  HTTPClient http;
  http.setConnectTimeout(DELAI_CONNEXION_MS);
  http.setTimeout(DELAI_HTTP_MS);
  if (!http.begin(client, url)) return String();
  int code = http.GET();
  if (code != 200) {
    Serial.printf("%s : HTTP %d\n", nom, code);
    http.end();
    return String();
  }
  String corps = http.getString();
  http.end();
  return corps;
}

// ---------------------------------------------------------------------
//  Localisation par l'adresse IP, et fuseau horaire
// ---------------------------------------------------------------------

// "Bézier" -> "Bezier" : la police n'a pas d'accents.
// Les lettres latines accentuées (UTF-8 C3 80..BF) deviennent leur lettre de base,
// les autres caractères non ASCII sont ignorés.
void sansAccents(const char* src, char* dst, size_t n) {
  static const char LATIN[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTs" "aaaaaaaceeeeiiiidnooooo/ouuuuyty";
  size_t j = 0;
  for (; *src && j + 1 < n; src++) {
    uint8_t c = *src, suite = src[1];
    if (c < 0x80) dst[j++] = c;
    else if (c == 0xC3 && suite >= 0x80 && suite <= 0xBF) { dst[j++] = LATIN[suite - 0x80]; src++; }
  }
  dst[j] = '\0';
}

// Décalage en secondes (+3600 = France en hiver) -> fuseau POSIX "UTC-1:00"
void appliquerDecalage(int32_t s) {
  char tz[20];
  long a = labs((long)s);
  snprintf(tz, sizeof tz, "UTC%c%ld:%02ld", s > 0 ? '-' : '+', a / 3600, a % 3600 / 60);
  setenv("TZ", tz, 1);
  tzset();
}

// Essaie les services dans l'ordre. Retourne true dès qu'une position est reçue.
bool localiser() {
  for (const char* url : URL_GEOLOC) {
    String corps = requeteHttps("Geoloc", url);
    if (corps.isEmpty()) continue;
    JsonDocument doc;
    if (deserializeJson(doc, corps) || doc["latitude"].isNull() || doc["longitude"].isNull()) continue;
    float lat = doc["latitude"].as<float>();      // nombre ou texte, selon le service
    float lon = doc["longitude"].as<float>();
    if (fabsf(lat) > 90 || fabsf(lon) > 180 || (lat == 0 && lon == 0)) continue;

    latitude = lat;
    longitude = lon;
    sansAccents(doc["city"] | "", ville, sizeof ville);
    memoire.putFloat("lat", lat);
    memoire.putFloat("lon", lon);
    memoire.putString("ville", ville);
    Serial.printf("Geoloc (%s) : %s %.4f %.4f\n", url, ville, lat, lon);
    return true;
  }
  return false;
}

// Une fois par démarrage (l'objet a été débranché s'il a été déplacé).
// Nouvel essai toutes les 15 s si aucune position n'est connue, sinon toutes les 5 min.
void actualiserLieu() {
  if (lieuTrouve || WiFi.status() != WL_CONNECTED) return;
  uint32_t maintenant = millis();
  uint32_t periode = isnan(latitude) ? RELANCE_ECHEC_MS : RELANCE_GEOLOC_MS;
  if (premierEssaiGeoloc && maintenant - dernierEssaiGeoloc < periode) return;

  premierEssaiGeoloc = true;
  dernierEssaiGeoloc = maintenant;
  if (localiser()) {
    lieuTrouve = true;
    premierAppelMeteo = false;               // météo du lieu trouvé sans attendre
  }
}

// ---------------------------------------------------------------------
//  Open-Meteo (API publique, sans clé)
//  Une requête donne la météo actuelle, les min / max / pluie du jour
//  et le décalage horaire du lieu (heure d'été comprise).
// ---------------------------------------------------------------------
bool recupererMeteo() {
  if (WiFi.status() != WL_CONNECTED || isnan(latitude)) return false;

  char url[320];
  snprintf(url, sizeof url,
    "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
    "&current=temperature_2m,weather_code,is_day"
    "&daily=temperature_2m_min,temperature_2m_max,precipitation_probability_max"
    "&timezone=auto&forecast_days=1",
    latitude, longitude);
  String corps = requeteHttps("Open-Meteo", url);
  if (corps.isEmpty()) return false;      // on garde la dernière météo

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, corps);
  if (err) {
    Serial.printf("Open-Meteo : JSON %s\n", err.c_str());
    return false;
  }
  JsonVariantConst cur = doc["current"], jour = doc["daily"];
  if (cur["temperature_2m"].isNull() || cur["weather_code"].isNull()) {
    Serial.println("Open-Meteo : reponse incomplete");
    return false;
  }

  meteo.temp  = cur["temperature_2m"].as<float>();
  meteo.code  = cur["weather_code"].as<int>();
  meteo.jour  = (cur["is_day"] | 1) != 0;
  meteo.tmin  = jour["temperature_2m_min"][0] | NAN;
  meteo.tmax  = jour["temperature_2m_max"][0] | NAN;
  meteo.pluie = jour["precipitation_probability_max"][0] | -1;
  const char* t = cur["time"] | "";       // "2026-12-21T18:00" -> "18:00"
  strlcpy(meteo.heure, strlen(t) >= 16 ? t + 11 : "--:--", sizeof meteo.heure);
  meteo.valide = true;

  int32_t dec = doc["utc_offset_seconds"] | decalage;   // change à l'heure d'été
  if (dec != decalage) {
    decalage = dec;
    appliquerDecalage(dec);
    memoire.putInt("decalage", dec);
  }

  Serial.printf("Open-Meteo %s : %.1f C, code %d, min %.1f, max %.1f, pluie %d %%\n",
                meteo.heure, meteo.temp, meteo.code, meteo.tmin, meteo.tmax, meteo.pluie);
  return true;
}

// ---------------------------------------------------------------------
//  Programme principal
// ---------------------------------------------------------------------
void setup() {
  Serial.begin(115200);

  lcd.init();
  if (INVERSER_COULEURS) lcd.invertDisplay(true);
  lcd.setRotation(ROTATION);
  lcd.setBrightness(LUMINOSITE);
  sprChiffre.createSprite(CH_W, CH_H);

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  // Dernière position et dernier décalage connus (rien au tout premier démarrage)
  memoire.begin("horloge", false);
  latitude  = memoire.getFloat("lat", NAN);
  longitude = memoire.getFloat("lon", NAN);
  if (memoire.isKey("ville")) memoire.getString("ville", ville, sizeof ville);
  decalage  = memoire.getInt("decalage", 0);

  configTime(0, 0, "pool.ntp.org", "time.google.com");
  appliquerDecalage(decalage);             // UTC tant qu'Open-Meteo n'a jamais répondu

  debutEcran = millis();
  afficherHorloge();
}

// Wi-Fi : relance douce si la connexion est perdue
void surveillerWifi() {
  uint32_t maintenant = millis();
  if (WiFi.status() != WL_CONNECTED && maintenant - dernierEssaiWifi > RELANCE_WIFI_MS) {
    dernierEssaiWifi = maintenant;
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASS);
  }
}

// Météo : toutes les 10 min (toutes les 15 s tant que rien n'est reçu)
void actualiserMeteo() {
  uint32_t maintenant = millis();
  uint32_t periode = meteo.valide ? PERIODE_METEO_MS : RELANCE_ECHEC_MS;
  if (WiFi.status() != WL_CONNECTED) return;
  if (premierAppelMeteo && maintenant - dernierAppelMeteo < periode) return;

  premierAppelMeteo = true;
  dernierAppelMeteo = maintenant;
  if (recupererMeteo() && ecran == METEO) afficherMeteo();  // écran météo affiché : on le rafraîchit
}

// Alternance 40 s horloge / 10 s météo / 10 s signature
void alternerEcrans() {
  uint32_t maintenant = millis();            // relu : une requête peut durer plusieurs secondes
  uint32_t duree = ecran == HORLOGE ? DUREE_HORLOGE_MS
                 : ecran == METEO   ? DUREE_METEO_MS : DUREE_SIGNATURE_MS;
  if (maintenant - debutEcran < duree) return;

  debutEcran = maintenant;
  if (ecran == HORLOGE)    { ecran = METEO;     afficherMeteo(); }
  else if (ecran == METEO) { ecran = SIGNATURE; afficherSignature(); }
  else                     { ecran = HORLOGE;   afficherHorloge(); }
}

void loop() {
  surveillerWifi();
  actualiserLieu();
  actualiserMeteo();
  alternerEcrans();
  if (ecran == HORLOGE) majHorloge(false);
  delay(PAUSE_BOUCLE_MS);
}
