// Carte « Chauffage » pour Home Assistant : le même design que l'application
// du module (Accueil, Historique, Plus), à partir des entités MQTT du module
// et, si vous en avez, des prises qui alimentent les radiateurs.
//
// Installation : copier ce fichier dans /config/www/, puis Paramètres ›
// Tableaux de bord › ⋮ › Ressources › Ajouter : /local/chauffage-card.js
// (module JavaScript). Configuration : voir docs/HOME_ASSISTANT_FR.md.
//
//   type: custom:chauffage-card
//   title: Meschers
//   prefix: chauffage_maison          # nom de l'appareil MQTT, sans accents
//   rooms:
//     - name: Salon
//       prise: switch.prise_salon      # facultatif : la prise du radiateur
//       puissance: 1500                # facultatif (sinon celle du module)

const VERSION = "1.0.0";
const COLORS = ["#0f6b5f", "#c2561f", "#2563c9", "#7a4cc2", "#d4a017", "#c2362c", "#1f8a4c", "#5c6b68", "#b8327a", "#0e7490", "#8a5a00", "#4b5563"];
const MODE = { 0: ["Confort", "comfort"], 1: ["Arrêt", "off"], 2: ["Hors gel", "frost"], 3: ["Réduit", "eco"], 4: ["Minuterie", "comfort"], 8: ["Prog. · Confort", "comfort"], 11: ["Prog. · Réduit", "eco"], 16: ["Manuel", "comfort"] };

const esc = (s) => String(s == null ? "" : s).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
const f1 = (v) => (v == null || isNaN(v) ? "—" : Number(v).toFixed(1).replace(".", ","));
const pad = (n) => String(n).padStart(2, "0");
const plural = (n, w) => n + " " + w + (n > 1 ? "s" : "");
const slug = (s) => String(s).normalize("NFD").replace(/[̀-ͯ]/g, "").toLowerCase().replace(/[^a-z0-9]+/g, "_").replace(/^_|_$/g, "");
const num = (st) => {
  if (!st || st.state === "unavailable" || st.state === "unknown" || st.state === "") return null;
  const v = parseFloat(st.state);
  return isNaN(v) ? null : v;
};
const agoTxt = (s) => (s == null ? null : s < 120 ? Math.round(s) + " s" : s < 7200 ? Math.round(s / 60) + " min" : Math.round(s / 3600) + " h");

