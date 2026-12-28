// NE MENJATI RUČNO: pravi ga python/napravi_header.py iz python/dashboard.html
#pragma once
#include <Arduino.h>

const char DASHBOARD_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="sr-Latn">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>TPPISM senzorska mreža</title>
<link rel="icon" href="data:,">
<style>
  :root {
    color-scheme: light dark;
    --strana:#f9f9f9; --kartica:#fff; --tekst:#191919; --tekst2:#666; --mreza:#e7e7e7; --osa:#c2c2c2;
    --c1:#257de0; --c2:#f47230; --c3:#00b894; --c4:#f2a600; --c5:#ee7fac;
    --toplo:244,114,48; --glasno:37,125,224;
  }
  @media (prefers-color-scheme: dark) {
    :root {
      --strana:#0b0b0b; --kartica:#191919; --tekst:#efefef; --tekst2:#9c9c9c; --mreza:#303030; --osa:#474747;
      --c1:#338ced; --c2:#e76624; --c3:#00a888; --c4:#d28e05; --c5:#e24d8b;
    }
  }
  * { box-sizing: border-box; }
  body { margin:0 auto; padding:16px; max-width:1200px; background:var(--strana); color:var(--tekst);
         font:15px/1.4 system-ui,-apple-system,"Segoe UI",sans-serif; }
  h1 { font-size:20px; margin:0; }
  h2 { font-size:15px; margin:0; }
  #veza { color:var(--tekst2); margin:2px 0 16px; }
  #veza.greska { color:var(--tekst); font-weight:600; }
  .kartica { background:var(--kartica); border:1px solid var(--mreza); border-radius:8px; padding:12px; }
  .tabela { overflow-x:auto; }
  table { width:100%; border-collapse:collapse; font-variant-numeric:tabular-nums; }
  th { font-weight:400; color:var(--tekst2); font-size:13px; }
  th,td { padding:7px 10px; text-align:right; white-space:nowrap; border-bottom:1px solid var(--mreza); }
  th:first-child,td:first-child,th:nth-child(2),td:nth-child(2) { text-align:left; }
  tr:last-child td { border-bottom:0; }
  tr.offline td:nth-child(n+3) { opacity:.45; }
  .ikona { display:inline-block; width:1.2em; }
  .online .ikona { color:#0aac23; } .stale .ikona { color:#fbb315; } .offline .ikona { color:#dc3c3d; }
  a { color:inherit; }
  .napomena { color:var(--tekst2); font-size:13px; margin:8px 0 20px; }
  #legenda { display:flex; flex-wrap:wrap; gap:8px; margin-bottom:12px; }
  #legenda button { display:flex; align-items:center; gap:8px; min-height:36px; padding:0 12px; cursor:pointer;
    font:inherit; color:var(--tekst); background:var(--kartica); border:1px solid var(--osa); border-radius:18px; }
  #legenda button[aria-pressed=false] { opacity:.45; text-decoration:line-through; }
  #legenda i { width:16px; height:3px; border-radius:2px; }
  #grafovi { display:grid; gap:12px; grid-template-columns:repeat(auto-fit,minmax(min(100%,380px),1fr)); }
  #grafovi .kartica { position:relative; min-width:0; }
  #grafovi small { color:var(--tekst2); font-size:13px; }
  canvas { display:block; width:100%; height:190px; margin-top:6px; touch-action:pan-y; }
  .oblacic { position:absolute; top:52px; display:none; pointer-events:none; padding:6px 10px; font-size:13px;
    background:var(--kartica); border:1px solid var(--osa); border-radius:6px; font-variant-numeric:tabular-nums; }
  .oblacic div { display:flex; align-items:center; gap:8px; white-space:nowrap; }
  .oblacic i { width:12px; height:3px; border-radius:2px; }
  .oblacic span { color:var(--tekst2); }
</style>
</head>
<body>
<h1>TPPISM senzorska mreža</h1>
<p id="veza" role="status">Povezivanje…</p>

<div class="kartica tabela">
  <table>
    <thead><tr><th>Čvor</th><th>Status</th><th>Temperatura °C</th><th>Buka dBFS</th><th>Vlažnost %</th>
      <th>Pritisak hPa</th><th>Svetlo (LDR)</th><th>RSSI dBm</th><th>Istorija</th></tr></thead>
    <tbody id="redovi"></tbody>
  </table>
