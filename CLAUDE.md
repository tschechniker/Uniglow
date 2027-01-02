# Uniglow

Uniglow ist ein Open-Source-Controller für DMX-Licht inklusive Moving Lights, inspiriert von WLED. Er analysiert Musik über einen Line-Eingang und passt die Geschwindigkeit der Effekte daran an. Er läuft auf dem ESP32, später auch unter Linux, auf dem Raspberry Pi und in Docker.

Diese Regeln gelten für jede Änderung. Wenn eine Aufgabe einer Regel widerspricht, frag nach, statt sie zu umgehen.

## Name

Das Projekt heißt **Uniglow**. Der Name steht fest: nicht umbenennen, übersetzen, abkürzen oder durch einen Arbeitstitel ersetzen.

| Verwendung | Schreibweise |
|---|---|
| Fließtext, Oberfläche, Überschriften | `Uniglow` (nie `UniGlow`, `UNIGLOW` oder `Uni Glow`) |
| Repository, Binary, Docker-Image, Paket | `uniglow` |
| C++-Namespace | `uniglow` |
| Makros und Umgebungsvariablen | Präfix `UNIGLOW_` |
| Standard-Hostname im Netzwerk | `uniglow` |

WLED wird nur als Inspiration genannt. Uniglow darf nicht wie ein offizieller Ableger wirken.

## Architektur

- Der Kern (Fixtures, Effekte, Szenen, Kanalberechnung, Audioanalyse) ist portables C++17 ohne Aufrufe von ESP-IDF, FreeRTOS, POSIX oder Linux.
- Der Kern greift nur über schmale Interfaces auf Hardware zu: DMX-Ausgabe, Audio-Eingang, Uhr, Speicher.
- Abhängigkeiten zeigen nur nach innen: Plattformcode kennt den Kern, der Kern kennt keine Plattform.
- Zeit wird immer als Parameter übergeben. Im Kern gibt es keine Systemuhr und keinen unkontrollierten Zufall. Zufallseffekte bekommen einen Seed.
- Effekte rechnen mit einer fortlaufenden Phase, nicht mit `Zeit * Geschwindigkeit`. So darf sich die Geschwindigkeit jederzeit ändern, ohne dass Licht oder Bewegung springt.
- Effekte arbeiten auf Fähigkeiten (Dimmer, RGB, Weiß/Amber/UV, Pan/Tilt, Farbrad/Gobo, Shutter), nie auf festen Kanalnummern.
- Pan/Tilt unterstützt 8 und 16 Bit.
- DMX-Adressen sind nach außen 1 bis 512, intern 0 bis 511. Umgerechnet wird an genau einer Stelle.
- Keine Heap-Allokation in der Render-Schleife. Der ESP32 gibt das Speicherlimit vor.
- Die DMX-Ausgabe läuft getrennt von WLAN und Weboberfläche und darf von ihnen nicht blockiert werden.

### Audio

Der Weg ist immer: Audio-Eingang → Analyse → Merkmale → Reaktionsregeln → Geschwindigkeit.

- Der Plattformcode liefert nur Samples in festen Blöcken (Mono, Abtastrate als Parameter). Die gesamte Analyse liegt im Kern.
- Die Analyse liefert Merkmale: Pegel, Bass/Mitten/Höhen, Beat, geschätztes Tempo (BPM) mit Verlässlichkeit, Klangwechsel, Energie und Stille.
- Effekte und Szenen kennen nur diese Merkmale, nie rohe Samples.
- Reaktionsregeln sind konfigurierbar und je Effekt abschaltbar. Sie ändern nur die Geschwindigkeit.
- Im Automatikmodus darf die Musik Szenen wechseln, aber nie durch einzelne Beats. Im manuellen Modus wechselt nur der Nutzer.
- Die Empfindlichkeit passt sich automatisch an den Pegel an. Rauschen bei Stille darf keine Reaktion auslösen.
- Geschwindigkeiten ändern sich geglättet und innerhalb fester Grenzen. Szenen werden überblendet, damit das Licht nicht hektisch wird.
- Bei unsicherem Tempo behält Uniglow das letzte verlässliche Tempo. Bei Stille, ohne Signal oder solange noch kein Tempo erkannt wurde, läuft es mit der eingestellten Grundgeschwindigkeit.
- Die Blitzfrequenz ist auch bei Audiosteuerung durch eine einstellbare Obergrenze beschränkt.
- Die Audioanalyse darf die DMX-Ausgabe nie blockieren. Bei Überlast fallen Audioblöcke weg, keine DMX-Bilder.
- Die FFT ist eigener Code. ESP-DSP und ALSA-Bibliothek (`libasound`) sind externe Abhängigkeiten und brauchen eine Genehmigung.
- Audio wird nur im Arbeitsspeicher verarbeitet, nie gespeichert oder übertragen.

