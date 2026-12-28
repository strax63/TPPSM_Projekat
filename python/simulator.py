#!/usr/bin/env python3
"""Simulator 5 senzorskih (STA) čvorova za Projekat 11.

Svaki čvor je poseban thread sa sopstvenom TCP vezom ka gateway-u, isto kao
prava ploča sa programom iz vežbe 11 (vezba11b_sta_node.ino). Šalje jednu JSON
poruku po liniji.

Primeri:
    python simulator.py                          # 5 čvorova, localhost:8080
    python simulator.py --host 192.168.4.1       # ka pravoj gateway ploči
    python simulator.py --cvorovi 4 5            # samo node-4 i node-5
    python simulator.py --kvar gasi:node-3       # node-3 "ostane bez struje"
"""
import argparse
import json
import random
import socket
import sys
import threading
import time

# "Karakter" svake prostorije: vrednosti oko kojih merenja osciluju.
# sound_db je u dBFS: 0 je maksimum mikrofona, tišina je jako negativna.
# sansa_buke je verovatnoća da u jednoj sekundi počne glasan događaj.
PROSTORIJE = {
    "node-1": {"opis": "učionica",     "temp": 23.5, "vlaga": 45, "ldr": 2600, "buka": -42, "sansa_buke": 0.10, "rssi": -48},
    "node-2": {"opis": "hodnik",       "temp": 20.0, "vlaga": 40, "ldr": 1700, "buka": -48, "sansa_buke": 0.06, "rssi": -60},
    "node-3": {"opis": "laboratorija", "temp": 25.5, "vlaga": 35, "ldr": 2900, "buka": -45, "sansa_buke": 0.03, "rssi": -55},
    "node-4": {"opis": "biblioteka",   "temp": 22.0, "vlaga": 50, "ldr": 2100, "buka": -62, "sansa_buke": 0.01, "rssi": -67},
    "node-5": {"opis": "ostava",       "temp": 17.5, "vlaga": 62, "ldr": 250,  "buka": -65, "sansa_buke": 0.00, "rssi": -76},
}

PERIOD_MERENJA_S = 0.2      # adaptivni režim: koliko često čvor meri
MAX_TISINA_S = 4.0          # adaptivni režim: javi se bar ovoliko često (< 5 s, da ostane "online")
PRAGOVI = {"ldr_raw": 150, "temp_c": 0.3, "sound_db": 6.0}  # promena koja okida slanje

KVAR_POCETAK_S = 10         # kvar počinje ovoliko posle starta čvora
KVAR_TRAJANJE_S = 20        # i traje ovoliko (null i gasi)

ispis_lock = threading.Lock()


def ispisi(tekst):
    with ispis_lock:
        print(f"[{time.strftime('%H:%M:%S')}] {tekst}", flush=True)


class Prostorija:
    """Pravi uverljiva merenja: vrednosti lagano lutaju oko proseka prostorije."""

    def __init__(self, node_id):
        self.p = PROSTORIJE[node_id]
        self.temp = self.p["temp"]
        self.vlaga = self.p["vlaga"]
        self.pritisak = 1004.0
        self.ldr = self.p["ldr"]
        self.buka_do = 0.0          # do kada traje glasan događaj
        self.poslednje = time.monotonic()

    @staticmethod
    def _lutaj(vrednost, prosek, korak, dt):
        # Mali slučajan pomeraj + blago vraćanje ka proseku. Množenje sa dt čini
        # da promena zavisi od proteklog vremena, a ne od broja merenja.
        return vrednost + random.gauss(0, korak) * dt ** 0.5 + (prosek - vrednost) * 0.02 * dt

    def izmeri(self):
        sada = time.monotonic()
        dt = max(sada - self.poslednje, 0.001)
        self.poslednje = sada

        self.temp = self._lutaj(self.temp, self.p["temp"], 0.03, dt)
        self.vlaga = self._lutaj(self.vlaga, self.p["vlaga"], 0.1, dt)
        self.pritisak = self._lutaj(self.pritisak, 1004.0, 0.02, dt)
        self.ldr = self._lutaj(self.ldr, self.p["ldr"], 15, dt)

        if sada > self.buka_do and random.random() < self.p["sansa_buke"] * dt:
            self.buka_do = sada + random.uniform(1, 4)
        buka = self.p["buka"] + random.gauss(0, 1)
        if sada < self.buka_do:
            buka += 25

        return {
            "ldr_raw": int(min(4095, max(0, self.ldr))),   # 12-bitni ADC: 0-4095
            "temp_c": round(self.temp, 2),
            "humidity_pct": round(min(100, max(0, self.vlaga)), 2),
            "pressure_hpa": round(self.pritisak, 2),
            "sound_db": round(min(0, buka), 1),
            "rssi": int(self.p["rssi"] + random.gauss(0, 2)),
        }


