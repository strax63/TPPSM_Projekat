#!/usr/bin/env python3
"""Merenje opterećenja gateway-a (memorija i vreme odziva), za izveštaj.

Glumi jedan ili više browsera: svaki traži iste podatke istim tempom kao
dashboard.html (/data na 1 s, /history za svaki čvor na 5 s).
Jedno pokretanje dodaje jedan red u merenja/opterecenje.csv.

Laptop mora da bude na WiFi mreži TPPISM-Gateway11:
    python python/merenje.py                     # 1 browser, 60 s
    python python/merenje.py --browsera 3        # 3 browsera istovremeno
    python python/merenje.py --tabela            # samo prikaži dosadašnje rezultate

Kod kuće, uz gateway.py i simulator.py (proba, rezultat se ne čuva):
    python python/merenje.py --adresa localhost:8000 --trajanje 15
"""
import argparse
import csv
import http.client
import json
import socket
import statistics
import sys
import threading
import time
from pathlib import Path
from urllib.parse import quote

CSV_FAJL = Path(__file__).resolve().parent.parent / "merenja" / "opterecenje.csv"
CEKANJE_S = 10
KOLONE = {
    "vreme": "Vreme", "cvorova": "Čvorova", "browsera": "Browsera", "trajanje_s": "Trajanje s",
    "min_slobodno_kb": "Najmanje slobodno KB", "history_medijana_ms": "/history medijana ms",
    "history_p95_ms": "/history 95% ms", "history_max_ms": "/history max ms",
    "data_medijana_ms": "/data medijana ms", "zahteva": "Zahteva", "gresaka": "Grešaka",
    "poruka_u_s": "Poruka/s", "petlja_max_ms": "Petlja max ms",
}


def uzmi(adresa, putanja):
    """Vraća (podaci, trajanje u ms). Meri od otvaranja veze do poslednjeg bajta, kao browser."""
    pocetak = time.perf_counter()
    veza = http.client.HTTPConnection(adresa, timeout=CEKANJE_S)
    try:
        veza.request("GET", putanja)
        odgovor = veza.getresponse()
        telo = odgovor.read()
        trajanje = (time.perf_counter() - pocetak) * 1000
        if odgovor.status != 200:
            raise ValueError(f"{putanja}: HTTP {odgovor.status}")
        return json.loads(telo), trajanje
    finally:
        veza.close()


def u_ipv4(adresa):
    """Prevodi ime u IPv4 adresu jednom, pre merenja.

    Bez ovoga Windows za "localhost" pri svakom zahtevu prvo proba IPv6 i čeka
    oko 2 s, pa bi izmereni odziv bio besmislen.
    """
    ime, _, port = adresa.partition(":")
    return socket.getaddrinfo(ime, None, socket.AF_INET)[0][4][0] + (":" + port if port else "")


GRESKE = (OSError, http.client.HTTPException, ValueError)     # ValueError obuhvata i neispravan JSON


class Rezultati:
    def __init__(self):
        self.lock = threading.Lock()
        self.odziv = {"/data": [], "/history": []}
        self.greske = []

    def meri(self, adresa, putanja):
        try:
            podaci, ms = uzmi(adresa, putanja)
        except GRESKE as greska:
            with self.lock:
                self.greske.append(f"{putanja}: {greska or type(greska).__name__}")
            return None
        with self.lock:
            self.odziv[putanja.split("?")[0]].append(ms)
        return podaci


def krug(posao, razmak, kraj):
    """Ponavlja posao; sledeći počinje tek kad se prethodni završi, kao u dashboard.html."""
    while time.monotonic() < kraj:
        posao()
        time.sleep(max(0, min(razmak, kraj - time.monotonic())))


def pokreni_browsere(adresa, broj, cvorovi, trajanje, rezultati):
    def istorije():
        for node_id in cvorovi:
            if time.monotonic() < kraj:
                rezultati.meri(adresa, "/history?node=" + quote(node_id))

    kraj = time.monotonic() + trajanje
    niti = []
    for _ in range(broj):
        # Dashboard ima dva nezavisna kruga zahteva, pa i ovde svaki browser ima dve niti.
        for posao, razmak in ((lambda: rezultati.meri(adresa, "/data"), 1), (istorije, 5)):
            nit = threading.Thread(target=krug, args=(posao, razmak, kraj), daemon=True)
            nit.start()
            niti.append(nit)
        time.sleep(0.2)         # pravi ljudi ne otvore stranicu u istom trenutku
    return niti


def procenat(vrednosti, p):
    v = sorted(vrednosti)
    return v[min(len(v) - 1, int(len(v) * p))]


def ukratko(x):
    return "–" if x in ("", None) else str(x)


def tabela(redovi):
    print("| " + " | ".join(KOLONE.values()) + " |")
    print("|" + " --- |" * len(KOLONE))
    for red in redovi:
        print("| " + " | ".join(ukratko(red.get(k)) for k in KOLONE) + " |")


def procitaj_csv():
    if not CSV_FAJL.exists():
        return []
    with CSV_FAJL.open(encoding="utf-8-sig", newline="") as f:
        return list(csv.DictReader(f))


def sacuvaj(red):
    CSV_FAJL.parent.mkdir(exist_ok=True)
    novi = not CSV_FAJL.exists()
    # utf-8-sig: da Excel ispravno prikaže naša slova
    with CSV_FAJL.open("a", encoding="utf-8-sig" if novi else "utf-8", newline="") as f:
        pisac = csv.DictWriter(f, KOLONE)
        if novi:
            pisac.writeheader()
        pisac.writerow(red)


