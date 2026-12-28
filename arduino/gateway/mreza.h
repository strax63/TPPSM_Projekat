// Logika gateway-a: šta zna o čvorovima i kako to pretvara u JSON.
// Ista logika kao klasa Mreza u python/gateway.py. Namerno nema Arduino
// funkcija, pa može da se testira i bez ploče (arduino/test/test_mreza.cpp).
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const uint8_t MAX_CVOROVA = 5;
const uint8_t DUZINA_ISTORIJE = 60;                 // mesta u kružnom baferu, po čvoru
const uint32_t RAZMAK_UPISA_MS = 5000;          // 60 x 5 s = 5 minuta istorije
const uint32_t STALE_MS = 5000;
const uint32_t OFFLINE_MS = 15000;
const uint8_t MAX_ID = 15;                          // najduži node_id
const size_t MAX_JSON_MERENJA = 200;              // dovoljno za jedno merenje kao JSON tekst

// merenje

enum Polje : uint8_t { LDR, TEMP, VLAGA, PRITISAK, BUKA, RSSI, BROJ_POLJA };

// Vrednosti čuvam kao cele brojeve: 23,45 °C postaje 2345. int16_t zauzima
// 2 bajta, a float 4. "skala" je broj kojim se množi, "decimale" je za ispis.
struct OpisPolja { const char* ime; int16_t skala; uint8_t decimale; };
const OpisPolja POLJA[BROJ_POLJA] = {
  {"ldr_raw", 1, 0}, {"temp_c", 100, 2}, {"humidity_pct", 100, 2},
  {"pressure_hpa", 10, 1}, {"sound_db", 10, 1}, {"rssi", 1, 0},
};
const int16_t NEMA = INT16_MIN;                     // senzor nije dao vrednost (null)

struct Merenje {
  uint32_t vreme;                               // millis() u trenutku prijema
  int16_t v[BROJ_POLJA];
};
static_assert(sizeof(Merenje) == 16, "Merenje treba da zauzima tacno 16 bajtova");

//  kružni bafer

// Niz fiksne dužine. Kad se napuni, novo merenje prepisuje najstarije.
struct KruzniBafer {
  Merenje mesta[DUZINA_ISTORIJE];
  uint8_t sledeci = 0;                              // gde ide sledeći upis
  uint8_t broj = 0;                             // koliko je mesta popunjeno

  void dodaj(const Merenje& m) {
    mesta[sledeci] = m;
    sledeci = (sledeci + 1) % DUZINA_ISTORIJE;               // posle poslednjeg opet nulto mesto
    if (broj < DUZINA_ISTORIJE) broj++;
  }
  // i = 0 je najstarije merenje, i = broj - 1 najnovije
  const Merenje& od_najstarijeg(uint8_t i) const {
    return mesta[(sledeci + DUZINA_ISTORIJE - broj + i) % DUZINA_ISTORIJE];
  }
};

struct Cvor {
  char id[MAX_ID + 1] = "";                                  // prazan id: slobodno mesto
  Merenje poslednje;
  KruzniBafer istorija;
  uint32_t sledeci_upis;
  int16_t max_buka;                                  // najglasnije od prošlog upisa
};

// čitanje JSON-a

// Vraća početak vrednosti za dati ključ, ili nullptr. Dovoljno za naše jednostavne
// poruke bez ugnježdenih objekata; nije opšti JSON parser.
inline const char* nadji_vrednost(const char* json, const char* kljuc) {
  size_t n = strlen(kljuc);
  for (const char* p = strchr(json, '"'); p; p = strchr(p + 1, '"')) {
    if (strncmp(p + 1, kljuc, n) != 0 || p[n + 1] != '"') continue;
    p += n + 2;                                 // preskoči "kljuc"
    while (*p == ' ') p++;
    if (*p != ':') return nullptr;
    p++;
    while (*p == ' ') p++;
    return p;
  }
  return nullptr;
}

inline int16_t procitaj_broj(const char* json, Polje polje) {
  const char* p = nadji_vrednost(json, POLJA[polje].ime);
  if (!p) return NEMA;
  char* kraj;
  float x = strtof(p, &kraj);
  // null, tekst, nan i inf znače isto: nema ispravne vrednosti
  if (kraj == p || !isfinite(x)) return NEMA;
  x = roundf(x * POLJA[polje].skala);
  return (x > INT16_MIN && x <= INT16_MAX) ? (int16_t)x : NEMA;
}