const CSS = `
:host{display:block}
.app{--bg:#f4f6f5;--card:#fff;--text:#10201f;--muted:#52625f;--line:#e1e8e6;--accent:#0f6b5f;--accent-bg:#dff0ec;--warm:#c2561f;--warm-bg:#fdeee6;--warn:#8a5a00;--warn-bg:#fbf1d6;--ok:#1f8a4c;--lo:#2563c9;--hi:#c2362c;--seg:#e7edeb;--chip:#10201f;--chip-tx:#fff;--eco-bg:#e3ecfb;--eco:#1d4fa8;--frost-bg:#e0f2fe;--frost:#0369a1;--bad:#c2362c;
  background:var(--bg);color:var(--text);font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,Helvetica,Arial,sans-serif;font-size:16px;line-height:1.4;border-radius:var(--ha-card-border-radius,12px);overflow:hidden;position:relative;-webkit-tap-highlight-color:transparent}
.app.dark{--bg:#0e1514;--card:#17211f;--text:#e6efec;--muted:#93a5a1;--line:#26332f;--accent:#3fb3a1;--accent-bg:#173a34;--warm:#f08a4b;--warm-bg:#3a2216;--warn:#f2c94c;--warn-bg:#352a0c;--ok:#4cc47d;--lo:#6ea0ff;--hi:#ff7a6e;--seg:#22302c;--chip:#e6efec;--chip-tx:#0e1514;--eco-bg:#1b2a4a;--eco:#9cbcff;--frost-bg:#0c2c3d;--frost:#8fd3ff;--bad:#ff7a6e}
main{max-width:480px;margin:0 auto;padding:16px 16px 12px}
header{display:flex;align-items:center;justify-content:space-between;margin:4px 2px 16px;gap:8px}
h1{font-size:22px;font-weight:700;margin:0;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.conn{display:flex;align-items:center;gap:6px;font-size:13px;color:var(--muted);white-space:nowrap}
.dot{width:9px;height:9px;border-radius:50%;background:var(--ok);display:inline-block}.dot.off{background:var(--bad)}
.card{background:var(--card);border:1px solid var(--line);border-radius:20px;padding:16px;margin-bottom:12px}
.lbl{font-size:12px;font-weight:700;letter-spacing:.08em;text-transform:uppercase;color:var(--muted);margin:0 0 10px;display:flex;justify-content:space-between;align-items:center;gap:8px}
.lbl span{text-transform:none;letter-spacing:0;font-weight:600;color:var(--text);font-size:13px}.lbl span.m{color:var(--muted);font-weight:400}
.banner{background:var(--warn-bg);color:var(--warn);border-radius:14px;padding:11px 14px;margin-bottom:12px;font-size:14px;display:flex;gap:10px;align-items:flex-start}
.banner.bad{background:#fde8e6;color:#9b2c22}.app.dark .banner.bad{background:#3d1714;color:#ffb3ab}
.sum{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;margin-bottom:14px}
.sum div{background:var(--bg);border-radius:14px;padding:10px 6px;text-align:center}.sum b{display:block;font-size:22px;line-height:1.1}.sum small{font-size:12px;color:var(--muted)}
.seg{display:grid;grid-auto-flow:column;grid-auto-columns:1fr;background:var(--bg);border:1px solid var(--line);border-radius:12px;padding:4px;gap:4px}
.seg button{border:0;background:transparent;color:var(--text);font:inherit;font-size:14px;padding:9px 2px;border-radius:9px;cursor:pointer;font-weight:600}
.seg button.sel{background:var(--chip);color:var(--chip-tx)}.seg.off{opacity:.45;pointer-events:none}
.next{display:flex;justify-content:space-between;align-items:center;background:var(--bg);border-radius:12px;padding:11px 14px;margin-top:12px;font-size:14px;color:var(--muted)}
.grid{display:grid;grid-template-columns:1fr 1fr;gap:10px}
.room{background:var(--card);border:1px solid var(--line);border-radius:18px;padding:12px 12px 0;cursor:pointer;position:relative;overflow:hidden;min-height:132px;display:flex;flex-direction:column}
.room .n{font-weight:700;font-size:15px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;padding-right:22px}
.room .ic{position:absolute;right:10px;top:11px;font-size:15px}
.room .t{font-size:30px;font-weight:700;line-height:1.1;margin-top:6px;letter-spacing:-.02em}.room .t small{font-size:16px;font-weight:600}.room .t.na{font-size:22px;color:var(--muted)}
.room .s{font-size:13px;color:var(--muted);margin-top:2px}
.mchip{display:inline-block;font-size:12px;font-weight:700;border-radius:999px;padding:1px 8px;margin-top:6px;background:var(--seg);color:var(--muted);align-self:flex-start}
.mchip.comfort{background:var(--warm-bg);color:var(--warm)}.mchip.eco{background:var(--eco-bg);color:var(--eco)}.mchip.frost{background:var(--frost-bg);color:var(--frost)}.mchip.cut{background:#fde8e6;color:#9b2c22}
.app.dark .mchip.cut{background:#3d1714;color:#ffb3ab}
.room .bar{margin:10px -12px 0;height:5px;background:var(--seg);margin-top:auto}.room .bar i{display:block;height:100%;background:var(--warm)}
.room.warn{border-color:var(--warn)}.room.stale{opacity:.6}
.tabs{position:sticky;bottom:0;z-index:5;display:grid;grid-template-columns:repeat(3,1fr);background:var(--card);border-top:1px solid var(--line);padding:6px 4px 8px}
.tabs a{display:flex;flex-direction:column;align-items:center;gap:3px;font-size:12px;color:var(--muted);font-weight:600;cursor:pointer}
.tabs a .p{width:56px;height:30px;border-radius:15px;display:flex;align-items:center;justify-content:center}
.tabs a.on{color:var(--accent)}.tabs a.on .p{background:var(--accent-bg)}
.tabs svg{width:22px;height:22px;stroke:currentColor;fill:none;stroke-width:1.8;stroke-linecap:round;stroke-linejoin:round}
.scrim{position:fixed;inset:0;background:rgba(0,0,0,.35);z-index:30;display:none}.scrim.on{display:block}
.sheet{position:fixed;left:0;right:0;bottom:0;z-index:31;background:var(--card);color:var(--text);border-radius:24px 24px 0 0;padding:10px 18px calc(18px + env(safe-area-inset-bottom));max-width:480px;margin:0 auto;transform:translateY(105%);transition:transform .25s;max-height:92vh;overflow-y:auto;font-family:inherit}
.sheet:not(.on){visibility:hidden}.sheet.on{transform:none}
.grab{width:40px;height:5px;border-radius:3px;background:var(--line);margin:0 auto 10px}
.sh{display:flex;justify-content:space-between;align-items:center;margin-bottom:10px}.sh h2{margin:0;font-size:20px}
.close{border:0;background:var(--bg);color:var(--text);width:34px;height:34px;border-radius:50%;font-size:18px;cursor:pointer}
.big{display:flex;gap:16px;align-items:center;margin-bottom:14px}
.ring{position:relative;width:118px;height:118px;flex:none}.ring svg{width:118px;height:118px;transform:rotate(-90deg)}
.ring circle{fill:none;stroke-width:11}.ring .tr{stroke:var(--seg)}.ring .ar{stroke:var(--accent);stroke-linecap:round}.ring .ar.heat{stroke:var(--warm)}
.ring .v{position:absolute;inset:0;display:flex;flex-direction:column;align-items:center;justify-content:center}.ring .v b{font-size:28px;line-height:1}.ring .v small{font-size:12px;color:var(--muted)}
.facts{font-size:14px;color:var(--muted);display:grid;gap:4px}.facts b{color:var(--text)}
.step{display:flex;align-items:center;gap:10px;margin:12px 0 4px}
.step button{width:48px;height:48px;border-radius:14px;border:1px solid var(--line);background:var(--card);color:var(--text);font-size:24px}
.step button.pl{background:var(--accent);border-color:var(--accent);color:#fff}.step b{font-size:24px;min-width:90px;text-align:center}.step.off{opacity:.45;pointer-events:none}
.lnk{display:flex;justify-content:space-between;align-items:center;padding:12px 2px 0;color:var(--accent);font-weight:600;font-size:15px;cursor:pointer}
.row{display:flex;gap:8px;align-items:center;justify-content:space-between}
.sw{position:relative;width:46px;height:26px;flex:none;display:inline-block}.sw input{opacity:0;width:0;height:0}
.sw span{position:absolute;inset:0;background:var(--line);border-radius:13px;transition:.2s;cursor:pointer}.sw span:before{content:"";position:absolute;width:20px;height:20px;left:3px;top:3px;background:#fff;border-radius:50%;transition:.2s}
.sw input:checked+span{background:var(--accent)}.sw input:checked+span:before{transform:translateX(20px)}
.chips{display:flex;gap:6px;overflow-x:auto;padding:2px 0 12px;scrollbar-width:none}.chips::-webkit-scrollbar{display:none}
.chips button{flex:none;min-height:36px;border:1px solid var(--line);border-radius:999px;padding:0 14px;font:inherit;font-size:14px;font-weight:600;background:var(--card);color:var(--text);display:flex;align-items:center;gap:6px;cursor:pointer}
.chips button i{width:9px;height:9px;border-radius:50%;display:inline-block}.chips button.sel{background:var(--chip);border-color:var(--chip);color:var(--chip-tx)}
.seg3{width:150px;padding:3px}.seg3 button{padding:6px 2px;font-size:13px}
.chart svg{width:100%;display:block}
.legend{font-size:13px;color:var(--muted);display:flex;flex-wrap:wrap;gap:4px 14px;margin-top:8px}.legend i{display:inline-block;width:16px;height:3px;vertical-align:middle;margin-right:5px;border-radius:2px}
.tiles{display:grid;grid-template-columns:1fr 1fr;gap:10px;margin-bottom:12px}
.tile{background:var(--card);border:1px solid var(--line);border-radius:18px;padding:12px 14px}.tile small{color:var(--muted);font-size:13px}.tile b{display:block;font-size:24px;margin-top:2px}.tile span{font-size:12.5px;color:var(--muted)}
.mini{display:grid;grid-template-columns:96px 1fr 62px;gap:10px;align-items:center;padding:10px 0;border-bottom:1px solid var(--line);cursor:pointer}.mini:last-child{border:0;padding-bottom:0}
.mini .nm{font-weight:700;font-size:14px}.mini .nm small{display:block;font-weight:400;color:var(--muted);font-size:12px}
.mini .mx{text-align:right;font-size:12px;color:var(--muted)}.mini .mx b{display:block;font-size:15px;color:var(--text)}
.note{font-size:13.5px;color:var(--muted);margin:8px 0 0}.empty{padding:26px 16px;text-align:center;color:var(--muted)}
.sect{font-size:12px;font-weight:700;letter-spacing:.08em;text-transform:uppercase;color:var(--muted);margin:16px 4px 8px}
.list{background:var(--card);border:1px solid var(--line);border-radius:20px;overflow:hidden}
.list .it{display:flex;justify-content:space-between;align-items:center;padding:13px 16px;border-bottom:1px solid var(--line);font-weight:600;gap:10px}
.list .it:last-child{border:0}.list .it span{color:var(--muted);font-size:14px;font-weight:400}.list .it span.g{color:var(--ok)}.list .it span.r{color:var(--bad)}
a.it{color:var(--text);text-decoration:none}
.view{display:none}.view.on{display:block}
`;

