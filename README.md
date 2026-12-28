# SECTOR NULL (`KI_Horror`)

Ein eigenständiges **First-Person Survival-Horror-Spiel** in C++20 im Retro-PS1-/VHS-Look – spielbar im **Einzelspieler** sowie im **2-Spieler Co-op über Dedicated Server (UDP)**. Du bist in einer verlassenen, prozedural generierten unterirdischen KI-Forschungsanlage eingeschlossen. Finde alle **Energiekerne**, entsperre die Ausgangs-Luftschleuse und entkomme lebend – während tödliche Jäger die dunklen Sektoren durchstreifen.

---

## Features

- **Prozedurales Bunker-Labyrinth mit Seed-System & Schwierigkeitsmodi:** Reproduzierbare Seeds über drei Kartengrößen (`KLEIN`, `MITTEL`, `GROSS`), frei kombinierbar mit drei Spielmodi (**`LEICHT`** / **`NORMAL`** *[Standard]* / **`NIGHTMARE`**), farbcodierten Sektoren (`SEC-A` bis `SEC-D`), vernetzten Fluchtschleifen, Sicherheitstüren und Versteck-Spinden.
  - **`NORMAL` (Standard):** 2 Treffer im Einzelspieler (mit Adrenalin-Fluchtfenster & Stabilisierung nach 45 s unentdeckt), 110 s Co-op-Downed mit Sektor-Hinweis, gedeckelte Monster-Eskalation (kein Monster überholt den Spieler-Sprint), ~4–4,5 Min. Batterie + schwaches Notlicht bei 0 %.
  - **`LEICHT`:** 3 Treffer im Einzelspieler, 150 s Co-op-Downed, langsameres Monster-Tempo, längere Ausdauer & Batterie, helleres Umgebungslicht – ideal zum Einstieg und Erkunden.
  - **`NIGHTMARE`:** Das ursprüngliche brutale Überleben – 1-Hit-Tod im Einzelspieler, 60 s Co-op-Downed ohne Sektor-Hinweis, ungedeckelte Eskalation, stockdunkel bei 0 % Batterie.
- **2-Spieler Co-op via Dedicated Server (UDP):**
  - **Eigenständiger Headless-Server (`sector-null-server`):** Läuft komplett ohne GPU, SDL3, OpenGL oder OpenAL auf dem eigenen PC, im LAN oder auf einem Linux-VPS. Verwaltet symmetrisch beide Spieler-Slots (`SPIELER 1` & `SPIELER 2`) mit 2-Slot-Lobby, Bereit-Status, autoritativer 60-Hz-Simulation und Voice-Relay.
  - **Mega-Labyrinth & getrennte Spawns:** Deutlich größere Karten (`35×35` / `45×45` / `55×55`, **6–8 Energiekerne**), beide Spieler spawnen zufällig weit voneinander entfernt in unterschiedlichen Sektoren – **keine Minimap, keine Distanzanzeige**.
  - **3D-Proximity-Voice-Chat (`libopus` + OpenAL Soft), Walkie-Talkie (`V`) & Funk-Ping (`Q`):** Deine Stimme hallt räumlich bis ~24 m durch den Bunker – **lautes Reden und Funkrauschen locken den Listener an!** Mit `Q` sendest du einen digitalen Sektor-Funk-Ping (funktioniert auch komplett ohne Mikrofon).
  - **3. Monster-Typ „Mimic“ (`UNIT-09`):** Streift als Doppelgänger deines Partners mit echtem Taschenlampen-Kegel durch die Gänge, legt flackernde Fake-Knicklichter ab, sendet täuschende Funk-Pings und **zeichnet heimlich Voice-Clips deines Partners auf, um sie später VHS-verzerrt als 3D-Köder abzuspielen**. Enttarnt sich bei Nähe oder längerem Anleuchten!
  - **Kooperative Doppel-Konsolen & Vorratskammern:** Ausgangs-Luftschleuse und 1–2 optionale **Co-op-Vorratskammern** (Bonus-Batterien & Knicklichter) müssen synchron an zwei Konsolen geöffnet werden. Fällt ein Spieler aus, schaltet das System auf einen lauten **Solo-Notfall-Override (`[E]` 6 s halten)** um (kein Soft-Lock!).
  - **Downed, Wiederbelebung & Spectator:** Bei einem Treffer gehst du schwer verletzt mit rotem Notsignal zu Boden (`150 s` auf Leicht / `110 s` auf Normal / `60 s` auf Nightmare); dein Partner kann dich mit `[E]` (`2,5–4 s` halten) retten. Danach übernimmst du die Spectator-Kamera.
  - **Optische Partner-Erkennung:** Animierte 3D-PS1-Survivor-Figur, echtes 2. dynamisches Taschenlampen-Spotlight und farbcodierte Knicklichter (Spieler 1: Neon-Grün, Spieler 2: Warm-Amber).