</div>
<p class="napomena">Jača boja znači topliju, odnosno glasniju prostoriju. Buka nije kalibrisana: 0 je maksimum mikrofona, a tišina je negativnija.</p>

<div id="legenda" role="group" aria-label="Prikazani čvorovi"></div>
<div id="grafovi"></div>

<script>
"use strict";

// ---------------------------------------------------------- podešavanja

// raspon: najmanja visina y ose, da šum od 0,01 °C ne izgleda kao velika promena
const VELICINE = [
  {polje:"temp_c",       ime:"Temperatura", jedinica:"°C",   dec:1, raspon:2},
  {polje:"sound_db",     ime:"Buka",        jedinica:"dBFS", dec:1, raspon:20, dodatak:", najglasnije između dva upisa"},
  {polje:"ldr_raw",      ime:"Svetlo",      jedinica:"LDR, sirova vrednost", dec:0, raspon:400},
  {polje:"humidity_pct", ime:"Vlažnost",    jedinica:"%",    dec:1, raspon:5},
  {polje:"pressure_hpa", ime:"Pritisak",    jedinica:"hPa",  dec:1, raspon:2},
];
const KOLONE = [["temp_c",1],["sound_db",1],["humidity_pct",1],["pressure_hpa",1],["ldr_raw",0],["rssi",0]];
// Bojenje ćelija ima stalnu skalu [od, do], pa ista boja uvek znači istu vrednost.
const BOJENJE = {temp_c:["--toplo",15,30], sound_db:["--glasno",-70,-10]};
const IKONE = {online:"●", stale:"▲", offline:"✕"};
const PROZORI = [60, 120, 300, 600, 1800];      // moguće širine x ose, u sekundama
const IVICA = {levo:48, desno:22, gore:10, dole:22};

// --------------------------------------------------------------- stanje

const istorija = {};            // node_id -> [{t, temp_c, ...}], t je u sekundama po satu browsera
const sakriveni = new Set();
let cvorovi = [];               // poslednji odgovor sa /data
let hover = null;               // pre koliko sekundi je tačka pod mišem, ili null

const $ = id => document.getElementById(id);
const sada = () => performance.now() / 1000;
const css = ime => getComputedStyle(document.documentElement).getPropertyValue(ime).trim();
const broj = (x, dec) => x == null ? "–" :
  x.toLocaleString("sr-Latn", {minimumFractionDigits:dec, maximumFractionDigits:dec, useGrouping:false});

function element(tag, tekst, klasa) {
  const e = document.createElement(tag);
  if (tekst != null) e.textContent = tekst;     // textContent, a ne innerHTML: podaci stižu sa mreže
  if (klasa) e.className = klasa;
  return e;
}

// Boja pripada čvoru: node-3 je uvek treća boja, i kad su ostali sakriveni.
function bojaCvora(id) {
  const n = /([1-5])$/.exec(id);
  return "--c" + (n ? n[1] : cvorovi.findIndex(c => c.node_id === id) % 5 + 1);
}

// ------------------------------------------------------ podaci sa gateway-a

// Web server na ploči opslužuje jednog klijenta u jednom trenutku i neaktivnog čeka do 5 s,
// zato od zahteva odustajemo tek posle 8 s.
async function uzmi(adresa) {
  const odgovor = await fetch(adresa, {signal: AbortSignal.timeout(8000)});
  if (!odgovor.ok) throw new Error(adresa + ": " + odgovor.status);
  return odgovor.json();
}

// Sledeći zahtev se zakazuje tek kad se prethodni završi. Sa setInterval bi se
// zahtevi gomilali kad gateway uspori.
async function petljaData() {
  try {
    cvorovi = (await uzmi("/data")).sort((a, b) => a.node_id.localeCompare(b.node_id));
    const rade = cvorovi.filter(c => c.status === "online").length;
    $("veza").textContent = cvorovi.length ? `${rade} od ${cvorovi.length} čvorova je online` : "Gateway radi, čeka prvi čvor";
    $("veza").className = "";
    crtajTabelu();
    crtajLegendu();
  } catch (greska) {
    $("veza").textContent = "Nema veze sa gateway-om. Prikazani su poslednji primljeni podaci.";
    $("veza").className = "greska";
  }
  crtajSve();
  setTimeout(petljaData, 1000);
}