// Prepisuje node_id iz poruke u id. Dozvoljena su samo slova, cifre, - i _.
inline bool procitaj_id(const char* json, char* id) {
  const char* p = nadji_vrednost(json, "node_id");
  if (!p || *p++ != '"') return false;
  uint8_t n = 0;
  for (; *p != '"'; p++) {
    bool ok = (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
              (*p >= '0' && *p <= '9') || *p == '-' || *p == '_';
    if (!ok || n == MAX_ID) return false;       // obuhvata i kraj teksta ('\0')
    id[n++] = *p;
  }
  id[n] = '\0';
  return n > 0;
}

//  pisanje JSON-a

// Upisuje ,"temp_c":23.45,... u izlaz i vraća broj upisanih znakova.
inline size_t vrednosti_u_json(const Merenje& m, char* izlaz, size_t velicina) {
  size_t n = 0;
  for (uint8_t i = 0; i < BROJ_POLJA; i++) {
    const OpisPolja& p = POLJA[i];
    if (m.v[i] == NEMA) n += snprintf(izlaz + n, velicina - n, ",\"%s\":null", p.ime);
    else n += snprintf(izlaz + n, velicina - n, ",\"%s\":%.*f", p.ime, p.decimale, (double)m.v[i] / p.skala);
  }
  return n;
}

inline const char* status(uint32_t starost) {
  return starost < STALE_MS ? "online" : starost < OFFLINE_MS ? "stale" : "offline";
}

//  mreža

struct Mreza {
  Cvor cvorovi[MAX_CVOROVA];                    // sva memorija se zauzima pri kompajliranju

  Cvor* nadji(const char* id) {
    if (!*id) return nullptr;
    for (Cvor& c : cvorovi) if (strcmp(c.id, id) == 0) return &c;
    return nullptr;
  }

  // Obrađuje jednu liniju. Vraća čvor koji ju je poslao, ili nullptr ako poruka nije ispravna.
  Cvor* primi(const char* linija, uint32_t sada) {
    size_t n = strlen(linija);
    char id[MAX_ID + 1];
    if (n < 2 || linija[0] != '{' || linija[n - 1] != '}' || !procitaj_id(linija, id)) return nullptr;

    Cvor* c = nadji(id);
    if (!c) {
      for (Cvor& slobodan : cvorovi) if (!slobodan.id[0]) { c = &slobodan; break; }
      if (!c) return nullptr;                        // već ima 5 čvorova
      strcpy(c->id, id);
      c->sledeci_upis = sada;                   // prva poruka se odmah upisuje
      c->max_buka = NEMA;
    }

    Merenje m;
    m.vreme = sada;
    for (uint8_t i = 0; i < BROJ_POLJA; i++) m.v[i] = procitaj_broj(linija, (Polje)i);
    c->poslednje = m;
    // NEMA je najmanji mogući broj, pa svaka prava vrednost buke pobeđuje.
    if (m.v[BUKA] > c->max_buka) c->max_buka = m.v[BUKA];

    // Razlika kao int32_t radi ispravno i kad se millis() vrati na nulu (posle 49 dana).
    if ((int32_t)(sada - c->sledeci_upis) >= 0) {
      m.v[BUKA] = c->max_buka;                  // da kratka buka između dva upisa ne nestane
      c->istorija.dodaj(m);
      c->max_buka = NEMA;
      c->sledeci_upis += RAZMAK_UPISA_MS;
      if ((int32_t)(sada - c->sledeci_upis) >= 0) c->sledeci_upis = sada + RAZMAK_UPISA_MS;  // čvor je bio odsutan
    }
    return c;
  }
};

// Jedan čvor za /data
inline size_t stanje_u_json(const Cvor& c, uint32_t sada, char* izlaz, size_t velicina) {
  uint32_t starost = sada - c.poslednje.vreme;
  size_t n = snprintf(izlaz, velicina, "{\"node_id\":\"%s\"", c.id);
  n += vrednosti_u_json(c.poslednje, izlaz + n, velicina - n);
  n += snprintf(izlaz + n, velicina - n, ",\"status\":\"%s\",\"age_s\":%.1f}", status(starost), starost / 1000.0);
  return n;
}

// Jedno merenje za /history
inline size_t merenje_u_json(const Merenje& m, uint32_t sada, char* izlaz, size_t velicina) {
  size_t n = snprintf(izlaz, velicina, "{\"age_s\":%.1f", (sada - m.vreme) / 1000.0);
  n += vrednosti_u_json(m, izlaz + n, velicina - n);
  n += snprintf(izlaz + n, velicina - n, "}");
  return n;
}
