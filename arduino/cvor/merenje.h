// Logika čvora bez Arduino funkcija: RMS buke, JSON poruka i adaptivno slanje.
// Testira se bez ploče u arduino/test/test_cvor.cpp.
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

// NAN u float polju znači "senzor nije dao vrednost" i u poruci postaje null.
struct Ocitavanje {
  int ldr;
  float temp, vlaga, pritisak, buka;
  int rssi;
};

//  buka

// Ispod ovoga kanal smatramo mrtvim. I u potpunoj tišini INMP441 ima sopstveni
// šum od oko -87 dBFS, što je RMS od nekoliko stotina.
const float MRTAV_KANAL_RMS = 30;

// RMS jednog kanala. Uzorci su naizmenično levi, desni, levi, desni...
// kanal je 0 (levi) ili 1 (desni), n je broj uzoraka po kanalu (najviše 4096).
//
//   RMS = koren( zbir (x - srednja)^2 / n )
//
// Srednja vrednost se oduzima jer mikrofon ima stalni pomeraj koji nije zvuk.
inline float rms(const int32_t* uzorci, int n, int kanal) {
  int64_t zbir = 0;
  for (int i = 0; i < n; i++) zbir += uzorci[2 * i + kanal] >> 8;   // 24-bitni uzorak je u gornjim bitovima
  int32_t srednja = zbir / n;
  int64_t kvadrati = 0;
  for (int i = 0; i < n; i++) {
    int64_t x = (uzorci[2 * i + kanal] >> 8) - srednja;
    kvadrati += x * x;
  }
  return sqrtf((float)kvadrati / n);
}

// Decibeli u odnosu na najveći 24-bitni broj (2^23): 0 je maksimum, tišina je
// jako negativna. Bez kalibracije ovo nije dB SPL, nego služi za poređenje.
inline float u_dbfs(float rms_vrednost) {
  return rms_vrednost < MRTAV_KANAL_RMS ? NAN : 20 * log10f(rms_vrednost / 8388608.0f);
}

// poruka

inline size_t dodaj_broj(char* izlaz, size_t velicina, const char* ime, float x, int decimale) {
  return isfinite(x) ? snprintf(izlaz, velicina, ",\"%s\":%.*f", ime, decimale, (double)x)
                     : snprintf(izlaz, velicina, ",\"%s\":null", ime);
}

// Pravi celu poruku, zajedno sa \n na kraju. Vraća dužinu.
inline size_t napravi_poruku(const char* node_id, const Ocitavanje& o, char* izlaz, size_t velicina) {
  size_t n = snprintf(izlaz, velicina, "{\"node_id\":\"%s\",\"ldr_raw\":%d", node_id, o.ldr);
  n += dodaj_broj(izlaz + n, velicina - n, "temp_c", o.temp, 2);
  n += dodaj_broj(izlaz + n, velicina - n, "humidity_pct", o.vlaga, 2);
  n += dodaj_broj(izlaz + n, velicina - n, "pressure_hpa", o.pritisak, 1);
  n += dodaj_broj(izlaz + n, velicina - n, "sound_db", o.buka, 1);
  n += snprintf(izlaz + n, velicina - n, ",\"rssi\":%d}\n", o.rssi);
  return n;
}

//  adaptivno slanje


const int PRAG_LDR = 150;
const float PRAG_TEMP = 0.3f;
const float PRAG_BUKA = 6.0f;

inline bool promenjeno(float novo, float staro, float prag) {
  if (isnan(novo) != isnan(staro)) return true;              // senzor je prestao ili počeo da radi
  return fabsf(novo - staro) > prag;                    // ako su oba NAN, poređenje daje false
}

inline bool znacajna_promena(const Ocitavanje& novo, const Ocitavanje& staro) {
  return abs(novo.ldr - staro.ldr) > PRAG_LDR || promenjeno(novo.temp, staro.temp, PRAG_TEMP) ||
         promenjeno(novo.buka, staro.buka, PRAG_BUKA);
}
