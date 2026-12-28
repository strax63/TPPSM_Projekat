#!/usr/bin/env python3
"""Gateway na laptopu (korak 2): proba logike koja kasnije ide na ESP32.

    čvorovi --TCP 8080--> gateway --HTTP 8000--> browser

    /                      stranica (dashboard.html, dolazi u koraku 3)
    /data                  poslednje stanje svih čvorova
    /history?node=node-1   istorija jednog čvora, od najstarijeg ka najnovijem

Na ploči će HTTP biti na portu 80; ovde je 8000 jer je 80 na laptopu često zauzet.
"""
import argparse
import json
import math
import os
import re
import selectors
import socket
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlsplit

MAX_CVOROVA = 5
MAX_TCP_VEZA = 6            # 5 čvorova + 1 rezerva za čvor koji se vraća posle reseta
DUZINA_ISTORIJE = 60        # mesta u kružnom baferu, po čvoru
RAZMAK_UPISA_S = 5.0        # 60 x 5 s = 5 minuta istorije
STALE_S = 5.0
OFFLINE_S = 15.0            # posle ovoliko tišine zatvaramo i TCP vezu
MAX_LINIJA = 256            # duža linija od ovoga nije naša poruka

POLJA = ("ldr_raw", "temp_c", "humidity_pct", "pressure_hpa", "sound_db", "rssi")
ISPRAVAN_ID = re.compile(r"[A-Za-z0-9_-]{1,15}")
STRANICA = Path(__file__).with_name("dashboard.html")


def ispisi(tekst):
    print(f"[{time.strftime('%H:%M:%S')}] {tekst}", flush=True)


# ---------------------------------------------------------------- podaci

class KruzniBafer:
    """Niz fiksne dužine. Kad se napuni, novi podatak prepisuje najstariji."""

    def __init__(self, duzina):
        self.mesta = [None] * duzina    # sva memorija se zauzima odmah
        self.sledeci = 0                # gde ide sledeći upis
        self.broj = 0                   # koliko je mesta popunjeno

    def dodaj(self, podatak):
        self.mesta[self.sledeci] = podatak
        self.sledeci = (self.sledeci + 1) % len(self.mesta)     # posle poslednjeg opet nulto mesto
        self.broj = min(self.broj + 1, len(self.mesta))

    def od_najstarijeg(self):
        pocetak = (self.sledeci - self.broj) % len(self.mesta)
        for i in range(self.broj):
            yield self.mesta[(pocetak + i) % len(self.mesta)]


class StanjeCvora:
    def __init__(self, sada):
        self.poslednje = {}
        self.vreme = sada
        self.istorija = KruzniBafer(DUZINA_ISTORIJE)
        self.sledeci_upis = sada        # prva poruka se odmah upisuje
        self.max_buka = None            # najglasnije od prošlog upisa


class Mreza:
    """Sve što gateway zna o čvorovima. Vreme se prosleđuje spolja zbog testova."""

    def __init__(self, razmak_upisa=RAZMAK_UPISA_S):
        self.razmak_upisa = razmak_upisa
        self.cvorovi = {}
        self.lock = threading.Lock()    # TCP i HTTP rade u različitim thread-ovima

    def primi(self, linija, sada):
        """Obradi jednu JSON liniju. Vraća node_id, ili baca ValueError."""
        poruka = json.loads(linija)
        node_id = poruka.get("node_id") if isinstance(poruka, dict) else None
        if not isinstance(node_id, str) or not ISPRAVAN_ID.fullmatch(node_id):
            raise ValueError("nema ispravnog node_id")
        vrednosti = {polje: broj_ili_none(poruka.get(polje)) for polje in POLJA}

        with self.lock:
            cvor = self.cvorovi.get(node_id)
            if cvor is None:
                if len(self.cvorovi) >= MAX_CVOROVA:
                    raise ValueError(f"već ima {MAX_CVOROVA} čvorova, {node_id} se ignoriše")
                cvor = self.cvorovi[node_id] = StanjeCvora(sada)
            cvor.poslednje, cvor.vreme = vrednosti, sada

            buka = vrednosti["sound_db"]
            if buka is not None:
                cvor.max_buka = buka if cvor.max_buka is None else max(cvor.max_buka, buka)

            if sada >= cvor.sledeci_upis:
                # Za buku čuvamo maksimum od prošlog upisa; inače bi pljesak
                # između dva upisa nestao iz istorije.
                cvor.istorija.dodaj((sada, {**vrednosti, "sound_db": cvor.max_buka}))
                cvor.max_buka = None
                cvor.sledeci_upis += self.razmak_upisa
                if cvor.sledeci_upis <= sada:           # čvor je bio odsutan
                    cvor.sledeci_upis = sada + self.razmak_upisa
        return node_id

    def data(self, sada):
        with self.lock:
            return [{"node_id": node_id, **c.poslednje, "status": status(sada - c.vreme),
                     "age_s": round(sada - c.vreme, 1)}
                    for node_id, c in sorted(self.cvorovi.items())]

    def history(self, node_id, sada):
        """Istorija čvora, ili None ako čvor nije poznat.

        Ploča nema tačan sat (nema interneta), pa umesto datuma šaljemo age_s:
        pre koliko sekundi je merenje upisano.
        """
        with self.lock:
            cvor = self.cvorovi.get(node_id)
            if cvor is None:
                return None
            return [{"age_s": round(sada - vreme, 1), **vrednosti}
                    for vreme, vrednosti in cvor.istorija.od_najstarijeg()]