- **Einzelspieler-Archetypen (100 % erhalten):**
  - **Sentinel (`UNIT-01`):** Reagiert stark auf Sicht und aktive Taschenlampe, verfolgt per A\*-Pathfinding und bricht verschlossene Türen auf.
  - **Listener (`SUBJECT-04`):** Nahezu blind, aber extrem geräuschempfindlich – Sprinten, zugeschlagene Türen und laute Stimmen locken ihn an.
- **Wurfgeräte:** **Geräuschköder** (piept ca. 6 s und lockt Jäger an, vor allem den Listener) und **Blendgranate** (betäubt Monster in ~7 m Sichtweite für 3,5 s, den Listener halb so lange – und blendet auch dich, wenn du hinsiehst). Maximal je 3; nicht aus dem Spind oder am Boden.
- **Der STARRER (`UNIT-13`):** Bewegt sich nur, solange ihn niemand ansieht (im Co-op reicht der Blick eines Spielers). Ab Kartengröße `MITTEL` und nicht auf `LEICHT`; erwacht mit der ersten Eskalationswelle. Zu langes Anstarren oder eine Blendgranate vertreibt ihn.
- **Zufallsereignisse:** Frühestens nach 75 s: Stromausfall in einem Sektor, Sirenenalarm (lockt Monster an) oder kurz blockierte Türen – mit Warnmeldung; auf `NIGHTMARE` häufiger, auf `LEICHT` seltener.
- **Spuren in der Anlage (Optionale Umgebungs-Fragmente & Easter Eggs):** Wer zwischen den Sektoren genau hinsieht – und in ruhigen Korridoren genau hinhört – entdeckt vereinzelte Hinterlassenschaften früherer Schichten. Komplett optional, ohne Spielunterbrechung und ohne Zwang zum Lesen.
- **PS1-/VHS-Renderer:** OpenGL 3.3 Core Pipeline mit Taschenlampen-Shadow-Map, 2. Co-op-Spotlight, Low-Res-Render-Target, Bayer-Dithering, optionalem PS1-Vertex-Snapping und dynamischer VHS-Verzerrung.
- **3D-Spatial-Audio:** OpenAL Soft mit EFX-Bunkerhall und vollständig eingebauter prozeduraler Sound-Synthese (optional überschreibbar durch eigene `.wav`-Dateien).

---

## Voraussetzungen (Linux – lokaler Build)

- `g++` mit C++20-Unterstützung
- `pkg-config`
- Systembibliotheken: `sdl3`, `glm`, `openal`, `opus` (sowie `gtest_main` für Tests)
- Optional für den universellen Single-Binary-Release: `podman` oder `docker`

---

## Build, Start & Tests

```bash
# Release-Build erstellen: Client (build/ki_horror) UND Dedicated Server (build/ki_horror_server)
make

# Nur den Headless Dedicated Server bauen
make server

# Debug-Build erstellen
make clean && make DEBUG=1

# Spiel-Client starten
make run

# Dedicated Server direkt starten (Standard-Port UDP 7777)
make run-server

# Headless GoogleTest-Suite bauen und ausführen (keine GPU/Display nötig)
make test

# Universelle Single-Binaries für alle x86_64 Linux-Distros bauen:
# dist/sector-null-linux-x86_64 UND dist/sector-null-server-linux-x86_64
# Baut in AlmaLinux 8 (glibc 2.28) mit statischem SDL3, OpenAL Soft, Opus & libstdc++ via Podman/Docker:
make portable

# Build-Artefakte entfernen
make clean
```

### Universelle Linux-Binaries (`dist/`)
`make portable` erzeugt zwei eigenständige ausführbare Dateien (nur gegen `glibc <= 2.28` und `libm` gelinkt – **kein FUSE, kein Installer, keine extra `.so`-Dateien**):

- **`dist/sector-null-linux-x86_64`** (Spiel-Client; X11/Wayland, OpenGL/EGL sowie PulseAudio/PipeWire/ALSA werden zur Laufzeit automatisch per `dlopen` geladen)
- **`dist/sector-null-server-linux-x86_64`** (100 % headless Dedicated Server ohne SDL3/OpenGL/OpenAL – ideal für jeden Linux-VPS oder Root-Server)

