// Projekat 11: gateway (1 ploča, XIAO ESP32-S3, bez senzora)
//
// 5 čvorova --TCP 8080--> gateway --HTTP 80--> browser na http://192.168.4.1/
//
//   /                      dashboard (dashboard.h, napravljen iz python/dashboard.html)
//   /data                  poslednje stanje svih čvorova
//   /history?node=node-1   istorija jednog čvora, od najstarijeg merenja
//   /stats                 memorija i vremena, za analizu opterećenja
//
//vezba12a_iot_gateway.ino. Logika je u mreza.h.
#include <Arduino.h>
#include <WebServer.h>
#include <WiFi.h>
#include "dashboard.h"
#include "mreza.h"

const char* AP_SSID = "TPPISM-Gateway11";
const char* AP_PASSWORD = "12345678";
const uint16_t TCP_PORT = 8080;
const uint8_t MAX_WIFI = 8;                // 5 čvorova + telefoni i jos neki uredjaj
const uint8_t MAX_TCP_VEZA = 6;               // 5 čvorova + 1 rezerva za čvor koji se vraća posle reseta
const size_t MAX_LINIJA = 256;

struct Veza {
  WiFiClient klijent;
  bool zauzeta = false;
  char linija[MAX_LINIJA];              // deo poruke koji je do sada stigao
  size_t duzina = 0;
  uint32_t vreme = 0;                      // poslednja ispravna poruka
  Cvor* cvor = nullptr;
};

WiFiServer tcpServer(TCP_PORT);
WebServer webServer(80);
Veza veze[MAX_TCP_VEZA];
Mreza mreza;

// Merenja za analizu opterećenja (/stats)
uint32_t brojPoruka = 0, odbacenePoruke = 0;
uint32_t poslednjiHistoryUs = 0, maxHistoryUs = 0, maxPetljaUs = 0;

// TCP: čvorovi

void zatvori(Veza& v, const char* razlog) {
  Serial.printf("- %s: veza zatvorena (%s)\n", v.cvor ? v.cvor->id : "nepoznat", razlog);
  v.klijent.stop();
  v.zauzeta = false;
  v.cvor = nullptr;
  v.duzina = 0;
}

void primiNoveVeze() {
  WiFiClient novi = tcpServer.accept();
  if (!novi) return;
  for (Veza& v : veze) {
    if (v.zauzeta) continue;
    v.klijent = novi;
    v.zauzeta = true;
    v.vreme = millis();
    return;
  }
  Serial.println("! nova veza odbijena, svi slotovi su zauzeti");
  novi.stop();
}

void obradiLiniju(Veza& v) {
  if (v.duzina && v.linija[v.duzina - 1] == '\r') v.duzina--;   // println() šalje \r\n
  v.linija[v.duzina] = '\0';
  bool prazna = v.duzina == 0;
  v.duzina = 0;
  if (prazna) return;

  Cvor* c = mreza.primi(v.linija, millis());
  if (!c) {
    odbacenePoruke++;
    Serial.printf("! odbačena poruka: %s\n", v.linija);
    return;
  }
  brojPoruka++;
  Serial.println(v.linija);             // isto kao u vežbi 11, pa radi i vezba11_ap_visualizer.py
  v.vreme = millis();
  if (v.cvor == c) return;
  v.cvor = c;
  Serial.printf("+ %s povezan\n", c->id);
  // Isti čvor na novoj vezi znači da je stara mrtva.
  for (Veza& stara : veze) {
    if (&stara != &v && stara.zauzeta && stara.cvor == c) zatvori(stara, "zamenjena novom");
  }
}

// Čita samo ono što je već stiglo, pa čvor sa pola poruke ne zadržava ostale.
void procitaj(Veza& v) {
  uint8_t deo[128];
  int n = v.klijent.available();
  if (n > 0) n = v.klijent.read(deo, min(n, (int)sizeof(deo)));
  for (int i = 0; i < n && v.zauzeta; i++) {
    if (deo[i] == '\n') obradiLiniju(v);
    else if (v.duzina < MAX_LINIJA - 1) v.linija[v.duzina++] = deo[i];
    else zatvori(v, "predugačka linija");
  }
}

void obradiVeze() {
  for (Veza& v : veze) {
    if (!v.zauzeta) continue;
    procitaj(v);
    if (!v.zauzeta) continue;
    if (!v.klijent.connected()) zatvori(v, "čvor je prekinuo");
    // Ploča bez struje ne javi da odlazi; to možemo da zaključimo samo po tišini.
    else if (millis() - v.vreme > OFFLINE_MS) zatvori(v, "15 s bez ispravne poruke");
  }
}

// HTTP: browser

// Odgovor nepoznate dužine šaljemo deo po deo. Tako u memoriji nikad nije ceo
// JSON (oko 7 KB za /history), nego najviše jedan mali bafer.
char httpBafer[1024];
size_t httpDuzina;

