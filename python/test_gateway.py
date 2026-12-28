"""Brzi testovi gateway logike. Pokretanje: python python/test_gateway.py"""
import json
import unittest

from gateway import KruzniBafer, Mreza


def poruka(node="node-1", **polja):
    osnovno = {"node_id": node, "ldr_raw": 100, "temp_c": 20.0, "humidity_pct": 40.0,
               "pressure_hpa": 1004.0, "sound_db": -50.0, "rssi": -50}
    return json.dumps({**osnovno, **polja})


class TestBafer(unittest.TestCase):
    def test_nepun(self):
        b = KruzniBafer(3)
        self.assertEqual(list(b.od_najstarijeg()), [])
        b.dodaj(1); b.dodaj(2)
        self.assertEqual(list(b.od_najstarijeg()), [1, 2])

    def test_prepisuje_najstarije(self):
        b = KruzniBafer(3)
        for i in range(1, 9):
            b.dodaj(i)
        self.assertEqual(list(b.od_najstarijeg()), [6, 7, 8])
        self.assertEqual(len(b.mesta), 3)


class TestMreza(unittest.TestCase):
    def test_istorija_staje_na_60_i_pokriva_5_minuta(self):
        m = Mreza()
        for s in range(0, 1001):                    # 1000 s, poruka svake sekunde
            m.primi(poruka(ldr_raw=s), s)
        h = m.history("node-1", 1000)
        self.assertEqual(len(h), 60)
        self.assertEqual([x["ldr_raw"] for x in h], list(range(705, 1001, 5)))
        self.assertEqual((h[0]["age_s"], h[-1]["age_s"]), (295, 0))

    def test_kratka_buka_ostaje_u_istoriji(self):
        m = Mreza()
        for s in range(0, 11):
            m.primi(poruka(sound_db=-10.0 if s == 3 else -50.0), s)
        self.assertEqual([x["sound_db"] for x in m.history("node-1", 10)], [-50, -10, -50])

    def test_cvorovi_se_ne_mesaju(self):
        m = Mreza()
        for n in range(1, 6):
            m.primi(poruka(f"node-{n}", ldr_raw=n), 0)
        self.assertEqual([x["ldr_raw"] for x in m.data(0)], [1, 2, 3, 4, 5])
        self.assertEqual(m.history("node-3", 0)[0]["ldr_raw"], 3)
        with self.assertRaises(ValueError):
            m.primi(poruka("node-6"), 0)

    def test_status(self):
        m = Mreza()
        m.primi(poruka(), 0)
        self.assertEqual([m.data(t)[0]["status"] for t in (4.9, 5, 14.9, 15)],
                         ["online", "stale", "stale", "offline"])

    def test_neispravan_senzor_i_poruke(self):
        m = Mreza()
        m.primi(poruka(temp_c=None), 0)
        m.primi(poruka("node-2", temp_c=float("nan"), rssi="x"), 0)
        json.dumps(m.data(0), allow_nan=False)      # puca ako je NaN prošao
        self.assertIsNone(m.data(0)[1]["temp_c"])
        for losa in ("", "{", "[]", "5", '{"temp_c":1}', poruka("<b>"), '{"node_id":"node-1","temp_c":nan}', b"\xff"):
            with self.assertRaises(ValueError):
                m.primi(losa, 0)

    def test_posle_odsustva_nema_naglog_upisa(self):
        m = Mreza()
        m.primi(poruka(), 0)
        for s in (100, 101, 102, 105):
            m.primi(poruka(), s)
        self.assertEqual([x["age_s"] for x in m.history("node-1", 105)], [105, 5, 0])


if __name__ == "__main__":
    unittest.main()