Läuft direkt auf **Arch, Fedora, Debian 10+, Ubuntu 20.04+, Linux Mint 20+, Pop!_OS, openSUSE und SteamOS**:

```bash
chmod +x dist/sector-null-linux-x86_64 dist/sector-null-server-linux-x86_64
./dist/sector-null-server-linux-x86_64 --port 7777
./dist/sector-null-linux-x86_64
```

Automatisierte Smoke-Tests (Einzelspieler, Dedicated Server & Co-op UDP-Loopback):

```bash
# Singleplayer Render-/Simulations-Smoke-Test
./build/ki_horror --smoke-test

# Headless Dedicated Server 2-Client Loopback-Smoke-Test
./build/ki_horror_server --smoke-test

# Vollständiger Co-op Dedicated-Server UDP-Loopback, 35x35 Mega-Maze, Mimic, Lore-HUD & Render-Smoke-Test
./build/ki_horror --coop-smoke-test

# Optional mit Offscreen-Treiber & Screenshot-Export (title.bmp, gameplay.bmp, coop_lobby.bmp, coop_gameplay.bmp)
SDL_VIDEODRIVER=offscreen ./build/ki_horror --coop-smoke-test --capture-dir /tmp/coop_shots
```

---

## 2-Spieler Co-op (Dedicated Server) Anleitung

### 1. Dedicated Server starten (`build/ki_horror_server` / `dist/sector-null-server-linux-x86_64`)

Der Dedicated Server läuft als eigener Prozess (auf einem Spieler-PC, im lokalen Netzwerk oder auf einem Linux-Server/VPS):

```bash
./build/ki_horror_server --port 7777 --difficulty medium --name "SECTOR-NULL-SRV"
# bzw. mit der portablen Release-Binary:
./dist/sector-null-server-linux-x86_64 --port 7777 --difficulty medium --name "SECTOR-NULL-SRV"
```

**CLI-Optionen des Dedicated Servers:**

| Option | Beschreibung |
|---|---|
| `--port <N>` | UDP-Spielport (Standard: `7777`, `0` = automatisch freier Port) |
| `--difficulty <small\|medium\|large>` | Standard-Labyrinthgröße (`small` 35×35, `medium` 45×45, `large` 55×55) |
| `--mode <easy\|normal\|nightmare>` | Standard-Spielmodus (`easy`/`leicht`, `normal` *[Standard]*, `nightmare`/`alptraum`) |
| `--seed <N>` | Fester Labyrinth-Seed (`0` = neuer Zufalls-Seed pro Run, Standard) |
| `--name <Text>` | Anzeigename des Servers in LAN-Browser & Lobby (Standard: `SECTOR-NULL-SRV`) |
| `--no-lan` | Deaktiviert automatische UDP LAN-Discovery-Beacons (Port `7778`) |
| `--verbose`, `-v` | Ausführliche Debug-Logs im Terminal & in der Log-Datei |
| `--log-file <Pfad>` | Eigener Pfad für die Log-Datei (Standard: `sector_null_server.log`) |
| `--smoke-test` | Führt automatischen 2-Client-Loopback-Test aus und beendet sich |
| `--help`, `-h` | Zeigt alle Server-Optionen an |

*(Auch der Client unterstützt `--difficulty`, `--mode`, `--seed`, `--join <ip:port>`, `--verbose` und `--log-file` sowie automatische Crash-Backtraces in `sector_null_client.log`.)*

### 2. Im lokalen Netzwerk (LAN – Auto-Discovery)
1. Starte den Dedicated Server auf einem Rechner im LAN (sendet automatisch LAN-Beacons über **UDP Port `7778`**, Spielport **UDP `7777`**).
2. **Beide Spieler:** Hauptmenü -> **`CO-OP (SERVER)`** -> entdeckten Server in der **LAN-SERVER-Liste per 1-Klick auswählen** (oder `SERVER IP:PORT` manuell eingeben und **`VERBINDEN`** klicken).
3. In der **2-Slot Server-Lobby** können Kartengröße (`KLEIN 35×35` / `MITTEL 45×45` / `GROSS 55×55`), Spielmodus (`LEICHT` / `NORMAL` / `NIGHTMARE`) und Seed (`0` = Zufall oder eigene Zahl / `[R]`) angepasst werden.
4. Beide klicken auf **`BEREIT`** (Match startet automatisch!) – oder Spieler 1 startet bei vollem Server direkt über **`RUN STARTEN`**.