class ChauffageCard extends HTMLElement {
  setConfig(config) {
    if (!config || !Array.isArray(config.rooms) || !config.rooms.length) throw new Error("rooms : indiquez au moins une pièce");
    this._config = Object.assign({ title: "Chauffage", prefix: "chauffage_maison" }, config);
    this._view = "home";
    this._hroom = "all";
    this._hours = 24;
    this._sheet = null;
    this._stats = null;
    this._statsAt = 0;
    if (!this.shadowRoot) this.attachShadow({ mode: "open" });
    this.shadowRoot.innerHTML = `<style>${CSS}</style><div class="app"></div>`;
    this._root = this.shadowRoot.querySelector(".app");
    this._root.addEventListener("click", (e) => this._click(e));
    this._root.addEventListener("change", (e) => this._change(e));
    if (!this._timer) this._timer = setInterval(() => this._render(), 30000);
  }

  set hass(hass) {
    this._hass = hass;
    this._render();
  }

  getCardSize() {
    return 12;
  }

  getGridOptions() {
    return { columns: "full", rows: "auto" };
  }

  static getStubConfig() {
    return { title: "Chauffage", prefix: "chauffage_maison", rooms: [{ name: "Salon" }] };
  }

  // ---------- data
  _rooms() {
    const c = this._config, h = this._hass;
    return c.rooms.map((r, i) => {
      const s = r.id || slug(r.name), base = c.prefix + "_" + s;
      const ids = {
        temp: r.temperature || "sensor." + base + "_temperature",
        set: r.consigne || "sensor." + base + "_consigne",
        power: r.chauffe || "sensor." + base + "_chauffe",
        silent: r.muet || "binary_sensor." + base + "_radiateur_muet",
        cold: r.froid || "binary_sensor." + base + "_temperature_basse",
        plug: r.prise || null,
      };
      const st = (id) => (id && h ? h.states[id] : undefined);
      const t = st(ids.temp), a = (t && t.attributes) || {};
      const plug = st(ids.plug);
      const avail = !!t && t.state !== "unavailable";
      return {
        i, name: r.name, ids, avail,
        temp: num(t), set: num(st(ids.set)), power: num(st(ids.power)),
        mode: a.mode != null ? a.mode : null,
        watts: r.puissance || a.watts || 0,
        heard: a.heard_s != null ? a.heard_s : null,
        silent: (st(ids.silent) || {}).state === "on",
        cold: (st(ids.cold) || {}).state === "on",
        plug: plug ? plug.state : null,
        known: !!t,
      };
    });
  }

