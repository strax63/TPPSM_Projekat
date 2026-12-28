// Testovi logike gateway-a bez ploče. Isti slučajevi kao python/test_gateway.py.
//   g++ -std=gnu++17 -Wall -Wextra test_mreza.cpp -o test_mreza && ./test_mreza
#include <initializer_list>
#include "../gateway/mreza.h"

int gresaka = 0, provera = 0;
#define PROVERI(uslov) do { provera++; if (!(uslov)) { gresaka++; printf("PALO, linija %d: %s\n", __LINE__, #uslov); } } while (0)

char poruka_[256];
const char* poruka(const char* id, int ldr = 100, const char* temp = "20.00", const char* buka = "-50.0") {
  snprintf(poruka_, sizeof(poruka_), "{\"node_id\":\"%s\",\"ldr_raw\":%d,\"temp_c\":%s,\"humidity_pct\":40.55,"
           "\"pressure_hpa\":1004.2,\"sound_db\":%s,\"rssi\":-52}", id, ldr, temp, buka);
  return poruka_;
}
Mreza m;
void nova() { m = Mreza(); }

int main() {
  char s[MAX_JSON_MERENJA];

  // Istorija staje na 60 i pokriva 5 minuta
  nova();
  for (int t = 0; t <= 1000; t++) m.primi(poruka("node-1", t), t * 1000);
  Cvor* c = m.nadji("node-1");
  PROVERI(c->istorija.broj == 60);
  for (int i = 0; i < 60; i++) PROVERI(c->istorija.od_najstarijeg(i).v[LDR] == 705 + 5 * i);

  // Kratka buka ostaje u istoriji
  nova();
  for (int t = 0; t <= 10; t++) m.primi(poruka("node-1", 1, "20", t == 3 ? "-10" : "-50"), t * 1000);
  c = m.nadji("node-1");
  PROVERI(c->istorija.broj == 3 && c->istorija.od_najstarijeg(0).v[BUKA] == -500);
  PROVERI(c->istorija.od_najstarijeg(1).v[BUKA] == -100 && c->istorija.od_najstarijeg(2).v[BUKA] == -500);

  // Čvorovi se ne mešaju (bag iz vežbe 12), a šesti se odbija
  nova();
  for (int n = 1; n <= 5; n++) { char id[8]; snprintf(id, sizeof(id), "node-%d", n); PROVERI(m.primi(poruka(id, n), 0)); }
  PROVERI(m.nadji("node-3")->poslednje.v[LDR] == 3 && m.nadji("node-5")->poslednje.v[LDR] == 5);
  PROVERI(!m.primi(poruka("node-6"), 0) && !m.nadji("node-9") && !m.nadji(""));

  // JSON izlaz, sa razmacima (Python) i bez njih (Arduino) na ulazu
  nova();
  m.primi("{\"node_id\": \"node-1\", \"ldr_raw\": 1830, \"temp_c\": -3.05, \"humidity_pct\": 41.2, "
          "\"pressure_hpa\": 1004.6, \"sound_db\": -38.5, \"rssi\": -52}", 1000);
  size_t n = stanje_u_json(*m.nadji("node-1"), 2500, s, sizeof(s));
  PROVERI(n == strlen(s));
  PROVERI(!strcmp(s, "{\"node_id\":\"node-1\",\"ldr_raw\":1830,\"temp_c\":-3.05,\"humidity_pct\":41.20,"
                     "\"pressure_hpa\":1004.6,\"sound_db\":-38.5,\"rssi\":-52,\"status\":\"online\",\"age_s\":1.5}"));
  printf("%s\n", s);

  // Neispravan senzor daje null, a ne nan
  for (const char* lose : {"null", "nan", "inf", "\"x\"", "1e30"}) {
    nova();
    PROVERI(m.primi(poruka("node-1", 7, lose), 0));
    PROVERI(m.nadji("node-1")->poslednje.v[TEMP] == NEMA && m.nadji("node-1")->poslednje.v[LDR] == 7);
    merenje_u_json(m.nadji("node-1")->poslednje, 0, s, sizeof(s));
    PROVERI(strstr(s, "\"temp_c\":null"));
  }

  // Loše poruke se odbacuju
  nova();
  for (const char* losa : {"", "{", "{}", "[]", "x", "{\"temp_c\":1}", "{\"node_id\":5}", "{\"node_id\":\"\"}",
                           "{\"node_id\":\"<b>\"}", "{\"node_id\":\"node-1", "{\"node_id\":\"predugacak-node-id\"}"})
    PROVERI(!m.primi(losa, 0));
  PROVERI(!m.cvorovi[0].id[0]);

  // Status i povratak posle odsustva
  PROVERI(!strcmp(status(4999), "online") && !strcmp(status(5000), "stale"));
  PROVERI(!strcmp(status(14999), "stale") && !strcmp(status(15000), "offline"));
  for (int t : {0, 100, 101, 102, 105}) m.primi(poruka("node-1"), t * 1000);
  PROVERI(m.nadji("node-1")->istorija.broj == 3);

  // millis() se posle 49 dana vraća na nulu
  nova();
  for (int t = 0; t <= 20; t++) m.primi(poruka("node-1", t), 0xFFFFFFFFu - 9999 + t * 1000);
  c = m.nadji("node-1");
  PROVERI(c->istorija.broj == 5);
  for (int i = 0; i < c->istorija.broj; i++) PROVERI(c->istorija.od_najstarijeg(i).v[LDR] == 5 * i);

  // Najduži mogući element mora da stane u MAX_JSON_MERENJA
  Cvor najduzi;
  strcpy(najduzi.id, "node-1234567890");
  najduzi.poslednje.vreme = 0;
  for (int16_t& v : najduzi.poslednje.v) v = -32767;
  n = stanje_u_json(najduzi, 0xFFFFFFFFu, s, sizeof(s));
  printf("najduzi element: %u znakova; istorija svih cvorova: %u bajtova\n", (unsigned)n, (unsigned)(sizeof(KruzniBafer) * MAX_CVOROVA));
  PROVERI(n < MAX_JSON_MERENJA);

  printf("%d provera, %d gresaka\n", provera, gresaka);
  return gresaka != 0;
}
