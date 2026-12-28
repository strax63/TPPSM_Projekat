#!/usr/bin/env python3
"""Probni prijemnik: samo za proveru simulatora (korak 1).

Radi isto što i gateway iz vežbe 11: sluša na TCP portu 8080 i ispisuje svaku
liniju. Uz to proverava da li poruka ima sva polja. U koraku 2 ga menja gateway.py.
"""
import json
import socket
import sys
import threading
import time

PORT = 8080
POLJA = {"node_id", "ldr_raw", "temp_c", "humidity_pct", "pressure_hpa", "sound_db", "rssi"}


def opsluzi(veza, adresa):
    print(f"+ nova veza sa porta {adresa[1]}", flush=True)
    try:
        # makefile() sam čeka ceo red, čak i kad stigne iz više delova.
        with veza, veza.makefile(encoding="utf-8") as redovi:
            for red in redovi:
                try:
                    ok = set(json.loads(red)) == POLJA
                except (json.JSONDecodeError, TypeError):
                    ok = False
                print(f"{time.strftime('%H:%M:%S')} {'OK    ' if ok else 'GREŠKA'} {red.strip()}", flush=True)
    except OSError:
        pass
    print(f"- prekinuta veza sa porta {adresa[1]}", flush=True)


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    with socket.create_server(("127.0.0.1", PORT)) as server:
        server.settimeout(0.5)      # da Ctrl+C radi i dok čekamo novu vezu
        print(f"Slušam na portu {PORT}. Ctrl+C za izlaz.", flush=True)
        try:
            while True:
                try:
                    veza, adresa = server.accept()
                except TimeoutError:
                    continue
                veza.settimeout(None)
                threading.Thread(target=opsluzi, args=(veza, adresa), daemon=True).start()
        except KeyboardInterrupt:
            print("Kraj.")


if __name__ == "__main__":
    main()