  _online(rooms) {
    return rooms.some((r) => r.avail);
  }

  _alerts(rooms) {
    const out = [];
    if (!this._online(rooms)) out.push(["bad", "<b>Module hors ligne</b> : plus de nouvelles du module (courant, box ou Internet coupés).", "home"]);
    rooms.forEach((r) => {
      if (r.plug === "off") out.push(["", "<b>" + esc(r.name) + "</b> : prise du radiateur coupée.", ""]);
      if (r.cold) out.push(["", "<b>" + esc(r.name) + "</b> : " + f1(r.temp) + " °C, température basse.", ""]);
      if (r.silent && r.plug !== "off") out.push(["", "<b>" + esc(r.name) + "</b> : " + (r.heard == null ? "radiateur jamais entendu par le module." : "pas de nouvelles depuis " + agoTxt(r.heard) + "."), ""]);
    });
    return out;
  }

  // ---------- render
  _render() {
    if (!this._root || !this._hass || !this._config) return;
    this._root.classList.toggle("dark", !!(this._hass.themes && this._hass.themes.darkMode));
    const rooms = this._rooms();
    const online = this._online(rooms);
    const now = new Date();
    const head = `<header><h1>${esc(this._config.title)}</h1><div class="conn"><span class="dot${online ? "" : " off"}"></span>${online ? "Connecté · " + pad(now.getHours()) + ":" + pad(now.getMinutes()) : "Module hors ligne"}</div></header>`;
    let body = "";
    if (this._view === "home") body = this._home(rooms);
    else if (this._view === "hist") body = this._hist(rooms);
    else body = this._plus(rooms, online);
    const tab = (v, label, svg) => `<a class="${this._view === v ? "on" : ""}" data-tab="${v}"><span class="p"><svg viewBox="0 0 24 24">${svg}</svg></span>${label}</a>`;
    this._root.innerHTML = `<main>${head}${body}</main>
      <nav class="tabs">${tab("home", "Accueil", '<path d="M3 10.5 12 3l9 7.5V20a1 1 0 0 1-1 1h-5v-6h-6v6H4a1 1 0 0 1-1-1z"/>')}${tab("hist", "Historique", '<path d="M4 4v16h16"/><path d="m7 14 4-4 3 3 5-6"/>')}${tab("plus", "Plus", '<circle cx="5" cy="12" r="1.4"/><circle cx="12" cy="12" r="1.4"/><circle cx="19" cy="12" r="1.4"/>')}</nav>
      <div class="scrim${this._sheet != null ? " on" : ""}" data-close="1"></div><div class="sheet${this._sheet != null ? " on" : ""}">${this._sheet != null ? this._sheetHtml(rooms[this._sheet]) : ""}</div>`;
    if (this._view === "hist" || this._sheet != null) this._loadStats(rooms, false);
  }