async function petljaIstorija() {
  // Jedan po jedan čvor, da gateway nikad ne sastavlja 5 velikih odgovora odjednom.
  for (const {node_id} of cvorovi) {
    if (sakriveni.has(node_id)) continue;
    try {
      const niz = await uzmi("/history?node=" + encodeURIComponent(node_id));
      const t = sada();
      istorija[node_id] = niz.map(m => ({...m, t: t - m.age_s}));
    } catch (greska) { /* ostaje stara istorija; o vezi javlja petljaData */ }
  }
  crtajSve();
  setTimeout(petljaIstorija, cvorovi.length ? 5000 : 500);
}

// ------------------------------------------------------- tabela i legenda

const redovi = {};
function crtajTabelu() {
  for (const c of cvorovi) {
    let red = redovi[c.node_id];
    if (!red) {
      red = redovi[c.node_id] = element("tr");
      for (let i = 0; i < KOLONE.length + 3; i++) red.append(element("td"));
      red.cells[0].textContent = c.node_id;
      const veza = element("a", "JSON");
      veza.href = "/history?node=" + encodeURIComponent(c.node_id);
      red.lastChild.append(veza);
    }
    red.className = c.status;
    red.cells[1].replaceChildren(element("span", IKONE[c.status], "ikona"),
      c.status + (c.status === "online" ? "" : `, pre ${Math.round(c.age_s)} s`));
    KOLONE.forEach(([polje, dec], i) => {
      const celija = red.cells[i + 2], v = c[polje];
      celija.textContent = broj(v, dec);
      if (BOJENJE[polje]) {
        const [boja, od, doo] = BOJENJE[polje];
        const jacina = v == null ? 0 : Math.min(1, Math.max(0, (v - od) / (doo - od)));
        celija.style.background = `rgba(${css(boja)},${(jacina * 0.5).toFixed(2)})`;
      }
    });
    $("redovi").append(red);        // već postojeći red se samo premesti na svoje mesto
  }
}

const dugmad = {};
function crtajLegendu() {
  for (const {node_id} of cvorovi) {
    if (!dugmad[node_id]) {
      const d = dugmad[node_id] = element("button");
      const crta = element("i");
      crta.style.background = `var(${bojaCvora(node_id)})`;
      d.append(crta, node_id);
      d.setAttribute("aria-pressed", "true");
      d.onclick = () => {
        sakriveni.has(node_id) ? sakriveni.delete(node_id) : sakriveni.add(node_id);
        d.setAttribute("aria-pressed", String(!sakriveni.has(node_id)));
        crtajSve();
      };
    }
    if (!dugmad[node_id].isConnected) $("legenda").append(dugmad[node_id]);
  }
}

// ------------------------------------------------------------- grafovi

const grafovi = VELICINE.map(v => {
  const kartica = element("div", null, "kartica"), platno = element("canvas"), oblacic = element("div", null, "oblacic");
  const naslov = element("h2", v.ime + " ");
  naslov.append(element("small", v.jedinica + (v.dodatak || "")));
  platno.tabIndex = 0;
  platno.setAttribute("role", "img");
  platno.setAttribute("aria-label", v.ime + " po čvorovima. Strelice levo i desno pomeraju očitavanje.");
  kartica.append(naslov, platno, oblacic);
  $("grafovi").append(kartica);

  const pomeri = e => {
    const x = e.clientX - platno.getBoundingClientRect().left;
    const sirina = platno.clientWidth - IVICA.levo - IVICA.desno;
    const deo = Math.min(1, Math.max(0, (x - IVICA.levo) / sirina));
    hover = (1 - deo) * prozor();
    crtajSve();
  };
  const skloni = () => { hover = null; crtajSve(); };
  platno.addEventListener("pointermove", pomeri);
  platno.addEventListener("pointerdown", pomeri);
  platno.addEventListener("pointerleave", skloni);
  platno.addEventListener("blur", skloni);
  platno.addEventListener("keydown", e => {
    const smer = {ArrowLeft:1, ArrowRight:-1}[e.key];
    if (!smer) return;
    e.preventDefault();
    hover = Math.min(prozor(), Math.max(0, (hover ?? 0) + smer * prozor() / 60));
    crtajSve();
  });
  return {...v, platno, oblacic};
});