def znacajna_promena(novo, staro):
    return any(abs(novo[polje] - staro[polje]) > prag for polje, prag in PRAGOVI.items())


class Cvor(threading.Thread):
    def __init__(self, node_id, args, kvar, stop):
        super().__init__(daemon=True)
        self.node_id = node_id
        self.args = args
        self.kvar = kvar
        self.stop = stop
        self.prostorija = Prostorija(node_id)
        self.veza = None
        self.napustene_veze = []    # veze "ugašene" ploče: namerno ostaju otvorene
        self.poslato = 0

    def povezi(self):
        """Pokušava dok ne uspe, sa pauzom od 2 s (kao u vežbi 11)."""
        while not self.stop.is_set():
            try:
                self.veza = socket.create_connection((self.args.host, self.args.port), timeout=5)
                ispisi(f"{self.node_id} povezan")
                return
            except OSError as greska:
                ispisi(f"{self.node_id} ne može da se poveže ({greska}), pokušava ponovo za 2 s")
                self.stop.wait(2)

    def posalji(self, merenje, prelomi=False):
        linija = (json.dumps({"node_id": self.node_id, **merenje}) + "\n").encode()
        try:
            if prelomi:
                # Prvo stigne pola linije, a ostatak tek posle 3 s.
                pola = len(linija) // 2
                self.veza.sendall(linija[:pola])
                self.stop.wait(3)
                self.veza.sendall(linija[pola:])
            else:
                self.veza.sendall(linija)
            self.poslato += 1
        except OSError as greska:
            ispisi(f"{self.node_id} izgubio vezu ({greska})")
            self.veza.close()
            self.veza = None

    def run(self):
        # Prave ploče se ne uključuju u istoj milisekundi.
        self.stop.wait(random.uniform(0, 1))
        self.povezi()
        start = time.monotonic()
        kvar_ceka = self.kvar is not None
        poslednje_poslato, vreme_slanja = None, 0.0

        while not self.stop.is_set():
            if self.veza is None:
                self.povezi()
                continue

            merenje = self.prostorija.izmeri()
            od_starta = time.monotonic() - start
            prelomi = False

            if kvar_ceka and od_starta >= KVAR_POCETAK_S:
                if self.kvar == "gasi":
                    # Nestanak struje: ploča ućuti, a gateway NE dobija obaveštenje
                    # o prekidu. Zato vezu ne zatvaramo, samo je ostavimo.
                    ispisi(f"{self.node_id} KVAR: ugašen na {KVAR_TRAJANJE_S} s, stara veza ostaje otvorena")
                    self.napustene_veze.append(self.veza)
                    self.veza = None
                    kvar_ceka = False
                    self.stop.wait(KVAR_TRAJANJE_S)
                    ispisi(f"{self.node_id} ponovo uključen")
                    continue
                if self.kvar == "linija":
                    ispisi(f"{self.node_id} KVAR: šalje pola linije, ostatak za 3 s")
                    prelomi = True
                    kvar_ceka = False
                if self.kvar == "null":
                    if od_starta < KVAR_POCETAK_S + KVAR_TRAJANJE_S:
                        # BME280 ne odgovara; LDR i mikrofon i dalje rade.
                        merenje.update(temp_c=None, humidity_pct=None, pressure_hpa=None)
                    else:
                        kvar_ceka = False

            if self.args.adaptivno:
                sada = time.monotonic()
                bez_poredjenja = poslednje_poslato is None or None in (merenje["temp_c"], poslednje_poslato["temp_c"])
                if (sada - vreme_slanja >= MAX_TISINA_S
                        or (bez_poredjenja and sada - vreme_slanja >= self.args.interval)
                        or (not bez_poredjenja and znacajna_promena(merenje, poslednje_poslato))):
                    self.posalji(merenje, prelomi)
                    poslednje_poslato, vreme_slanja = merenje, sada
                self.stop.wait(PERIOD_MERENJA_S)
            else:
                self.posalji(merenje, prelomi)
                self.stop.wait(self.args.interval)