  _home(rooms) {
    const temps = rooms.filter((r) => r.temp != null && !r.silent).map((r) => r.temp);
    const known = rooms.filter((r) => r.power != null);
    const kw = known.reduce((a, r) => a + (r.power / 100) * r.watts, 0) / 1000;
    const banners = this._alerts(rooms).slice(0, 4).map((a) => `<div class="banner ${a[0]}">⚠ <div>${a[1]}</div></div>`).join("");
    const tiles = rooms.map((r) => {
      const m = r.mode != null ? MODE[r.mode] || ["Mode " + r.mode, ""] : null;
      const t = r.temp == null
        ? `<div class="t na">— °</div><div class="s">${r.known ? "température non remontée" : "pas encore reçu"}</div>`
        : `<div class="t">${f1(r.temp)}<small>°</small></div><div class="s">${r.set != null ? "consigne " + f1(r.set) + "°" : "consigne inconnue"}</div>`;
      const chip = r.plug === "off" ? '<span class="mchip cut">Prise coupée</span>' : m ? `<span class="mchip ${m[1]}">${m[0]}</span>` : "";
      return `<div class="room${r.silent || r.plug === "off" ? " stale" : ""}${r.cold ? " warn" : ""}" data-room="${r.i}"><div class="n">${esc(r.name)}</div><div class="ic">${r.power > 0 ? "🔥" : ""}</div>${t}${chip}<div class="bar"><i style="width:${r.power || 0}%"></i></div></div>`;
    }).join("");
    return `${banners}<div class="card">
      <div class="sum"><div><b>${temps.length ? f1(temps.reduce((a, b) => a + b, 0) / temps.length) + "°" : "—"}</b><small>moyenne</small></div>
      <div><b>${known.length ? known.filter((r) => r.power > 0).length + '<small style="font-size:14px"> / ' + rooms.length + "</small>" : "—"}</b><small>chauffent</small></div>
      <div><b>${known.length ? f1(kw) + '<small style="font-size:14px"> kW</small>' : "—"}</b><small>en ce moment</small></div></div>
      <div class="lbl">Mode de la maison <span class="m">bientôt</span></div>
      <div class="seg off"><button class="sel">Programmes</button><button>Confort</button><button>Réduit</button><button>Absence</button></div>
      <div class="next"><span>Le pilotage arrive une fois la liaison radio validée.</span></div></div>
      <div class="lbl" style="margin:16px 4px 10px">Pièces <span class="m">touchez une pièce</span></div>
      <div class="grid">${tiles}</div>`;
  }

  _ring(r) {
    const C = 2 * Math.PI * 48, lo = r.set != null ? r.set - 6 : 10;
    const pct = r.temp == null ? 0 : Math.min(1, Math.max(0, (r.temp - lo) / ((r.set != null ? r.set : 22) - lo)));
    return `<div class="ring"><svg viewBox="0 0 118 118"><circle class="tr" cx="59" cy="59" r="48"/><circle class="ar${r.power > 0 ? " heat" : ""}" cx="59" cy="59" r="48" stroke-dasharray="${C * pct} ${C}"/></svg><div class="v"><b>${f1(r.temp)}°</b><small>${r.set != null ? "sur " + f1(r.set) + "°" : "consigne ?"}</small></div></div>`;
  }

  _sheetHtml(r) {
    if (!r) return "";
    const m = r.mode != null ? MODE[r.mode] || ["Mode " + r.mode, ""] : null;
    const ser = this._series(r, 24);
    const plug = r.ids.plug
      ? `<div class="row" style="margin:6px 0 10px"><b style="font-weight:600">Prise du radiateur</b><label class="sw"><input type="checkbox" data-plug="${esc(r.ids.plug)}"${r.plug === "on" ? " checked" : ""}${r.plug == null || r.plug === "unavailable" ? " disabled" : ""}><span></span></label></div>`
      : "";
    return `<div class="grab"></div><div class="sh"><h2>${esc(r.name)}</h2><button class="close" data-close="1">✕</button></div>
      <div class="big">${this._ring(r)}<div class="facts"><div>Mode : <b>${m ? m[0] : "inconnu"}</b></div><div>Chauffe : <b>${r.power == null ? "—" : r.power + " %"}</b></div><div>Radiateur : <b>${r.watts ? r.watts + " W" : "puissance ?"}</b></div><div>Nouvelles : <b>${r.heard == null ? "—" : "il y a " + agoTxt(r.heard)}</b></div></div></div>
      ${plug}
      <div class="seg off"><button>Prog.</button><button>Confort</button><button>Réduit</button><button>Hors gel</button><button>Arrêt</button></div>
      <div class="step off"><button>−</button><b>${f1(r.set)} °C</b><button class="pl">+</button></div>
      <p class="note">Réglage depuis Home Assistant : bientôt, une fois la liaison radio validée.</p>
      <div class="lbl" style="margin-top:14px">Dernières 24 h</div>${ser && ser.s.length > 1 ? this._chart([ser], { h: 90, axes: false, heat: true, hours: 24 }) : '<p class="note">Pas encore de relevé pour cette pièce.</p>'}
      <div class="lnk" data-hist="${r.i}"><span>Voir l'historique</span><span>›</span></div>`;
  }