def broj_ili_none(x):
    ok = isinstance(x, (int, float)) and not isinstance(x, bool) and math.isfinite(x)
    return x if ok else None


def status(starost):
    return "online" if starost < STALE_S else "stale" if starost < OFFLINE_S else "offline"


# ------------------------------------------------------------- TCP: čvorovi

class Veza:
    def __init__(self, sock, adresa, sada):
        self.sock = sock
        self.ime = f"{adresa[0]}:{adresa[1]}"
        self.bafer = b""                # deo linije koji je do sada stigao
        self.node_id = None
        self.vreme = sada


class TcpPrijem:
    """Jedna petlja za sve čvorove, kao loop() na ploči: nijedan čvor je ne blokira."""

    def __init__(self, mreza, host, port):
        self.mreza = mreza
        self.veze = []
        self.server = socket.create_server((host, port))
        self.server.setblocking(False)
        self.sel = selectors.DefaultSelector()
        self.sel.register(self.server, selectors.EVENT_READ, None)

    def zatvori(self, veza, razlog):
        ispisi(f"- {veza.node_id or veza.ime}: veza zatvorena ({razlog})")
        self.sel.unregister(veza.sock)
        veza.sock.close()
        self.veze.remove(veza)

    def nova_veza(self, sada):
        try:
            sock, adresa = self.server.accept()
        except OSError:
            return
        if len(self.veze) >= MAX_TCP_VEZA:
            ispisi(f"! odbijena veza {adresa[0]}:{adresa[1]}, svi slotovi su zauzeti")
            sock.close()
            return
        sock.setblocking(False)
        veza = Veza(sock, adresa, sada)
        self.veze.append(veza)
        self.sel.register(sock, selectors.EVENT_READ, veza)

    def procitaj(self, veza, sada):
        try:
            deo = veza.sock.recv(1024)
        except BlockingIOError:
            return
        except OSError:
            deo = b""
        if not deo:
            self.zatvori(veza, "čvor je prekinuo")
            return
        veza.bafer += deo
        # Obradi samo cele linije; ostatak čeka u baferu sledeći deo.
        while b"\n" in veza.bafer:
            linija, veza.bafer = veza.bafer.split(b"\n", 1)
            if linija.strip():
                self.obradi(veza, linija, sada)
        if len(veza.bafer) > MAX_LINIJA:
            self.zatvori(veza, "predugačka linija")

    def obradi(self, veza, linija, sada):
        try:
            node_id = self.mreza.primi(linija, sada)
        except ValueError as greska:        # obuhvata i neispravan JSON i pogrešan UTF-8
            ispisi(f"! odbačena poruka od {veza.node_id or veza.ime}: {greska}")
            return
        veza.vreme = sada                   # samo ispravna poruka produžava život vezi
        if veza.node_id != node_id:
            veza.node_id = node_id
            ispisi(f"+ {node_id} povezan")
            # Isti čvor na novoj vezi znači da je stara mrtva.
            for stara in [v for v in self.veze if v is not veza and v.node_id == node_id]:
                self.zatvori(stara, "zamenjena novom")

    def korak(self):
        dogadjaji = self.sel.select(timeout=0.5)
        sada = time.monotonic()
        for kljuc, _ in dogadjaji:
            if kljuc.data is None:
                self.nova_veza(sada)
            elif kljuc.data in self.veze:   # možda je zatvorena u ovom istom prolazu
                self.procitaj(kljuc.data, sada)
        for veza in list(self.veze):
            if sada - veza.vreme > OFFLINE_S:
                self.zatvori(veza, f"{OFFLINE_S:.0f} s bez ispravne poruke")


