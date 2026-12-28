# Senzorska mreža sa 5 čvorova i istorijskim grafovima

Projekat 11 iz predmeta *Tehnologije prikupljanja podataka i senzorske mreže*.

Pet ploča XIAO ESP32-S3 meri temperaturu, vlažnost, pritisak, osvetljenost i nivo buke u različitim prostorijama. Šesta ploča pravi WiFi mrežu, čuva poslednjih 5 minuta merenja i prikazuje ih u browseru kao tabelu i grafove. Sistem radi bez interneta, spoljnih servisa i JavaScript biblioteka.

![Dashboard sa podacima iz simulatora](docs/dashboard.jpg)

*Dashboard sa podacima iz simulatora. Čvor `node-3` je namerno bio ugašen, pa se na grafu vidi rupa.*

> **Stanje:** oba programa se kompajliraju za XIAO ESP32-S3, a logika je testirana bez ploča. Provera na hardveru i merenje opterećenja tek predstoje.

## Kako radi

```mermaid
flowchart LR
  C["5 čvorova (STA)<br/>BME280, LDR, INMP441"] -- "TCP 8080<br/>JSON, 1 poruka/s" --> G
  subgraph G["Gateway (AP), 192.168.4.1"]
    S["poslednje stanje"]
    B["kružni bafer<br/>60 merenja po čvoru"]
  end
  S -- "/data" --> W["Browser<br/>tabela i grafovi"]
  B -- "/history" --> W
```

- **Buka** se računa na čvoru kao RMS blokova od 64 ms i izražava u dBFS. Vrednosti nisu kalibrisane i služe za poređenje prostorija.
- **Istorija** se upisuje na 5 s u kružni bafer fiksne veličine. Jedno merenje zauzima 16 bajtova, a svih 5 istorija 4820 bajtova.
- **Status čvora** je `online` do 5 s od poslednje poruke, zatim `stale`, a posle 15 s `offline`.
- **Grafove** crta browser na `<canvas>` elementu, čistim JavaScript-om.

## Hardver

6 × XIAO ESP32-S3: 1 gateway bez senzora i 5 čvorova. Na svakom čvoru:

| Senzor | Meri | Povezivanje |
| --- | --- | --- |
| BME280 | Temperatura, vlažnost, pritisak | I2C: D4 (SDA), D5 (SCL) |
| LDR | Osvetljenost | A0, jumper JP1 |
| INMP441 | Nivo buke | I2S: D3 (WS), D8 (SCK), D9 (SD) |

## Pokretanje bez ploča

Potreban je Python 3.10 ili noviji, bez dodatnih paketa. Komande se pokreću iz glavnog foldera projekta, svaka u svom terminalu:

```
python python/gateway.py
python python/simulator.py
```

Zatim otvoriti <http://localhost:8000/>. Za brže punjenje grafova gateway pokrenuti sa `--razmak 1`.

Simulator može da izazove i kvarove, 10 s posle povezivanja čvora:

| Opcija | Šta se dešava |
| --- | --- |
| `--kvar gasi:node-3` | Čvor ostaje bez struje na 20 s |
| `--kvar null:node-2` | BME280 ne odgovara 20 s |
| `--kvar linija:node-4` | Jedna poruka stiže iz dva dela |

Sa `--adaptivno` čvorovi šalju samo kad se vrednost značajno promeni, a najređe na 4 s.

## Pokretanje na pločama

1. U Arduino IDE instalirati **esp32** (Espressif) verzije 3.x i biblioteku **Adafruit BME280 Library** sa zavisnostima.
2. Izabrati ploču **XIAO_ESP32S3**.
3. Na jednu ploču ubaciti `arduino/gateway/gateway.ino`.
4. Na ostale ubaciti `arduino/cvor/cvor.ino`. Pre svake ploče promeniti `NODE_ID`, od `node-1` do `node-5`.
5. Povezati se na WiFi `TPPISM-Gateway11` (lozinka `12345678`) i otvoriti <http://192.168.4.1/>.

Čvor ispisuje merenja i na Serial Monitor (115200), pa može da se proveri i bez gateway-a.

## HTTP API

| Adresa | Vraća |
| --- | --- |
| `/` | Dashboard |
| `/data` | Poslednje merenje i status svih čvorova |
| `/history?node=node-1` | Istoriju jednog čvora, od najstarijeg merenja |
| `/stats` | Memoriju, broj veza i vremena odziva (samo na ploči) |

Primer jednog elementa iz `/history`:

```json
{"age_s":4.3,"ldr_raw":2852,"temp_c":25.48,"humidity_pct":34.80,"pressure_hpa":1003.9,"sound_db":-43.5,"rssi":-56}
```

`age_s` je starost merenja u sekundama, jer ploča bez interneta ne zna tačno vreme. Kad senzor ne radi, vrednost je `null`.

## Merenje opterećenja

Na laptopu povezanom na WiFi gateway-a:

```
python python/merenje.py                  # 1 browser, 60 s
python python/merenje.py --browsera 3     # 3 browsera istovremeno
python python/merenje.py --tabela         # svi dosadašnji rezultati
```

Svako merenje dodaje jedan red u `merenja/opterecenje.csv`: slobodnu memoriju, vreme odziva, broj grešaka i broj poruka u sekundi.

## Struktura projekta

```
arduino/
  gateway/              program za gateway ploču
    gateway.ino         WiFi, TCP prijem i web server
    mreza.h             kružni bafer, status i JSON
    dashboard.h         stranica za ploču (generisan fajl)
  cvor/                 program za senzorske čvorove
    cvor.ino            senzori, WiFi i slanje
    merenje.h           RMS, poruka i adaptivno slanje
  test/                 testovi C++ logike bez ploče
python/
  simulator.py          simulira 5 čvorova
  gateway.py            gateway na računaru
  dashboard.html        stranica sa tabelom i grafovima
  napravi_header.py     pravi dashboard.h iz dashboard.html
  merenje.py            merenje opterećenja gateway-a
  prijemnik.py          ispisuje primljene poruke, za proveru simulatora
  test_gateway.py       testovi gateway logike
docs/                   slike za README
```

Posle izmene `dashboard.html` pokrenuti `python python/napravi_header.py` i ponovo ubaciti gateway na ploču.

## Testovi

```
python python/test_gateway.py
```

C++ testovi traže `g++`:

```
cd arduino/test
g++ -std=gnu++17 test_mreza.cpp -o test_mreza && ./test_mreza
g++ -std=gnu++17 test_cvor.cpp -o test_cvor && ./test_cvor
```

## Ograničenja

- Istorija je u RAM-u i briše se kad se gateway ugasi.
- Web server na ploči opslužuje jednog klijenta u jednom trenutku.
- Veza nije šifrovana osim na nivou WiFi mreže, a lozinka je upisana u kod.
