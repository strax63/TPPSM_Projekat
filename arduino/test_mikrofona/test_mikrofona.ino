// Provera INMP441 mikrofona, bez WiFi-ja i ostalih senzora.
// Ubaciti na čvor, otvoriti Serial Monitor na 115200 i pljeskati pored mikrofona.
//
// D9 naizmenično vučemo ka 0 i ka 1 slabim otpornikom u ESP32. Živ mikrofon je
// jači od otpornika i šalje svoje podatke; ako linija samo prati otpornik,
// na nju ništa nije povezano (ili mikrofon nema napajanje ili takt).
#include <Arduino.h>
#include <ESP_I2S.h>
#include <driver/gpio.h>

const int BLOK = 1024;
I2SClass i2s;
int32_t uzorci[BLOK * 2];

struct Kanal {
  float rms;
  int32_t najmanji, najveci;
};

Kanal izmeri(int kanal) {
  Kanal k = {0, INT32_MAX, INT32_MIN};
  double zbir = 0, kvadrati = 0;
  for (int i = 0; i < BLOK; i++) {
    int32_t x = uzorci[2 * i + kanal] >> 8;
    k.najmanji = min(k.najmanji, x);
    k.najveci = max(k.najveci, x);
    zbir += x;
  }
  for (int i = 0; i < BLOK; i++) {
    double x = (uzorci[2 * i + kanal] >> 8) - zbir / BLOK;
    kvadrati += x * x;
  }
  k.rms = sqrt(kvadrati / BLOK);
  return k;
}

bool procitaj(gpio_pull_mode_t otpornik, Kanal k[2]) {
  gpio_set_pull_mode((gpio_num_t)D9, otpornik);
  for (int i = 0; i < 6; i++) {         // prvi blokovi su još od prethodnog podešavanja
    if (i2s.readBytes((char*)uzorci, sizeof(uzorci)) != sizeof(uzorci)) return false;
  }
  k[0] = izmeri(0);
  k[1] = izmeri(1);
  return true;
}

void ispisi(const char* ime, const Kanal& k) {
  Serial.printf("  %s: rms %.0f, od %ld do %ld\n", ime, k.rms, (long)k.najmanji, (long)k.najveci);
}

void setup() {
  Serial.begin(115200);
  delay(2000);
  i2s.setPins(D8, D3, -1, D9);          // SCK, WS, izlaz (nemamo), SD
  if (!i2s.begin(I2S_MODE_STD, 16000, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO)) {
    Serial.printf("I2S nije pokrenut, greska %d\n", i2s.lastError());
  }
}

void loop() {
  Kanal dole[2], gore[2];
  if (!procitaj(GPIO_PULLDOWN_ONLY, dole) || !procitaj(GPIO_PULLUP_ONLY, gore)) {
    Serial.printf("REZULTAT: I2S ne daje podatke, greska %d\n", i2s.lastError());
    delay(1000);
    return;
  }
  ispisi("levi ", dole[0]);
  ispisi("desni", dole[1]);

  bool ziv[2], prati = true, nula = true, jedan = true;
  for (int i = 0; i < 2; i++) {
    ziv[i] = dole[i].rms >= 30 && gore[i].rms >= 30;    // isti prag kao u cvor/merenje.h
    prati &= dole[i].najmanji == 0 && dole[i].najveci == 0 && gore[i].najmanji == -1 && gore[i].najveci == -1;
    nula &= gore[i].najmanji == 0 && gore[i].najveci == 0;
    jedan &= dole[i].najmanji == -1 && dole[i].najveci == -1;
  }
  if (ziv[0] || ziv[1]) {
    Serial.printf("REZULTAT: MIKROFON RADI, %s kanal, %.1f dBFS\n", ziv[1] ? "desni" : "levi",
                  20 * log10(dole[ziv[1] ? 1 : 0].rms / 8388608.0));
  } else if (prati) {
    Serial.println("REZULTAT: NISTA NIJE NA D9 - mikrofon nije dobro povezan, nema napajanje ili ne dobija takt");
  } else if (nula) {
    Serial.println("REZULTAT: D9 JE STALNO 0 - kratak spoj, okrenut ili neispravan mikrofon");
  } else if (jedan) {
    Serial.println("REZULTAT: D9 JE STALNO 1 - kratak spoj, okrenut ili neispravan mikrofon");
  } else {
    Serial.println("REZULTAT: NEJASAN SIGNAL - verovatno los kontakt, posalji ceo ispis");
  }
  delay(500);
}