# ------------------------------------------------------------ HTTP: browser

class HttpObrada(BaseHTTPRequestHandler):
    mreza = None

    def do_GET(self):
        url = urlsplit(self.path)
        sada = time.monotonic()
        if url.path == "/":
            if STRANICA.exists():
                self.odgovori(200, STRANICA.read_bytes(), "text/html; charset=utf-8")
            else:
                self.odgovori(200, POCETNA.encode(), "text/html; charset=utf-8")
        elif url.path == "/data":
            self.json(200, self.mreza.data(sada))
        elif url.path == "/history":
            node_id = parse_qs(url.query).get("node", [""])[0]
            if not node_id:
                self.json(400, {"error": "nedostaje parametar node, npr. /history?node=node-1"})
                return
            istorija = self.mreza.history(node_id, sada)
            if istorija is None:
                self.json(404, {"error": "nepoznat čvor"})
            else:
                self.json(200, istorija)
        else:
            self.json(404, {"error": "nepoznata adresa"})

    def json(self, kod, sadrzaj):
        telo = json.dumps(sadrzaj, ensure_ascii=False, separators=(",", ":")).encode()
        self.odgovori(kod, telo, "application/json; charset=utf-8")

    def odgovori(self, kod, telo, tip):
        self.send_response(kod)
        self.send_header("Content-Type", tip)
        self.send_header("Content-Length", str(len(telo)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(telo)

    def log_message(self, *_):
        pass        # bez ispisa svakog zahteva; dashboard ih šalje svake sekunde


class HttpServer(ThreadingHTTPServer):
    # Na Windows-u bi True dozvolio da dva programa tiho dele isti port.
    allow_reuse_address = os.name != "nt"
    daemon_threads = True


POCETNA = """<!DOCTYPE html><meta charset="utf-8"><title>Gateway</title>
<h1>Gateway radi</h1><p>Dashboard dolazi u koraku 3.</p><ul><li><a href="/data">/data</a>""" + "".join(
    f'<li><a href="/history?node=node-{n}">/history?node=node-{n}</a>' for n in range(1, MAX_CVOROVA + 1)) + "</ul>"


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stderr.reconfigure(encoding="utf-8")
    p = argparse.ArgumentParser(description="Gateway na laptopu za Projekat 11.")
    p.add_argument("--host", default="127.0.0.1", help="0.0.0.0 dozvoljava pristup i sa drugih uređaja u mreži")
    p.add_argument("--port", type=int, default=8080, help="TCP port za čvorove (podrazumevano: 8080)")
    p.add_argument("--http-port", type=int, default=8000, help="port za browser (podrazumevano: 8000)")
    p.add_argument("--razmak", type=float, default=RAZMAK_UPISA_S,
                   help="razmak upisa u istoriju u sekundama (podrazumevano: 5; za brzu probu npr. 1)")
    args = p.parse_args()
    if args.razmak <= 0:
        p.error("--razmak mora biti veći od 0")

    mreza = Mreza(args.razmak)
    HttpObrada.mreza = mreza
    try:
        tcp = TcpPrijem(mreza, args.host, args.port)
        http = HttpServer((args.host, args.http_port), HttpObrada)
    except OSError as greska:
        sys.exit(f"Port je zauzet ili nedostupan (da li već radi prijemnik.py ili drugi gateway?): {greska}")
    threading.Thread(target=http.serve_forever, daemon=True).start()

    ispisi(f"Čvorovi: TCP port {args.port}. Browser: http://localhost:{args.http_port}/  Ctrl+C za izlaz.")
    try:
        while True:
            tcp.korak()
    except KeyboardInterrupt:
        ispisi("Kraj.")


if __name__ == "__main__":
    main()