  _plus(rooms, online) {
    const plugs = rooms.filter((r) => r.ids.plug);
    const pl = plugs.length
      ? plugs.map((r) => `<div class="it">${esc(r.name)}<label class="sw"><input type="checkbox" data-plug="${esc(r.ids.plug)}"${r.plug === "on" ? " checked" : ""}${r.plug == null || r.plug === "unavailable" ? " disabled" : ""}><span></span></label></div>`).join("")
      : '<div class="it"><span>Aucune prise indiquée dans la carte (option « prise »).</span></div>';
    const url = this._config.module_url;
    return `<div class="sect">Prises des radiateurs</div><div class="list">${pl}</div>
      <p class="note" style="margin:8px 6px 0">Couper une prise coupe le radiateur et son récepteur : le module ne l'entend plus et le signale « muet » après 30 min.</p>
      <div class="sect">Module</div><div class="list">
        <div class="it">État <span class="${online ? "g" : "r"}">${online ? "en ligne" : "hors ligne"}</span></div>
        <div class="it">Pièces <span>${plural(rooms.length, "pièce")}</span></div>
        ${url ? `<a class="it" href="${esc(url)}" target="_blank" rel="noopener">Application du module <span>ouvrir ›</span></a>` : ""}
      </div>
      <p class="note" style="margin:8px 6px 0">Pièces, alertes, appairage et dépannage se règlent dans l'application du module.</p>
      <p class="note" style="margin:16px 6px 0;font-size:12px">Carte chauffage ${VERSION}</p>`;
  }

  // ---------- history (Home Assistant statistics)
  async _loadStats(rooms, force) {
    if (!force && this._statsLoading) return;
    if (!force && this._stats && this._stats.hours === this._hours && Date.now() - this._statsAt < 300000) return;
    this._statsLoading = true;
    const ids = [];
    rooms.forEach((r) => ids.push(r.ids.temp, r.ids.set, r.ids.power));
    const start = new Date(Date.now() - this._hours * 3600000);
    const ask = (period) => this._hass.callWS({ type: "recorder/statistics_during_period", start_time: start.toISOString(), statistic_ids: ids, period, types: ["mean"] });
    try {
      let res = this._hours <= 48 ? await ask("5minute") : await ask("hour");
      let period = this._hours <= 48 ? 5 : 60;
      // Short-term (5 min) statistics are kept ~10 days: when they don't cover
      // at least half the period (new install), hourly ones instead.
      const first = Math.min(...Object.values(res).flatMap((v) => (v || []).map((p) => (typeof p.start === "number" ? p.start : Date.parse(p.start)))), Infinity);
      if (this._hours <= 48 && first > start.getTime() + (this._hours * 3600000) / 2) {
        res = await ask("hour");
        period = 60;
      }
      this._stats = { hours: this._hours, period, data: res };
      this._statsAt = Date.now();
    } catch (e) {
      this._stats = { hours: this._hours, period: 60, data: {}, error: String(e && e.message ? e.message : e) };
    }
    this._statsLoading = false;
    this._render();
  }

  _series(r, hours) {
    if (!this._stats) return null;
    const d = this._stats.data, since = Date.now() - hours * 3600000;
    const by = {};
    const put = (key, list) => (list || []).forEach((p) => {
      const t = typeof p.start === "number" ? p.start : Date.parse(p.start);
      if (t < since || p.mean == null) return;
      (by[t] = by[t] || [t, null, null, null])[key] = p.mean;
    });
    put(1, d[r.ids.temp]);
    put(2, d[r.ids.set]);
    put(3, d[r.ids.power]);
    const s = Object.values(by).sort((a, b) => a[0] - b[0]);
    const temps = s.map((p) => p[1]).filter((v) => v != null);
    const heatH = s.reduce((a, p) => a + (p[3] != null ? (p[3] / 100) * (this._stats.period / 60) : 0), 0);
    const withP = s.filter((p) => p[3] != null);
    return {
      r, i: r.i, s,
      stats: {
        min: temps.length ? Math.min(...temps) : null, max: temps.length ? Math.max(...temps) : null,
        hours: heatH, share: withP.length ? Math.round((withP.filter((p) => p[3] > 0).length / withP.length) * 100) : 0,
        kwh: (heatH * r.watts) / 1000,
      },
    };
  }