### WLAN

- Uniglow arbeitet auf dem ESP32 ausschließlich als Access Point mit eigener SSID. Es verbindet sich nie mit einem anderen WLAN.
- Kein Station-Modus, keine Netzsuche und keine Eingabe fremder Zugangsdaten, auch nicht vorbereitend oder als Option.

### ESP32-Boards und Speicher

| Board | PlatformIO-Umgebung |
|---|---|
| ESP32-S3-DevKitC-1 N16R8 | `esp32s3_n16r8` |
| LOLIN S3 | `lolin_s3` |
| Arduino Nano ESP32 | `arduino_nano_esp32` |

- Alle Boards haben 16 MB Flash und 8 MB Octal-PSRAM und teilen sich `sdkconfig.defaults` und `partitions.csv`. PSRAM ist Pflicht, Boards ohne PSRAM werden nicht unterstützt.
- Große Puffer und Objekte gehören ins PSRAM: statische mit `EXT_RAM_BSS_ATTR`, dynamische ab 16 KB landen von selbst dort.
- Task-Stacks, DMA-Puffer (DMX, Audio), atomare Variablen und alles, was Interrupts nutzen, bleiben im internen RAM.
- Der Programmcode läuft aus dem PSRAM (`CONFIG_SPIRAM_XIP_FROM_PSRAM`). Nur so läuft das Licht weiter, während der Flash schreibt oder löscht. Ohne diese Option sind Flash-Zugriffe im laufenden Betrieb nicht erlaubt.
- Die Partition `show` enthält nur die Show und wird nie automatisch gelöscht, auch nicht bei Fehlern.
- PSRAM ist eine Sache der Plattform: Der Kern kennt weder PSRAM noch `EXT_RAM_BSS_ATTR`.
- Pins stehen nur in `src/platform/esp32/board_pins.h`. GPIO4 bis 7 sind für den I2S-Wandler reserviert.
- Änderungen an der Firmware müssen für alle drei Boards bauen. Ein neues Board braucht die Zustimmung des Maintainers und einen Eintrag in `platformio.ini`, in der CI-Matrix, im README, in `docs/esp32.md` und in `.github/release-notes.md`.

### Ordner

```text
lib/core/            portabler Kern
src/platform/esp32/  ESP32-Anbindung
src/platform/linux/  Linux-Anbindung und simulierte Ausgabe
src/platform/sockets/ Servercode für Linux und ESP32 (POSIX-Sockets, dort über lwIP)
web/                 Weboberfläche
skills/              Skill für KI-Apps, die eine Show schreiben (auch in der Oberfläche und im Release)
library/             Gerätebibliothek, erzeugt von scripts/import_fixtures.py aus den Daten von QLC+, nie von Hand ändern
test/                Unit-Tests
scripts/             Hilfsskripte
packaging/debian/    Dateien des Debian-Pakets (Benutzerdienst, Konfiguration, Paketskripte)
packaging/apt/       Schlüssel, Quellendatei und Anleitung für das APT-Repository
docs/                Dokumentation (README zeigt nur das Wichtigste)
docs/images/         Bilder der Oberfläche, erzeugt von scripts/screenshots.py
docs/hardware/       Bauanleitung, Verdrahtungspläne und Tabellen (erzeugt aus wiring.json)
```

## Abhängigkeiten

**Grundsatz: keine externen Abhängigkeiten.** Erst die Standardbibliothek und die Plattform nutzen, dann selbst schreiben. Eine Bibliothek ist die letzte Möglichkeit.

Erlaubt sind ohne Rückfrage nur:

- C++17-Standardbibliothek
- ESP-IDF mit den mitgelieferten Komponenten (nur im ESP32-Code)
- POSIX- und Linux-Systemaufrufe (nur im Linux-Code, POSIX-Sockets auch in `src/platform/sockets/`)
- PlatformIO als Build-Werkzeug und Unity als Test-Framework (nie im ausgelieferten Programm)
- offizielle GitHub Actions (`actions/*`), auf einen Commit-Hash festgelegt

Alles andere braucht **vorher** die Zustimmung des Maintainers. Das gilt auch für `lib_deps`, Komponenten aus der ESP Component Registry, Git-Submodule und in das Repo kopierten Fremdcode. Nenne in der Anfrage:

