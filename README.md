# START HERE

## 1. Just look at the dashboard (no hardware, no hosting)
**Easiest (Windows):** install Node.js from https://nodejs.org, then double-click `run-demo-windows.bat`. Your browser opens the dashboard at http://localhost:3000 with three demo trees.

**Any computer:** open a terminal in the `backend` folder and run:
```
npm install
DEMO=1 npm start          (Windows PowerShell:  $env:DEMO=1; npm start)
```
Then open http://localhost:3000

**Opening `backend/public/index.html` by double-click, or in a preview panel,** also works, but only as a *preview* with sample trees. It cannot show real data, because real data comes from the server.

## 2. If the map looks empty
- The map background (the streets and land) needs internet. The tree pins still show without it.
- Open the page through the server (http://localhost:3000 or your Render address), not by double-clicking the file, when you want real readings.
- Press Ctrl+F5 to reload without the old cached page.

## 3. What goes on GitHub
Only the **contents of the `backend` folder**: `server.js`, `package.json`, `.gitignore` and the `public` folder (it holds `index.html`, a single self-contained page with the map library built in). The `node`, `gateway` and `tests` folders are Arduino code and stay on your computer.

---

# TreeTalk Guardian

Solar-powered tree monitoring: each tree node senses tilt, weather, soil, sound, GPS and an SOS button, and sends it over LoRa to a gateway. The gateway forwards it over WiFi to a web dashboard.

```
Tree node (ESP32 + LoRa) --LoRa--> Gateway (ESP32 + LoRa) --WiFi/HTTPS--> Backend + Dashboard
```

| Folder | What it is |
|---|---|
| `node/node.ino` | Firmware for the ESP32 on the tree |
| `gateway/gateway.ino` | Firmware for the second ESP32 + second LoRa module |
| `backend/` | Node.js server (API + alerts + history) and the dashboard in `public/index.html` |

## Step 1. See the dashboard first (no hardware needed)

You need Node.js 18 or newer.

```
cd backend
npm install
DEMO=1 npm start          # Windows PowerShell:  $env:DEMO=1; npm start
```

Open http://localhost:3000. Three fake trees appear, and one slowly leans so you can watch it go Warning, then Danger.

## Step 2. Flash the tree node

1. Arduino IDE > Library Manager. Install: **LoRa** (Sandeep Mistry), **LiquidCrystal I2C** (Frank de Brabander), **TinyGPSPlus**, **Adafruit BME280**, **Adafruit BMP280**.
2. Board: **ESP32 Dev Module**. Open `node/node.ino`.
3. Edit the settings at the top: `NODE_ID` (different for every tree), `LORA_FREQ` (the frequency printed on your LoRa module), `FALLBACK_LAT/LNG` (the tree's location, used until GPS gets a fix).
4. Wire it with the tables we made (I2C on D25/D26, GPS on D4/D5, soil on D34, buzzer D27, SOS D14, LoRa and mic pins as listed). **Attach the LoRa antenna before power.**
5. Upload, open Serial Monitor at **115200**, and keep the device still for 3 seconds while it saves the "straight tree" position. Send `c` to recalibrate any time.

## Step 3. Flash the gateway

1. Second ESP32 + second LoRa module, same LoRa wiring table.
2. Open `gateway/gateway.ino` and set `WIFI_SSID`, `WIFI_PASS`, `LORA_FREQ` (same as the node), `API_KEY`, and `SERVER_URL` (use the local address first, for example `http://192.168.1.20:3000/api/ingest`).
3. Run the backend with the same key: `API_KEY=your-secret npm start`.
4. Power the node. The gateway Serial Monitor should show `LoRa received`, then `Server replied: 200`, and the tree appears on the dashboard.

## Step 4. Host it online

The backend is a normal Node.js web app, so any Node host works. Example with Render (free tier available):

1. Put the `backend` folder in a GitHub repository.
2. Render > New > **Web Service** > connect the repo.
3. Build command: `npm install`. Start command: `npm start`.
4. Environment variables: `API_KEY` = a long random secret. Do **not** set `DEMO` for the real deployment.
5. After deploy, copy the URL (`https://your-app.onrender.com`) and set `SERVER_URL` in `gateway.ino` to `https://your-app.onrender.com/api/ingest`. Re-flash the gateway.

Things to know about free hosting:
- Free services go to sleep when idle, so the first request after a break is slow. A sleeping server can miss a reading, so use a paid plan or an always-on host for a real deployment.
- Free disks are wiped on redeploy, so history in `data.json` is lost. For permanent history, attach a persistent disk (set `DATA_FILE` to a path on it) or move to a database.
- Anyone can open the dashboard URL. Only the ingest endpoint is protected by the API key. Add a login before showing it publicly with real locations.

## Step 5. Tune it on a real tree

| Setting | Where | What to do |
|---|---|---|
| `TILT_WARN / DANGER / FALLEN` | `node.ino` | 5, 12, 45 degrees are starting guesses. Tilt the device by hand to test each level. |
| `SOIL_DRY / SOIL_WET` | `node.ino` | Read the raw value in air and in water, then put them in. |
| `LOUD_LEVEL` | `node.ino` | Watch `sound` in the Serial Monitor in a quiet place and while clapping, then set the threshold between. |
| `OFFLINE_MS` | server env | How long a silent node waits before showing Offline (default 60 s). |

## Honest limits
- The mic measures **loudness only**. It does not recognise screams or chainsaws. That needs a trained sound model, which can be added later.
- LoRa here is point-to-point (nodes to one gateway), not a mesh. More nodes work by giving each a unique `NODE_ID`.
- Battery level, deep sleep and solar charging are not in this version. Sleep is hard to combine with the GPS and the always-listening mic, so add it after the basics work.
- I could test the backend and API, but I could not compile the Arduino sketches or run the dashboard in a browser here. Expect to fix small compile errors on the first upload. Paste them to me and I'll fix them.

## What the receiver gets (LoRa packet)
The node sends one line of text: `TG1,id,tilt,state,temp,hum,press,soil,lat,lng,sats,sos,impact,mic,loud,sim`

| Field | Meaning | Example |
|---|---|---|
| id | Tree name | TREE-01 |
| tilt | Degrees away from the saved straight position | 3.2 |
| state | 0 Normal, 1 Warning, 2 Danger, 3 Fallen | 0 |
| temp, hum, press | Temperature C, humidity %, pressure hPa (-1 = no reading) | 30.1, 64, 1012 |
| soil | Soil moisture % | 42 |
| lat, lng | GPS position (or the fallback location) | 19.2147, 72.9106 |
| sats | GPS satellites seen | 7 |
| sos, impact, loud | 1 while active | 0 |
| mic | Sound level 0-100 (0 when the mic is off) | 18 |
| sim | 1 = temp/humidity/pressure are demo values | 1 |