  _chart(series, o) {
    const W = o.w || 360, H = o.h || 190, L = o.axes === false ? 4 : 30, B = o.axes === false ? 6 : 20, T = 6, hours = o.hours || this._hours;
    const t1 = Date.now(), t0 = t1 - hours * 3600000;
    let lo = 99, hi = -99;
    series.forEach((se) => se.s.forEach((p) => {
      if (p[1] != null) { lo = Math.min(lo, p[1]); hi = Math.max(hi, p[1]); }
      if (series.length === 1 && p[2] != null && p[2] > 4) { lo = Math.min(lo, p[2]); hi = Math.max(hi, p[2]); }
    }));
    if (lo > hi) { lo = 15; hi = 22; }
    lo = Math.floor(lo - 0.5); hi = Math.ceil(hi + 0.5);
    const x = (t) => L + ((W - L - 4) * Math.max(0, t - t0)) / (t1 - t0), y = (v) => T + (H - T - B) * (1 - (v - lo) / (hi - lo));
    let g = `<svg viewBox="0 0 ${W} ${H}"${o.w ? ` style="height:${H}px"` : ""}>`;
    if (o.axes !== false) {
      for (let k = 0; k <= 3; k++) { const v = lo + ((hi - lo) * k) / 3; g += `<line x1="${L}" x2="${W}" y1="${y(v)}" y2="${y(v)}" stroke="var(--line)"/><text x="${L - 5}" y="${y(v) + 4}" font-size="10" text-anchor="end" fill="var(--muted)">${Math.round(v)}°</text>`; }
      const step = hours <= 24 ? 6 : hours <= 48 ? 12 : 24;
      const first = new Date(t0); first.setMinutes(0, 0, 0);
      for (let t = first.getTime() + 3600000; t < t1; t += 3600000) {
        const d = new Date(t);
        if (d.getHours() % step !== 0) continue;
        const xx = x(t);
        if (xx > L + 10 && xx < W - 14) g += `<text x="${xx}" y="${H - 4}" font-size="10" text-anchor="middle" fill="var(--muted)">${step === 24 ? pad(d.getDate()) + "/" + pad(d.getMonth() + 1) : pad(d.getHours()) + ":00"}</text>`;
      }
    }
    const one = series.length === 1, per = (this._stats ? this._stats.period : 60) * 60000;
    if (one || o.heat) {
      const s = series[0].s;
      s.forEach((p) => { if (p[3] > 0) g += `<rect x="${x(p[0])}" y="${H - B - 5}" width="${Math.max(1, x(p[0] + per) - x(p[0]))}" height="5" fill="var(--warm)" opacity="${0.35 + p[3] / 160}"/>`; });
      let sp = "";
      s.forEach((p, i) => { if (p[2] == null) return; sp += (sp ? "L" : "M") + x(p[0]) + " " + y(p[2]) + " L" + x(i < s.length - 1 ? s[i + 1][0] : p[0] + per) + " " + y(p[2]); });
      if (sp) g += `<path d="${sp}" fill="none" stroke="var(--muted)" stroke-width="1.3" stroke-dasharray="4 3"/>`;
    }
    series.forEach((se) => {
      let p = "";
      se.s.forEach((q) => { if (q[1] == null) return; p += (p ? "L" : "M") + x(q[0]).toFixed(1) + " " + y(q[1]).toFixed(1); });
      if (p) g += `<path d="${p}" fill="none" stroke="${one ? "var(--accent)" : COLORS[se.i % COLORS.length]}" stroke-width="2.2" stroke-linejoin="round"/>`;
    });
    return g + "</svg>";
  }