const vidljivi = () => cvorovi.map(c => c.node_id).filter(id => !sakriveni.has(id) && istorija[id]?.length);

// Najmanja širina x ose u koju staje istorija tipičnog čvora (medijana). Čvor koji je bio
// ugašen ima starija merenja od ostalih, pa bi po njemu svi grafovi bili poluprazni.
function prozor() {
  const starosti = vidljivi().map(id => sada() - istorija[id][0].t).sort((a, b) => a - b);
  const najstarije = starosti[starosti.length >> 1] ?? 0;
  return PROZORI.find(p => p >= najstarije - 5) || PROZORI[PROZORI.length - 1];
}

// Uobičajen razmak između dva upisa (medijana). Znatno veći razmak je rupa u podacima.
function razmak(niz) {
  const d = niz.slice(1).map((m, i) => m.t - niz[i].t).sort((a, b) => a - b);
  return d.length ? d[d.length >> 1] : 5;
}

// "Okrugao" korak podele ose: 1, 2 ili 5 puta stepen broja 10.
function korakOse(raspon) {
  const grubo = raspon / 4, red = 10 ** Math.floor(Math.log10(grubo));
  return red * [1, 2, 5, 10].find(k => k * red >= grubo);
}

function crtajSve() { for (const g of grafovi) crtaj(g); }

function crtaj(g) {
  const {platno, polje} = g, W = platno.clientWidth, H = platno.clientHeight;
  if (!W) return;
  // Na ekranima velike gustine platno ima više tačaka nego što zauzima mesta, da linije budu oštre.
  const gustina = window.devicePixelRatio || 1;
  if (platno.width !== Math.round(W * gustina) || platno.height !== Math.round(H * gustina)) {
    platno.width = Math.round(W * gustina);
    platno.height = Math.round(H * gustina);
  }
  const k = platno.getContext("2d");
  k.setTransform(gustina, 0, 0, gustina, 0, 0);
  k.clearRect(0, 0, W, H);
  k.font = "12px system-ui, sans-serif";
  k.textBaseline = "middle";

  const T = sada(), P = prozor(), ids = vidljivi();
  const vrednosti = ids.flatMap(id => istorija[id].filter(m => m[polje] != null && T - m.t <= P + 5).map(m => m[polje]));
  if (!vrednosti.length) {
    k.fillStyle = css("--tekst2");
    k.textAlign = "center";
    k.fillText("Nema podataka za prikaz", W / 2, H / 2);
    g.oblacic.style.display = "none";
    return;
  }

  // 1. Opseg y ose: od najmanje do najveće vrednosti, zaokruženo na podeoke.
  let min = Math.min(...vrednosti), max = Math.max(...vrednosti);
  const manjak = g.raspon - (max - min);
  if (manjak > 0) { min -= manjak / 2; max += manjak / 2; }
  const korak = korakOse(max - min);
  min = Math.floor(min / korak) * korak;
  max = Math.ceil(max / korak) * korak;

  // 2. Preračunavanje merenja u piksele. y raste nadole, pa se vrednost oduzima od max.
  const sirina = W - IVICA.levo - IVICA.desno, visina = H - IVICA.gore - IVICA.dole;
  const X = t => IVICA.levo + (1 - (T - t) / P) * sirina;
  const Y = v => IVICA.gore + (max - v) / (max - min) * visina;

  // 3. Mreža i ose.
  k.lineWidth = 1;
  k.textAlign = "right";
  k.fillStyle = css("--tekst2");
  const dec = Math.max(0, -Math.floor(Math.log10(korak) + 1e-9));
  for (let i = 0; i <= Math.round((max - min) / korak); i++) {
    const v = min + i * korak, y = Math.round(Y(v)) + 0.5;
    k.strokeStyle = css(i ? "--mreza" : "--osa");
    k.beginPath(); k.moveTo(IVICA.levo, y); k.lineTo(W - IVICA.desno, y); k.stroke();
    k.fillText(broj(v, dec), IVICA.levo - 6, y);
  }
  for (let i = 0; i <= 4; i++) {
    const pre = P * (1 - i / 4);
    k.textAlign = i === 0 ? "left" : i === 4 ? "right" : "center";
    k.fillText(i === 4 ? "sada" : P <= 120 ? `-${pre} s` : `-${broj(pre / 60, pre % 60 ? 1 : 0)} min`,
      IVICA.levo + sirina * i / 4, H - 8);
  }

  // 4. Linije. Kod rupe u podacima se linija prekida, da ne izmišlja merenja.
  k.save();
  k.beginPath(); k.rect(IVICA.levo - 5, 0, sirina + 10, H); k.clip();
  k.lineWidth = 2;
  k.lineJoin = k.lineCap = "round";
  const krajevi = [];
  for (const id of ids) {
    const niz = istorija[id], rupa = 2.5 * razmak(niz);
    k.strokeStyle = k.fillStyle = css(bojaCvora(id));
    k.beginPath();
    let prethodna = null, poslednja = null;
    for (const m of niz) {
      if (m[polje] == null) { prethodna = null; continue; }
      const nastavak = prethodna && m.t - prethodna.t <= rupa;
      if (nastavak) k.lineTo(X(m.t), Y(m[polje]));
      else { k.moveTo(X(m.t), Y(m[polje])); k.lineTo(X(m.t), Y(m[polje])); }   // usamljeno merenje je tačka
      prethodna = poslednja = m;
    }
    k.stroke();
    if (poslednja && T - poslednja.t <= P) krajevi.push({id, x: X(poslednja.t), y: Y(poslednja[polje])});
  }
  k.restore();

  // 5. Broj čvora na kraju linije; preskače se ako bi se preklopio sa drugim.
  k.fillStyle = css("--tekst2");
  k.textAlign = "left";
  const zauzeto = [];
  for (const {id, x, y} of krajevi) {
    if (zauzeto.some(z => Math.abs(z - y) < 12)) continue;
    zauzeto.push(y);
    k.fillText(id.replace(/^node-/, "").slice(0, 2), x + 6, y);
  }

  crtajOcitavanje(g, k, {T, P, ids, X, Y, W, H});
}