### 3. Über das Internet (VPS / Router / VPN)
- **Dedicated Server auf einem Linux-VPS:** Kopiere `dist/sector-null-server-linux-x86_64` auf deinen VPS, gib **UDP Port `7777`** in der Firewall frei (z. B. `ufw allow 7777/udp`) und starte `./sector-null-server-linux-x86_64 --port 7777 --no-lan`. Beide Spieler verbinden sich im Client über **`CO-OP (SERVER)` -> `SERVER IP:PORT`** mit `<VPS-IP>:7777`.
- **Zu Hause über Router:** Im Router **UDP Port `7777`** auf die LAN-IP des Server-Rechners weiterleiten (Port-Forwarding) und öffentliche `IP:7777` teilen.
- **Ohne Port-Forwarding (Mesh-VPN):** Mit **Tailscale**, **ZeroTier** oder **WireGuard** verbinden sich beide Spieler direkt über die VPN-IP (`100.x.y.z:7777`).

### 4. Lokales Testen auf einem PC (1 Server + 2 Clients)
Starte den Dedicated Server und zwei Spiel-Clients in separaten Terminals:

```bash
# Terminal 1: Headless Dedicated Server auf UDP 7777
./build/ki_horror_server --port 7777 --difficulty small --seed 424242 --name "LOKAL-SRV"

# Terminal 2: Spieler 1 verbindet sich direkt mit dem Server
./build/ki_horror --join 127.0.0.1:7777

# Terminal 3: Spieler 2 verbindet sich direkt mit dem Server
./build/ki_horror --join 127.0.0.1:7777
```

> **Hinweis zum Live-Pause-Menü:** Im Co-op pausiert `Esc` die Spielwelt **nicht** – die Monster bewegen sich weiter! Du kannst live Mikrofon-Mute, Mic-Schwelle, Voice-Lautstärke, Maus-Empfindlichkeit und Grafik-Optionen anpassen oder die Verbindung sauber trennen. Nach Spielende können beide Spieler direkt über **`ZURÜCK ZUR LOBBY`** in die Server-Lobby zurückkehren.

### 5. Wiederverbinden bei Verbindungsabbruch
Bricht die Verbindung während eines Matches ab, versucht der Client **60 Sekunden** lang automatisch, sie wiederherzustellen (Anzeige `VERBINDUNG VERLOREN – VERBINDE NEU`, `Esc` bzw. Menü bricht ab). Der Server hält den Platz solange frei; nach der Rückkehr geht es mit demselben Spieler, Stand und Seed weiter. Ist gerade niemand verbunden, pausiert die Simulation. Ist das Match inzwischen beendet, landet man wieder in der Lobby.

**Einschränkung:** Das funktioniert nur bei Verbindungsverlust, **nicht** nach dem Schließen des Spiels, da das Wiedereintritts-Token nur im Arbeitsspeicher liegt. Ein bewusstes Trennen über das Menü gibt den Platz sofort frei.

---

## Steuerung

| Tastatur / Maus | Gamepad (Standard) | Aktion |
|---|---|---|
| `W A S D` | Linker Stick / D-Pad | Bewegen |
| `Maus` | Rechter Stick | Umsehen |
| `Shift` | `LT` | Sprinten (verbraucht Ausdauer, sehr laut) |
| `Strg` / `C` | `B` | Ducken / Schleichen (leise gegen Listener, geringere Sichtbarkeit) |
| `E` (drücken) | `A` | Interagieren (Türen, Spinde, Energiekerne & Items, Ausgang, optionale Spuren) |
| `E` (halten, Co-op) | `A` (halten) | Partner wiederbeleben (4 s), Doppel-Konsole aktivieren oder Solo-Notfall-Override (6 s) |
| `F` | `Y` | Taschenlampe Ein / Aus |
| `G` | `X` | Knicklicht werfen (Spieler 1: Neon-Grün, Spieler 2: Warm-Amber) |
| `X` | `R3` | Geräuschköder werfen |
| `T` | `RT` | Blendgranate werfen |
| `V` (halten, Co-op) | `LB` | Walkie-Talkie (bunkerweiter Funk mit Rauschen – hörbar für Jäger!) |
| `Q` (Co-op) | `RB` | Digitaler Funk-Ping (sendet Sektor-Signal ans Team – auch ohne Mikrofon) |
| `M` (Co-op) | `BACK` | Mikrofon Stumm / Aktiv umschalten |
| `Esc` | `START` | Pause- & Einstellungsmenü (im Co-op live ohne Spielstopp) |
| `F3` | – | Debug-Overlay (FPS, Seed, Slot/Ping/Net-Stats, Monster/Mimic-Zustände, Debug-Karte) |