1. welches Problem die Abhängigkeit löst
2. warum eine eigene Lösung nicht vertretbar ist
3. Lizenz, Größe (Flash/RAM) und Pflegezustand

Genehmigte Ausnahmen werden mit fester Version und Begründung in `DEPENDENCIES.md` eingetragen.

**Ausnahme Kryptografie:** TLS, Hashing und Ähnliches nie selbst schreiben. Dafür die mitgelieferte Bibliothek der Plattform nutzen oder nachfragen.

Eigene Parser (JSON, HTTP, Art-Net, sACN) verarbeiten nicht vertrauenswürdige Daten. Sie prüfen jede Länge, begrenzen Größe und Verschachtelungstiefe und haben Tests mit kaputten und abgeschnittenen Eingaben.

## Web-Frontend

Reines HTML, CSS und JavaScript, das der Browser direkt ausführt.

- Kein Framework, kein npm, keine `package.json`, kein Bundler, kein Transpiler, kein TypeScript, kein CSS-Präprozessor
- Keine externen Ressourcen: kein CDN, keine Web-Fonts, keine Icon-Bibliothek, kein Tracking. Die Oberfläche funktioniert vollständig ohne Internet.
- Systemschriften, Icons als eigenes Inline-SVG
- Native Mittel: ES-Module, Web Components, `fetch`, `<dialog>`, CSS Custom Properties, Grid
- Live-Daten über Server-Sent Events, Befehle über HTTP-Anfragen
- Nutzereingaben mit `textContent` ausgeben, nie mit `innerHTML`
- Zuerst fürs Smartphone gestalten, per Tastatur bedienbar, helles und dunkles Farbschema
- Budget: alle Dateien zusammen höchstens 100 KB mit gzip. Die Gerätebibliothek (`library/fixtures.json`) hat ein eigenes Budget von 60 KB und wird erst geladen, wenn jemand ein Gerät sucht.

Nötige Build-Schritte wie Komprimieren und Einbetten in die Firmware erledigt ein Skript, das nur die Python-Standardbibliothek nutzt.

## Commits