void zapocniJson() {
  webServer.sendHeader("Cache-Control", "no-store");
  webServer.setContentLength(CONTENT_LENGTH_UNKNOWN);
  webServer.send(200, "application/json", "");
  httpBafer[0] = '[';
  httpDuzina = 1;
}

// Pre svakog novog elementa: ako za njega nema mesta, pošalji ono što je skupljeno.
char* mestoZaElement(bool prvi) {
  if (httpDuzina + MAX_JSON_MERENJA + 1 > sizeof(httpBafer)) {
    webServer.sendContent(httpBafer, httpDuzina);
    httpDuzina = 0;
  }
  if (!prvi) httpBafer[httpDuzina++] = ',';
  return httpBafer + httpDuzina;
}

void zavrsiJson() {
  httpBafer[httpDuzina++] = ']';
  webServer.sendContent(httpBafer, httpDuzina);
  webServer.sendContent("");            // prazan deo označava kraj odgovora
}

void handleRoot() {
  webServer.sendHeader("Cache-Control", "no-store");
  webServer.send_P(200, "text/html; charset=utf-8", DASHBOARD_HTML);
}

void handleData() {
  zapocniJson();
  bool prvi = true;
  for (const Cvor& c : mreza.cvorovi) {
    if (!c.id[0]) continue;
    char* mesto = mestoZaElement(prvi);
    httpDuzina += stanje_u_json(c, millis(), mesto, MAX_JSON_MERENJA);
    prvi = false;
  }
  zavrsiJson();
}

void handleHistory() {
  uint32_t pocetak = micros();
  if (!webServer.hasArg("node")) {
    webServer.send(400, "application/json", "{\"error\":\"nedostaje parametar node, npr. /history?node=node-1\"}");
    return;
  }
  const Cvor* c = mreza.nadji(webServer.arg("node").c_str());
  if (!c) {
    webServer.send(404, "application/json", "{\"error\":\"nepoznat čvor\"}");
    return;
  }
  zapocniJson();
  uint32_t sada = millis();
  for (uint8_t i = 0; i < c->istorija.broj; i++) {
    char* mesto = mestoZaElement(i == 0);
    httpDuzina += merenje_u_json(c->istorija.od_najstarijeg(i), sada, mesto, MAX_JSON_MERENJA);
  }
  zavrsiJson();
  poslednjiHistoryUs = micros() - pocetak;
  maxHistoryUs = max(maxHistoryUs, poslednjiHistoryUs);
}

void handleStats() {
  uint8_t tcp = 0;
  for (const Veza& v : veze) tcp += v.zauzeta;
  char json[400];
  snprintf(json, sizeof(json),
           "{\"uptime_s\":%lu,\"free_heap\":%lu,\"min_free_heap\":%lu,\"max_alloc_heap\":%lu,"
           "\"history_buffers_bytes\":%u,\"tcp_clients\":%u,\"wifi_stations\":%u,"
           "\"messages\":%lu,\"rejected\":%lu,\"history_last_ms\":%.1f,\"history_max_ms\":%.1f,\"loop_max_ms\":%.1f}",
           (unsigned long)(millis() / 1000), (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMinFreeHeap(),
           (unsigned long)ESP.getMaxAllocHeap(), (unsigned)(sizeof(KruzniBafer) * MAX_CVOROVA), tcp,
           WiFi.softAPgetStationNum(), (unsigned long)brojPoruka, (unsigned long)odbacenePoruke,
           poslednjiHistoryUs / 1000.0, maxHistoryUs / 1000.0, maxPetljaUs / 1000.0);
  maxHistoryUs = maxPetljaUs = 0;       // maksimum važi od prošlog poziva /stats
  webServer.sendHeader("Cache-Control", "no-store");
  webServer.send(200, "application/json", json);
}

// setup i loop

void setup() {
  Serial.begin(115200);

  if (!WiFi.softAP(AP_SSID, AP_PASSWORD, 1, 0, MAX_WIFI)) Serial.println("! AP nije pokrenut");
  Serial.print("AP pokrenut, IP adresa: ");
  Serial.println(WiFi.softAPIP());

  tcpServer.begin();
  tcpServer.setNoDelay(true);

  webServer.on("/", handleRoot);
  webServer.on("/data", handleData);
  webServer.on("/history", handleHistory);
  webServer.on("/stats", handleStats);
  webServer.onNotFound([]() { webServer.send(404, "application/json", "{\"error\":\"nepoznata adresa\"}"); });
  webServer.begin();
}

void loop() {
  uint32_t pocetak = micros();
  primiNoveVeze();
  obradiVeze();
  webServer.handleClient();
  maxPetljaUs = max(maxPetljaUs, (uint32_t)(micros() - pocetak));
}
