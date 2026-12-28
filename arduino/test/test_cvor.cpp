// Testovi logike čvora bez ploče. Poruku čvora čita prava logika gateway-a.
//   g++ -std=gnu++17 -Wall -Wextra test_cvor.cpp -o test_cvor && ./test_cvor
#include <initializer_list>
#include "../cvor/merenje.h"
#include "../gateway/mreza.h"

int gresaka = 0, provera = 0;
#define PROVERI(uslov) do { provera++; if (!(uslov)) { gresaka++; printf("PALO, linija %d: %s\n", __LINE__, #uslov); } } while (0)

const int N = 1024;
int32_t uzorci[2 * N];

// Desni kanal: sinus od 1000 Hz sa stalnim pomerajem. Levi kanal: tišina (0 ili -1).
void sinus(double amplituda, int pomeraj) {
  for (int i = 0; i < N; i++) {
    uzorci[2 * i] = -(i % 2);
    uzorci[2 * i + 1] = (int32_t)((uint32_t)(int32_t)(amplituda * sin(2 * M_PI * 1000 * i / 16000) + pomeraj) << 8);
  }
}
bool blizu(float a, double b, double greska) { return fabs(a - b) <= greska; }

Mreza m;

int main() {
  // RMS sinusa je amplituda / koren(2), a stalni pomeraj ne sme da utiče
  for (int pomeraj : {0, 50000, -300000}) {
    sinus(100000, pomeraj);
    PROVERI(blizu(rms(uzorci, N, 1), 100000 / sqrt(2.0), 10));
  }
  sinus(8388607, 0);                                    // najglasniji mogući sinus
  PROVERI(blizu(u_dbfs(rms(uzorci, N, 1)), -3.01, 0.02));
  sinus(838860.7, 0);                                   // 10 puta manja amplituda je 20 dB tiše
  PROVERI(blizu(u_dbfs(rms(uzorci, N, 1)), -23.01, 0.02));
  PROVERI(isnan(u_dbfs(rms(uzorci, N, 0))));            // mrtav kanal
  sinus(0, 12345);
  PROVERI(isnan(u_dbfs(rms(uzorci, N, 1))));            // samo pomeraj, bez zvuka
  for (int i = 0; i < N; i++) uzorci[2 * i + 1] = i % 2 ? INT32_MAX : INT32_MIN;
  PROVERI(blizu(u_dbfs(rms(uzorci, N, 1)), 0, 0.01));   // najveći mogući zbir ne sme da prekorači

  // Poruka čvora mora da prođe kroz gateway bez izmene vrednosti
  char s[256];
  Ocitavanje o{1830, 23.456f, 41.2f, 1004.63f, -38.54f, -52};
  size_t n = napravi_poruku("node-1", o, s, sizeof(s));
  PROVERI(n == strlen(s) && s[n - 1] == '\n');
  printf("%s", s);
  s[n - 1] = '\0';
  Cvor* c = m.primi(s, 0);
  PROVERI(c);
  if (c) {
    const int16_t ocekivano[] = {1830, 2346, 4120, 10046, -385, -52};
    for (int i = 0; i < BROJ_POLJA; i++) PROVERI(c->poslednje.v[i] == ocekivano[i]);
  }
  Ocitavanje kvar{10, NAN, NAN, NAN, NAN, 0};
  n = napravi_poruku("node-2", kvar, s, sizeof(s));
  printf("%s", s);
  s[n - 1] = '\0';
  c = m.primi(s, 0);
  PROVERI(c);
  if (c) PROVERI(c->poslednje.v[TEMP] == NEMA && c->poslednje.v[BUKA] == NEMA && c->poslednje.v[LDR] == 10);

  // Adaptivno slanje
  Ocitavanje a = o;
  PROVERI(!znacajna_promena(a, o) && !znacajna_promena(kvar, kvar));
  a.buka += 7;       PROVERI(znacajna_promena(a, o)); a = o;
  a.temp -= 0.4f;    PROVERI(znacajna_promena(a, o)); a = o;
  a.ldr += 151;      PROVERI(znacajna_promena(a, o)); a = o;
  a.temp = NAN;      PROVERI(znacajna_promena(a, o) && znacajna_promena(o, a)); a = o;
  a.pritisak += 50;  PROVERI(!znacajna_promena(a, o));

  printf("%d provera, %d gresaka\n", provera, gresaka);
  return gresaka != 0;
}