def stats(adresa):
    try:
        return uzmi(adresa, "/stats")[0]
    except GRESKE:
        return None


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stderr.reconfigure(encoding="utf-8")
    p = argparse.ArgumentParser(description="Merenje opterećenja gateway-a.")
    p.add_argument("--adresa", default="192.168.4.1", help="adresa gateway-a (podrazumevano: 192.168.4.1)")
    p.add_argument("--browsera", type=int, default=1, help="koliko browsera glumiti (podrazumevano: 1)")
    p.add_argument("--trajanje", type=int, default=60, help="trajanje merenja u sekundama (podrazumevano: 60)")
    p.add_argument("--tabela", action="store_true", help="samo prikaži sačuvane rezultate")
    args = p.parse_args()
    if args.browsera < 1 or args.trajanje < 10:
        p.error("potreban je bar 1 browser i bar 10 sekundi")
    if args.tabela:
        tabela(procitaj_csv())
        return

    try:
        args.adresa = u_ipv4(args.adresa)
        cvorovi = [c["node_id"] for c in uzmi(args.adresa, "/data")[0] if c["status"] == "online"]
    except GRESKE as greska:
        sys.exit(f"Gateway na adresi {args.adresa} ne odgovara ({greska}).\n"
                 "Da li je laptop na WiFi mreži TPPISM-Gateway11?")
    if not cvorovi:
        sys.exit("Gateway radi, ali nijedan čvor nije online.")
    print(f"Online: {', '.join(cvorovi)}. Merim {args.trajanje} s, {args.browsera} x browser...")

    try:
        najkraca = min(len(uzmi(args.adresa, "/history?node=" + quote(c))[0]) for c in cvorovi)
        if najkraca < 60:
            print(f"! Istorija još nije puna ({najkraca} od 60 merenja), pa su odgovori kraći nego inače.\n"
                  "  Za merenja koja mogu da se porede sačekaj 5 minuta od uključivanja čvorova.")
    except GRESKE:
        pass        # isti zahtevi slede u merenju, tamo se greške broje

    prvi = stats(args.adresa)       # uz to resetuje maksimume na ploči
    if prvi is None:
        print("! Nema /stats (Python gateway): meri se samo odziv, a rezultat se ne čuva.")
    ploca = [prvi] if prvi else []

    rezultati = Rezultati()
    pocetak = time.monotonic()
    niti = pokreni_browsere(args.adresa, args.browsera, cvorovi, args.trajanje, rezultati)
    while any(n.is_alive() for n in niti):
        time.sleep(min(5, max(0.5, pocetak + args.trajanje - time.monotonic())))
        if prvi and (s := stats(args.adresa)):
            ploca.append(s)
        print(f"  {min(args.trajanje, time.monotonic() - pocetak):.0f} s: "
              f"{sum(map(len, rezultati.odziv.values()))} odgovora, {len(rezultati.greske)} grešaka")

    history, data = rezultati.odziv["/history"], rezultati.odziv["/data"]
    if not history or not data:
        sys.exit("Nema dovoljno odgovora za rezultat. Greške: " + "; ".join(rezultati.greske[:3]))
    red = {
        "vreme": time.strftime("%Y-%m-%d %H:%M"), "cvorova": len(cvorovi), "browsera": args.browsera,
        "trajanje_s": args.trajanje,
        "history_medijana_ms": round(statistics.median(history)), "history_p95_ms": round(procenat(history, 0.95)),
        "history_max_ms": round(max(history)), "data_medijana_ms": round(statistics.median(data)),
        "zahteva": len(history) + len(data) + len(rezultati.greske), "gresaka": len(rezultati.greske),
    }
    restart = False
    if len(ploca) > 1:
        a, b = ploca[0], ploca[-1]
        restart = any(y["uptime_s"] < x["uptime_s"] for x, y in zip(ploca, ploca[1:]))
        red["min_slobodno_kb"] = round(min(s["free_heap"] for s in ploca) / 1024)
        red["petlja_max_ms"] = round(max(s["loop_max_ms"] for s in ploca[1:]))
        if b["uptime_s"] > a["uptime_s"] and not restart:
            red["poruka_u_s"] = round((b["messages"] - a["messages"]) / (b["uptime_s"] - a["uptime_s"]), 1)

    print()
    tabela([red])
    for tekst in list(dict.fromkeys(rezultati.greske))[:5]:
        print("  greška:", tekst)

    # Red koji nije pošteno izmeren ne sme neprimetno da uđe u izveštaj.
    try:
        na_kraju = [c["node_id"] for c in uzmi(args.adresa, "/data")[0] if c["status"] == "online"]
    except GRESKE:
        na_kraju = None
    if restart:
        print("\n! Gateway se restartovao tokom merenja. Rezultat NIJE sačuvan, ponovi merenje.")
    elif na_kraju is None:
        print("\n! Gateway na kraju merenja nije odgovorio. Rezultat NIJE sačuvan, ponovi merenje.")
    elif na_kraju != cvorovi:
        print(f"\n! Broj čvorova se promenio tokom merenja (na kraju: {na_kraju}). Rezultat NIJE sačuvan.")
    elif len(ploca) > 1:
        sacuvaj(red)
        print(f"\nSačuvano u merenja/{CSV_FAJL.name}. Sva merenja: python python/merenje.py --tabela")


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("\nPrekinuto, ništa nije sačuvano.")