### Tastenbelegung ändern
Hauptmenü oder Pause-Menü -> **`STEUERUNG`**: Aktion anklicken, dann die neue Taste bzw. den Gamepad-Knopf drücken (`Esc` / `START` bricht ab). Eine bereits belegte Eingabe wird getauscht; Tasten ersetzen die primäre Belegung. `Esc`, `F3` und `START` sind fest. Dort liegen auch **Gamepad-Empfindlichkeit**, **Y-Achse invertieren** und **`STANDARD WIEDERHERSTELLEN`**. Hinweise im HUD zeigen die belegte Taste bzw. – nach Gamepad-Nutzung – den Gamepad-Knopf.

### Gamepad
Gamepads werden über SDL3 erkannt und können im laufenden Spiel an- und abgesteckt werden (Trennen pausiert den Einzelspieler). In Menüs bewegen linker Stick / D-Pad einen sichtbaren Cursor, `A` klickt, `B` geht zurück; sobald die Maus bewegt wird, übernimmt sie wieder. Eine Server-Adresse kann nicht per Gamepad eingetippt werden (LAN-Liste bzw. zuletzt genutzte Adresse verwenden).

---

## Gespeicherte Daten & Statistik

Unter `$XDG_CONFIG_HOME/sector-null/` bzw. `~/.config/sector-null/`:

- `settings.cfg` – Einstellungen, Tastenbelegung, zuletzt genutzte Server-Adresse und Rufname (`--join` wird nicht gespeichert)
- `records.txt` – Runs, Fluchten, Tode und Bestzeiten je Kartengröße × Modus × Einzelspieler/Co-op (Hauptmenü -> **`STATISTIK`**)

Gezählt werden nur beendete Runs (Flucht oder Tod). Fehlende oder beschädigte Werte fallen auf den Standard zurück. Die Smoke-Tests lesen und schreiben diese Dateien nicht.

---

## Spielregeln & Tipps

1. **Energiekerne sammeln:**
   - **Einzelspieler:** **3 (`KLEIN`)**, **4 (`MITTEL`)** oder **5 (`GROSS`)** Kerne.
   - **Co-op Mega-Labyrinth:** **6 (`KLEIN 35×35`)**, **7 (`MITTEL 45×45`)** oder **8 (`GROSS 55×55`)** Kerne.
2. **Doppel-Konsolen & Vorratskammern (Co-op):** Nach dem Sammeln aller Kerne müssen beide Ausgangs-Konsolen innerhalb von 2,5 s gleichzeitig von beiden Spielern ausgelöst werden (oder per lautem 6-s-Solo-Notfall-Override, falls ein Spieler gefallen ist). Optionale Vorratskammern enthalten dringend benötigte Batterien & Knicklichter.
3. **Traue keinem Doppelgänger (`UNIT-09`):** Wenn dein „Partner“ komisch glitscht, eine leicht kränkliche Taschenlampe hat, nicht auf Funk reagiert oder verdächtige Funk-Pings / verzerrte Sprachfetzen sendet – **halte Abstand!**
4. **Verstecken & Türen:** Spinde schützen zuverlässig, solange dich kein Monster beim Einsteigen gesehen hat. Geschlossene Sicherheitstüren bremsen Verfolger kurz aus, erzeugen aber Lärm.

---

## Seeds

Im Titelmenü (und in der Co-op-Server-Lobby) wird der aktuelle 64-Bit-Seed angezeigt und kann frei geändert, auf `0` (`ZUFALL`) gesetzt oder per `[R]` zufällig neu gewürfelt werden. Derselbe Seed auf derselben Schwierigkeitsstufe und im selben Modus erzeugt immer exakt dasselbe Bunker-Labyrinth.

---

## Optionale eigene Audio-Dateien (`assets/audio/`)

Alle Soundeffekte werden beim Start prozedural synthetisiert. Um einzelne Sounds durch eigene `.wav`-Dateien zu ersetzen, lege einfach eine passende Datei in `assets/audio/` ab (z. B. `footstep_walk.wav`, `ambient_drone.wav`, `door_slam.wav`, `jumpscare.wav`, `radio_ping.wav`, `vault_open.wav`). Fehlende Dateien fallen automatisch auf den eingebauten Synthesizer zurück.
