
// Polazna osnova: vezba11b_sta_node.ino. Računanje RMS-a i poruka su u merenje.h.
// Očitavanja se ispisuju i na Serial (115200), pa ploča može da se proveri i bez gateway-a.
#include <Adafruit_BME280.h>
#include <Arduino.h>
#include <ESP_I2S.h>
#include <WiFi.h>
#include <Wire.h>
#include "merenje.h"

#ifndef NODE_ID
#define NODE_ID "node-1"                // PROMENITI ZA SVAKU PLOČU: node-1 ... node-5
#endif

const char* AP_SSID = "TPPISM-Gateway11";
const char* AP_PASSWORD = "12345678";
const IPAddress GATEWAY_IP(192, 168, 4, 1);
const uint16_t GATEWAY_PORT = 8080;

const bool ADAPTIVNO = false;                 // true: šalji samo kad se nešto značajno promeni (vežba 10)
const uint32_t INTERVAL_MS = 1000;        // razmak između poruka kad je ADAPTIVNO = false
const uint32_t PERIOD_MERENJA_MS = 200;                 // adaptivno: koliko često meri
const uint32_t MAX_TISINA_MS = 4000;         // adaptivno: javi se bar ovoliko često (< 5 s, da ostane "online")

const uint32_t FREKVENCIJA = 16000;                  // uzoraka zvuka u sekundi
const int BLOK = 1024;                        // uzoraka po bloku: 1024 / 16000 = 64 ms

WiFiClient client;
Adafruit_BME280 bme;
I2SClass i2s;

uint8_t bmeAdresa = 0;                  // 0: senzor nije nađen
bool mikrofonRadi = false;
int kanalMikrofona = 1;                 // na šemi je L/R na 3,3 V, što je desni kanal
int32_t uzorci[BLOK * 2];          // levi i desni kanal naizmenično
float maxBuka = NAN;                 // najglasniji blok od poslednje poruke

//senzori

bool bmeOdgovara(uint8_t adresa) {
  Wire.beginTransmission(adresa);
  return Wire.endTransmission() == 0;
}

 // Adresa zavisi od jumpera na ploči, pa probamo obe.
void nadjiBme() {
  for (uint8_t adresa : {0x76, 0x77}) {
    if (bmeOdgovara(adresa) && bme.begin(adresa)) {
      bmeAdresa = adresa;
      Serial.printf("BME280 nađen na adresi 0x%02X\n", adresa);
      return;
    }
  }
}

void procitajBme(Ocitavanje& o) {
  o.temp = o.vlaga = o.pritisak = NAN;
  static uint32_t poslednjiPokusaj = 0;
  if (bmeAdresa && !bmeOdgovara(bmeAdresa)) {
    // Bez ove provere bi isključen senzor davao besmislene brojeve, a ne grešku.
    Serial.println("! BME280 ne odgovara");
    bmeAdresa = 0;
  }
  if (!bmeAdresa && millis() - poslednjiPokusaj > 5000) {
    poslednjiPokusaj = millis();
    nadjiBme();
  }
  if (!bmeAdresa) return;
  o.temp = bme.readTemperature();
  o.vlaga = bme.readHumidity();
  o.pritisak = bme.readPressure() / 100.0f;     // Pa -> hPa
}

void pokreniMikrofon() {
  i2s.setPins(D8, D3, -1, D9);          // SCK, WS, izlaz (nemamo), ulaz SD
  mikrofonRadi = i2s.begin(I2S_MODE_STD, FREKVENCIJA, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
  if (!mikrofonRadi) {
    Serial.println("! I2S nije pokrenut");
    return;
  }
  // Prvih pola sekunde mikrofon se tek stabilizuje, pa te uzorke bacamo.
  for (int i = 0; i < 8; i++) i2s.readBytes((char*)uzorci, sizeof(uzorci));
}

//      Čeka jedan blok zvuka (64 ms) i pamti najglasniji od poslednje poruke.
void slusaj() {
  if (!mikrofonRadi || i2s.readBytes((char*)uzorci, sizeof(uzorci)) != sizeof(uzorci)) {
    delay(20);
    return;
  }
  float nivo = u_dbfs(rms(uzorci, BLOK, kanalMikrofona));
  if (isnan(nivo)) {
    // Izabrani kanal je mrtav. Ako je drugi živ, jumper za L/R je drugačije postavljen.
    float drugi = u_dbfs(rms(uzorci, BLOK, 1 - kanalMikrofona));
    if (isnan(drugi)) return;           // mikrofon ćuti: u poruci će biti null
    kanalMikrofona = 1 - kanalMikrofona;
    Serial.printf("Mikrofon je na %s kanalu\n", kanalMikrofona ? "desnom" : "levom");
    nivo = drugi;
  }
  if (isnan(maxBuka) || nivo > maxBuka) maxBuka = nivo;
}

// mreža

// Ne čeka u petlji kao vežba 11, pa čvor i bez mreže nastavlja da meri.
bool povezan() {
  static uint32_t poslednjiWifi = 0, poslednjiTcp = 0;
  if (WiFi.status() != WL_CONNECTED) {
    if (client) client.stop();
    if (millis() - poslednjiWifi > 10000) {
      poslednjiWifi = millis();
      Serial.println("Povezivanje na WiFi...");
      WiFi.disconnect();
      WiFi.begin(AP_SSID, AP_PASSWORD);
    }
    return false;
  }
  if (client.connected()) return true;
  if (millis() - poslednjiTcp < 2000) return false;
  client.stop();
  bool uspelo = client.connect(GATEWAY_IP, GATEWAY_PORT, 2000);
  poslednjiTcp = millis();
  Serial.println(uspelo ? "Povezan na gateway" : "! Gateway ne odgovara, novi pokušaj za 2 s");
  if (uspelo) client.setNoDelay(true);  // šalji odmah, ne čekaj da se skupi više podataka
  return uspelo;
}

//  setup i loop

void setup() {
  Serial.begin(115200);
  Wire.begin();                                // XIAO: D4 je SDA, D5 je SCL
  nadjiBme();
  if (!bmeAdresa) Serial.println("! BME280 nije nađen");
  pokreniMikrofon();
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);                 // manje kašnjenje; ploče se napajaju preko USB-a
  WiFi.begin(AP_SSID, AP_PASSWORD);
}

void loop() {
  slusaj();                             // zvuk se sluša stalno, a ne samo u trenutku slanja

  static uint32_t sledeceMerenje = 0;
  const uint32_t period = ADAPTIVNO ? PERIOD_MERENJA_MS : INTERVAL_MS;
  if ((int32_t)(millis() - sledeceMerenje) < 0) return;
  sledeceMerenje += period;
  if ((int32_t)(millis() - sledeceMerenje) >= 0) sledeceMerenje = millis() + period;

  Ocitavanje o;
  o.ldr = analogRead(A0);
  procitajBme(o);
  o.buka = maxBuka;
  bool imaVezu = povezan();
  o.rssi = imaVezu ? WiFi.RSSI() : 0;

  static Ocitavanje poslato;
  static uint32_t vremeSlanja = 0;
  if (ADAPTIVNO && vremeSlanja && millis() - vremeSlanja < MAX_TISINA_MS && !znacajna_promena(o, poslato)) return;

  char poruka[256];
  size_t duzina = napravi_poruku(NODE_ID, o, poruka, sizeof(poruka));
  Serial.print(poruka);
  if (imaVezu && client.write((const uint8_t*)poruka, duzina) != duzina) {
    Serial.println("! Slanje nije uspelo");
    client.stop();
  }
  poslato = o;
  vremeSlanja = millis();
  maxBuka = NAN;
}
