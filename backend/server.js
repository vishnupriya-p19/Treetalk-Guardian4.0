// TreeTalk Guardian backend: receives readings from the gateway, keeps history + alerts,
// serves the dashboard from /public. Only dependency: express.
const express = require('express');
const fs = require('fs');
const path = require('path');

const PORT = process.env.PORT || 3000;
const API_KEY = process.env.API_KEY || 'change-me';
const DATA_FILE = process.env.DATA_FILE || path.join(__dirname, 'data.json');
const OFFLINE_MS = Number(process.env.OFFLINE_MS || 60000);   // node silent this long => offline
const STATES = ['NORMAL', 'WARNING', 'DANGER', 'FALLEN'];

let db = { trees: {}, alerts: [], nextAlertId: 1 };
try { db = Object.assign(db, JSON.parse(fs.readFileSync(DATA_FILE, 'utf8'))); } catch (e) { /* first run */ }
let dirty = false;
setInterval(() => {
  if (!dirty) return;
  dirty = false;
  fs.writeFile(DATA_FILE, JSON.stringify(db), () => {});
}, 15000);

const num = (v, d = null) => (typeof v === 'number' && isFinite(v) ? v : d);

function addAlert(tree, level, type, msg) {
  db.alerts.unshift({ id: db.nextAlertId++, t: Date.now(), treeId: tree.id, level, type, msg });
  db.alerts.length = Math.min(db.alerts.length, 200);
}

function ingest(r) {
  const now = Date.now();
  const prev = db.trees[r.id];
  const tree = prev || { id: r.id, history: [], latest: {} };
  const old = tree.latest || {};

  const lat = num(r.lat, 0), lng = num(r.lng, 0);
  if (lat !== 0 || lng !== 0) { tree.lat = lat; tree.lng = lng; }

  tree.latest = {
    tilt: num(r.tilt, 0), state: Math.min(3, Math.max(0, r.state | 0)),
    temp: num(r.temp), hum: r.hum >= 0 ? num(r.hum) : null, press: r.press >= 0 ? num(r.press) : null,
    soil: num(r.soil), sats: r.sats | 0, mic: r.mic | 0,
    sos: !!r.sos, impact: !!r.impact, loud: !!r.loud, sim: !!r.sim,
    rssi: num(r.rssi), snr: num(r.snr),
  };
  const L = tree.latest;

  if (!prev) addAlert(tree, 'info', 'new', `${tree.id} joined the network`);
  if (L.state > (old.state || 0) && L.state >= 1)
    addAlert(tree, L.state >= 2 ? 'critical' : 'warn', 'tilt', `${tree.id} is now ${STATES[L.state]} (tilt ${L.tilt.toFixed(1)}°)`);
  if (L.state === 0 && (old.state || 0) > 0) addAlert(tree, 'info', 'recovered', `${tree.id} is back to NORMAL`);
  if (L.sos && !old.sos) addAlert(tree, 'critical', 'sos', `SOS button pressed at ${tree.id}`);
  if (L.impact && !old.impact) addAlert(tree, 'warn', 'impact', `Sudden impact felt at ${tree.id}`);
  if (L.loud && !old.loud) addAlert(tree, 'warn', 'sound', `Very loud sound near ${tree.id}`);

  tree.history.push({ t: now, tilt: L.tilt, temp: L.temp, soil: L.soil, mic: L.mic });
  if (tree.history.length > 300) tree.history.shift();
  tree.lastSeen = now;
  db.trees[tree.id] = tree;
  dirty = true;
}

const app = express();
app.use(express.json({ limit: '20kb' }));

app.post('/api/ingest', (req, res) => {
  if (req.get('x-api-key') !== API_KEY) return res.status(401).json({ error: 'bad api key' });
  const r = req.body || {};
  if (typeof r.id !== 'string' || !/^[A-Za-z0-9_-]{1,20}$/.test(r.id)) return res.status(400).json({ error: 'bad id' });
  ingest(r);
  res.json({ ok: true });
});

function view(t) {
  return {
    id: t.id, lat: t.lat, lng: t.lng, lastSeen: t.lastSeen,
    online: Date.now() - t.lastSeen < OFFLINE_MS,
    ...t.latest,
  };
}
app.get('/api/trees', (req, res) => res.json(Object.values(db.trees).map(view)));
app.get('/api/trees/:id/history', (req, res) => {
  const t = db.trees[req.params.id];
  if (!t) return res.status(404).json({ error: 'unknown tree' });
  res.json(t.history);
});
app.get('/api/alerts', (req, res) => res.json(db.alerts.slice(0, 50)));
app.get('/api/health', (req, res) => res.json({ ok: true, trees: Object.keys(db.trees).length }));
app.use(express.static(path.join(__dirname, 'public')));

// ---- Demo mode (DEMO=1): fake trees so the dashboard works before any hardware is online ----
if (process.env.DEMO === '1') {
  const base = [
    { id: 'DEMO-OAK', lat: 19.2147, lng: 72.9106 },
    { id: 'DEMO-BANYAN', lat: 19.2162, lng: 72.9131 },
    { id: 'DEMO-NEEM', lat: 19.2131, lng: 72.9142 },
  ];
  let tick = 0;
  setInterval(() => {
    tick++;
    base.forEach((b, i) => {
      let tilt = 0.6 + Math.random() * 0.8;
      if (i === 1) tilt = Math.min(30, 2 + tick * 0.35);            // slowly leaning
      if (i === 1 && tick > 90) tick = 0;
      const tiltState = tilt >= 45 ? 3 : tilt >= 12 ? 2 : tilt >= 5 ? 1 : 0;
      ingest({
        id: b.id, lat: b.lat, lng: b.lng, tilt, state: tiltState,
        temp: 29 + Math.random() * 2, hum: 70 + Math.random() * 5, press: 1008,
        soil: 40 + Math.random() * 10 - i * 8, sats: 7, mic: 30 + Math.random() * 15,
        sos: i === 2 && tick % 60 === 30, impact: false, loud: false, rssi: -80 - i * 6, snr: 7,
      });
    });
  }, 3000);
  console.log('DEMO mode on: simulating 3 trees');
}

app.listen(PORT, () => console.log(`TreeTalk Guardian running on port ${PORT}`));