def procitaj_kvar(tekst):
    vrsta, _, node_id = tekst.partition(":")
    if vrsta not in ("null", "gasi", "linija") or node_id not in PROSTORIJE:
        raise argparse.ArgumentTypeError("format je vrsta:čvor, npr. gasi:node-3 (vrste: null, gasi, linija)")
    return node_id, vrsta


def procitaj_argumente():
    p = argparse.ArgumentParser(description="Simulator 5 STA čvorova za Projekat 11.")
    p.add_argument("--host", default="127.0.0.1", help="adresa gateway-a (podrazumevano: ovaj računar)")
    p.add_argument("--port", type=int, default=8080, help="TCP port gateway-a (podrazumevano: 8080)")
    p.add_argument("--interval", type=float, default=1.0, help="razmak između poruka u sekundama (podrazumevano: 1)")
    p.add_argument("--cvorovi", nargs="+", type=int, choices=range(1, 6), default=[1, 2, 3, 4, 5],
                   metavar="N", help="koje čvorove simulirati, npr. --cvorovi 4 5")
    p.add_argument("--adaptivno", action="store_true",
                   help=f"šalji samo kad se vrednost značajno promeni, a najređe na {MAX_TISINA_S:.0f} s")
    p.add_argument("--kvar", action="append", type=procitaj_kvar, default=[], metavar="VRSTA:ČVOR",
                   help=f"kvar počinje posle {KVAR_POCETAK_S} s: null (BME280 ne radi), "
                        "gasi (nestane struje), linija (poruka stigne iz dva dela)")
    args = p.parse_args()
    if args.interval <= 0:
        p.error("--interval mora biti veći od 0")
    args.kvar = dict(args.kvar)
    for node_id in args.kvar:
        if int(node_id[-1]) not in args.cvorovi:
            p.error(f"{node_id} ima zadat kvar, a nije među izabranim čvorovima")
    return args


def main():
    # Da naša slova rade i kad se ispis preusmeri u fajl na Windows-u.
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stderr.reconfigure(encoding="utf-8")
    args = procitaj_argumente()
    stop = threading.Event()
    cvorovi = [Cvor(f"node-{n}", args, args.kvar.get(f"node-{n}"), stop) for n in sorted(set(args.cvorovi))]

    ispisi(f"Simulator: {len(cvorovi)} čvorova -> {args.host}:{args.port}. Ctrl+C za izlaz.")
    for c in cvorovi:
        ispisi(f"  {c.node_id} = {PROSTORIJE[c.node_id]['opis']}")
        c.start()
    try:
        while True:
            time.sleep(10)
            ispisi("poslato: " + ", ".join(f"{c.node_id}={c.poslato}" for c in cvorovi))
    except KeyboardInterrupt:
        stop.set()
        ispisi("Kraj.")


if __name__ == "__main__":
    main()