  _hist(rooms) {
    const chips = `<div class="chips"><button data-hr="all" class="${this._hroom === "all" ? "sel" : ""}">Toutes les pièces</button>${rooms.map((r) => `<button data-hr="${r.i}" class="${this._hroom === r.i ? "sel" : ""}"><i style="background:${COLORS[r.i % COLORS.length]}"></i>${esc(r.name)}</button>`).join("")}</div>`;
    const per = `<div class="seg seg3">${[24, 48, 168].map((h) => `<button data-hh="${h}" class="${this._hours === h ? "sel" : ""}">${h === 168 ? "7 j" : h + " h"}</button>`).join("")}</div>`;
    const span = this._hours < 168 ? this._hours + " h" : "7 jours";
    if (!this._stats || this._stats.hours !== this._hours)
      return `${chips}<div class="card chart"><div class="lbl"><div>Températures</div>${per}</div><div class="empty">Chargement…</div></div>`;
    const ser = rooms.map((r) => this._series(r, this._hours));
    if (this._hroom === "all") {
      const any = ser.some((se) => se.s.some((q) => q[1] != null));
      const kwh = ser.reduce((a, se) => a + se.stats.kwh, 0), hrs = ser.reduce((a, se) => a + se.stats.hours, 0);
      const minis = ser.map((se) => {
        const s = se.stats, has = se.s.some((q) => q[1] != null);
        return `<div class="mini" data-hr="${se.i}"><div class="nm">${esc(se.r.name)}<small>${se.s.length ? f1(s.hours) + " h de chauffe" : "pas de relevé"}</small></div><div>${has ? this._chart([se], { w: 130, h: 40, axes: false, heat: true }) : '<div style="text-align:center;color:var(--muted);font-size:12px">—</div>'}</div><div class="mx">${s.max != null ? "<b>" + f1(s.max) + "°</b>" + f1(s.min) + "°" : "—"}</div></div>`;
      }).join("");
      return `${chips}<div class="card chart"><div class="lbl"><div>Toutes les pièces</div>${per}</div>
        ${any ? this._chart(ser, { h: 200 }) : '<div class="empty">Pas encore de relevé dans Home Assistant.</div>'}
        <div class="legend">${ser.filter((se) => se.s.some((q) => q[1] != null)).map((se) => `<span><i style="background:${COLORS[se.i % COLORS.length]}"></i>${esc(se.r.name)}</span>`).join("")}</div></div>
        <div class="tiles"><div class="tile"><small>Énergie estimée</small><b>${f1(kwh)} kWh</b><span>sur ${span}</span></div><div class="tile"><small>Temps de chauffe</small><b>${f1(hrs)} h</b><span>cumulé, à pleine puissance</span></div></div>
        <div class="card"><div class="lbl">Par pièce <span class="m">maxi · mini</span></div>${minis}</div>`;
    }
    const se = ser[this._hroom], s = se.stats, r = se.r;
    return `${chips}<div class="card chart"><div class="lbl"><div>${esc(r.name)}</div>${per}</div>
      ${se.s.length ? this._chart([se], { h: 200 }) : '<div class="empty">Pas encore de relevé pour cette pièce.</div>'}
      <div class="legend"><span><i style="background:var(--accent)"></i>température</span><span><i style="background:var(--muted)"></i>consigne (pointillés)</span><span><i style="background:var(--warm)"></i>chauffe</span></div></div>
      ${s.max != null || s.hours > 0
        ? `<div class="tiles"><div class="tile"><small>Mini</small><b style="color:var(--lo)">${f1(s.min)}°</b></div><div class="tile"><small>Maxi</small><b style="color:var(--hi)">${f1(s.max)}°</b></div><div class="tile"><small>Chauffe</small><b>${f1(s.hours)} h</b><span>${s.share} % du temps</span></div><div class="tile"><small>Énergie estimée</small><b>${f1(s.kwh)} kWh</b><span>${r.watts ? "radiateur de " + r.watts + " W" : "puissance à indiquer"}</span></div></div>`
        : '<div class="card"><p class="note" style="margin:0">Pas encore de données pour cette pièce.</p></div>'}`;
  }

  // ---------- events
  _click(e) {
    const t = e.target;
    const tab = t.closest("[data-tab]");
    if (tab) { this._view = tab.dataset.tab; this._sheet = null; this._render(); if (this._view === "hist") this._loadStats(this._rooms(), false); return; }
    if (t.closest("[data-close]")) { this._sheet = null; this._render(); return; }
    const room = t.closest("[data-room]");
    if (room) { this._sheet = +room.dataset.room; this._render(); return; }
    const hl = t.closest("[data-hist]");
    if (hl) { this._hroom = +hl.dataset.hist; this._sheet = null; this._view = "hist"; this._render(); return; }
    const hr = t.closest("[data-hr]");
    if (hr) { this._hroom = hr.dataset.hr === "all" ? "all" : +hr.dataset.hr; this._render(); return; }
    const hh = t.closest("[data-hh]");
    if (hh) { this._hours = +hh.dataset.hh; this._render(); this._loadStats(this._rooms(), true); return; }
  }

  _change(e) {
    const p = e.target.closest("[data-plug]");
    if (p) {
      const on = p.checked;
      if (!on && !confirm("Couper l'alimentation de ce radiateur ?")) { p.checked = true; return; }
      this._hass.callService("homeassistant", on ? "turn_on" : "turn_off", { entity_id: p.dataset.plug });
    }
  }
}

customElements.define("chauffage-card", ChauffageCard);
window.customCards = window.customCards || [];
window.customCards.push({ type: "chauffage-card", name: "Chauffage", description: "Radiateurs du module Écoute radiateurs, au design de son application." });
console.info("%c chauffage-card %c " + VERSION, "background:#0f6b5f;color:#fff;padding:2px 6px;border-radius:3px", "");