Jeder Commit folgt [Conventional Commits 1.0.0](https://www.conventionalcommits.org/en/v1.0.0/):

```text
<type>(<scope>): <description>
```

- **Typen:** `feat`, `fix`, `docs`, `style`, `refactor`, `perf`, `test`, `build`, `ci`, `chore`, `revert`
- **Scopes (optional):** `core`, `effects`, `fixtures`, `scenes`, `dmx`, `audio`, `artnet`, `web`, `esp32`, `linux`, `docker`
- Beschreibung auf Englisch, im Imperativ, klein beginnend, ohne Punkt am Ende
- Erste Zeile höchstens 72 Zeichen
- Inkompatible Änderungen mit `!` vor dem Doppelpunkt und einem Footer `BREAKING CHANGE: ...`
- Ein Commit enthält genau eine logische Änderung samt zugehörigen Tests
- Nur committen, wenn Build und Tests fehlerfrei sind
- Commits, an denen Claude mitgewirkt hat, enden mit einem Footer `Co-Authored-By: Claude <Modell> <noreply@anthropic.com>`

```text
feat(effects): add circle movement for pan/tilt
fix(dmx): keep channel 512 inside the universe
feat(scenes)!: store effect speed in milliseconds
```

`scripts/commit-msg` prüft das Format als reines Shell-Skript, ohne commitlint oder husky. Einmalig aktivieren:

```sh
git config core.hooksPath scripts
```

Die CI prüft Commits mit demselben Skript.

## Branches und Pull Requests

- Nie direkt auf `main` committen. Änderungen kommen nur über einen Pull Request nach `main`.
- Einzige Ausnahme ist der Release-Workflow: Er pusht den Commit `chore: release X.Y.Z` und den Tag direkt auf `main`.
- Vor der ersten Änderung einer Aufgabe wird von aktuellem `main` ein passender Branch angelegt. Steht der Arbeitsordner noch auf `main`, zuerst den Branch wechseln, dann Dateien ändern.
- Jede Änderung entsteht in einem eigenen Branch nach [Conventional Branch](https://conventional-branch.github.io/): `<type>/<description>`
- **Typen:** `feature`, `bugfix`, `hotfix`, `release`, `chore`
- Beschreibung auf Englisch, nur Kleinbuchstaben, Ziffern und einzelne Bindestriche, zum Beispiel `feature/core-foundation`

## Releases

- Ein Release startet nur der Maintainer von Hand über den Workflow `Release` in GitHub Actions.
- Die Version ergibt sich aus den Conventional Commits, die Regeln stehen in `cliff.toml`. Version nie von Hand ändern, keine Tags oder Releases von Hand anlegen.
- Das APT-Repository auf GitHub Pages entsteht am Ende des Releases aus den Paketen der letzten fünf Releases, siehe `packaging/apt/README.md`. Der Signaturschlüssel wird nie ohne Zustimmung des Maintainers gewechselt, sonst bekommen Nutzer keine Updates mehr.
- Kommt eine weitere Stelle mit der Version dazu, wird sie in `scripts/set_version.py` ergänzt.
- CVE-Funde in der Firmware blockieren das Release. Ausnahmen stehen mit Begründung in `.github/cve-exceptions.json` und brauchen die Zustimmung des Maintainers.

## Tests und Befehle

```sh
pio test -e native     # Unit-Tests ohne Hardware
pio run -e native      # Linux-Programm bauen
test/integration/run.py # Integrationstest, braucht das gebaute Linux-Programm
test/web/run.py        # Tests für Export, Import, Updates und Lampensuche in der Oberfläche, braucht das Linux-Programm und Firefox
test/skill/run.py      # vergleicht den Skill für KI-Apps mit dem Linux-Programm
test/library/run.py    # Tests für die Gerätebibliothek und ihren Import, braucht das Linux-Programm
test/embed_web/run.py  # Tests für das Einbetten der Weboberfläche
test/alsa/run.py       # Tests für Soundkarten ohne Audiodienst, mit simuliertem Kernel
test/udmx/run.py       # Tests für den uDMX-Adapter, mit simuliertem Kernel
test/debian/run.py     # Tests für das Debian-Paket, braucht linux_release; installiert nur in der CI
test/apt/run.py        # Tests für das APT-Repository, mit echtem apt und Testschlüssel
test/docs/run.py       # prüft Links und Bilder der Dokumentation
test/hardware/run.py   # vergleicht Verdrahtungspläne und Tabellen mit board_pins.h
test/release/run.py    # Tests für Versionsregeln und Changelog, vollständig nur mit git-cliff
scripts/screenshots.py # erzeugt docs/images neu, braucht das Linux-Programm und Firefox
pio run -e linux_release # statisch gelinktes Linux-Programm für Releases
pio run -e esp32s3_n16r8      # Firmware für ESP32-S3-DevKitC-1 N16R8
pio run -e lolin_s3           # Firmware für LOLIN S3
pio run -e arduino_nano_esp32 # Firmware für Arduino Nano ESP32
pio run -e esp32s3_n16r8_selftest # DMX-Selbsttest, nur für das Board, nie ausliefern
```

- Jede Funktion im Kern hat Tests, jeder Bugfix einen Test, der den Fehler vorher zeigt.
- Grenzfälle immer testen: Kanal 1 und 512, überlappende Fixtures, 16-Bit-Werte, Zeitüberlauf.
- Audioanalyse mit im Test erzeugten Signalen prüfen: Sinustöne, Klickspuren mit bekanntem Tempo, Rauschen, Stille, Übersteuerung. Keine urheberrechtlich geschützte Musik ins Repo legen.
- Tests nie löschen, überspringen oder abschwächen, nur damit sie durchlaufen.
- Compiler-Warnungen im eigenen Code gelten als Fehler.

## Arbeitsweise

- Vor größeren Änderungen einen kurzen Plan zeigen und auf Freigabe warten.
- Nur den vereinbarten Umfang bauen, keine Funktionen auf Vorrat.
- Bei jeder Änderung an Design oder Bedienung die Dokumentation prüfen und bei Bedarf im selben Branch aktualisieren: README, `docs/`, die Bilder in `docs/images/` und ihre Alternativtexte.
- Bilder nur mit `scripts/screenshots.py` erzeugen und nur einchecken, wenn sich die gezeigte Ansicht sichtbar geändert hat. Bilder mit Live-Daten sehen bei jedem Lauf etwas anders aus, das allein ist kein Grund.
- Code, Kommentare, Commits und öffentliche Dokumentation auf Englisch. Antworten an den Maintainer auf Deutsch.
- Keinen Code aus WLED oder anderen Projekten übernehmen, ohne vorher auf die Lizenz hinzuweisen und Zustimmung einzuholen.
- Offen sagen, was nicht geprüft werden konnte, besonders alles, was echte Hardware braucht.