// Uspravna linija i oblačić sa vrednostima svih čvorova u izabranom trenutku.
function crtajOcitavanje(g, k, {T, P, ids, X, Y, W, H}) {
  const o = g.oblacic;
  if (hover == null) { o.style.display = "none"; return; }
  const t = T - Math.min(hover, P), x = Math.round(X(t)) + 0.5;
  k.strokeStyle = css("--tekst2");
  k.lineWidth = 1;
  k.beginPath(); k.moveTo(x, IVICA.gore); k.lineTo(x, H - IVICA.dole); k.stroke();

  const stavke = [element("div", `pre ${Math.round(T - t)} s`)];
  for (const id of ids) {
    const niz = istorija[id];
    const m = niz.reduce((a, b) => Math.abs(b.t - t) < Math.abs(a.t - t) ? b : a);
    const v = Math.abs(m.t - t) <= razmak(niz) ? m[g.polje] : null;    // u rupi nema vrednosti
    if (v != null) {
      k.fillStyle = css(bojaCvora(id));
      k.strokeStyle = css("--kartica");
      k.lineWidth = 2;
      k.beginPath(); k.arc(X(m.t), Y(v), 5, 0, 2 * Math.PI); k.fill(); k.stroke();
    }
    const red = element("div"), crta = element("i");
    crta.style.background = `var(${bojaCvora(id)})`;
    red.append(crta, element("b", broj(v, g.dec)), element("span", id));
    stavke.push(red);
  }
  o.replaceChildren(...stavke);
  o.style.display = "block";
  // Oblačić ide na onu stranu linije gde ima mesta.
  o.style.left = (x < W / 2 ? x + 24 : x - o.offsetWidth) + "px";
}

new ResizeObserver(crtajSve).observe($("grafovi"));
matchMedia("(prefers-color-scheme: dark)").addEventListener("change", () => { crtajTabelu(); crtajSve(); });
petljaData();
petljaIstorija();
</script>
</body>
</html>
)HTML";
