# Plan: Flammenfarben mit Chemikalien

Status: umgesetzt in Fireplace 1.1.16 · 2026-12-17 · Internes Planungsdokument (wird nicht paketiert)

Abweichungen vom ursprünglichen Plan, die beim Feintuning entstanden sind, sind unten eingearbeitet:
Landestellen (Abschnitt 6), Farbtrennung bei Überlappung (Abschnitt 8) und Kalium-Farbton (Abschnitt 5).
Offen ist nur noch die Messung auf dem Raspberry Pi (Abschnitt 13).

[Features im Detail](features.md) · [Development](development.md)

## 1. Ziele

1. Über die Web-Remote kann man eine von **fünf Chemikalien** ins Feuer werfen. Jede färbt die Flammen in einer
   eigenen, physikalisch plausiblen Farbe.
2. Die **Menge ist begrenzt**: Pro Wurf 1–5 Portionen, und die Glut nimmt insgesamt höchstens 5 Portionen auf.
   Eine Portion färbt etwa 2 Minuten lang, 5 Portionen also **gut 10 Minuten**.
3. Ein **Clean-up-Befehl** entfernt alle Chemikalien sofort, und die Farben klingen innerhalb weniger Sekunden aus.
   Er ist in der Remote, als API-Aufruf, als HTTP-Endpunkt (Home Assistant) und per Taste verfügbar.
4. **Ohne Chemikalien bleibt das Feuer exakt wie heute**: dasselbe Bild bis aufs Byte, dieselbe Strömung, dieselben
   Funken und dieselbe Performance. Alle bestehenden Funktionen laufen unverändert weiter.

### Nicht-Ziele

- Keine Veränderung an Flammenform, Strömung, Holz, Brenndauer oder Sägemehl. Chemikalien färben nur.
- Keine Persistenz: Nach einem Neustart ist die Glut sauber, genauso wie die Feuer-Regler zurückgesetzt werden.
- Kein Vorrat oder Inventar, das sich über Stunden auffüllt. Die Begrenzung entsteht durch die Kapazität der Glut.
- Kein eigener Sound in v1 (siehe [Später](#15-später)).

## 2. Entscheidungen

| # | Frage | Entscheidung (Empfehlung) |
| --- | --- | --- |
| D1 | Welche fünf Chemikalien? | Strontiumchlorid (rot), Kochsalz (gelb), Borsäure (grün), Kupfer(II)-chlorid (blau), Kaliumchlorid (lila). Damit ist das Spektrum abgedeckt |
| D2 | Wie wird die Menge begrenzt? | 1–5 Portionen pro Wurf. Die Glut hält **insgesamt** höchstens 5 Portionen, über alle Chemikalien zusammen, analog zu den 5 Holzscheiten |
| D3 | Wie lange wirkt eine Portion? | 120 s bei normaler Hitze und Geschwindigkeit. Mehr Hitze oder Tempo verbraucht schneller, wie beim Holz |
| D4 | Ändert ein Wurf die Flammenphysik (Aufflackern wie bei Sägemehl)? | **Nein.** Das „Aufflammen“ beim Wurf ist rein visuell (Farbblitz und Partikel). So bleibt die Simulation unberührt |
| D5 | Wie sieht die Farbe aus, gleichmäßig oder räumlich? | Räumlich: Ein passives Farbstoff-Feld wird mit der Strömung transportiert. So entstehen farbige Zungen neben normal orangen Flammen, wie bei echtem Flammenfärber |
| D6 | Wie wird die Gleichheit des Bildes ohne Chemie garantiert? | Zweite Shader-Variante per `#define CHEMISTRY`. Ohne Chemie läuft exakt der heutige GLSL-Code |
| D7 | Bei Pause oder ausgeschaltetem Feuer? | Die Wirkzeit wird gehalten, wie beim Holz |
| D8 | Holz ist komplett abgebrannt? | Chemikalien werden mit verbrannt, die Glut ist danach sauber |
| D9 | Clean-up mit Rückfrage? | Nein. Es gehen keine Daten verloren, und der Befehl soll schnell gehen |
| D10 | HTTP-Endpunkt fürs Einwerfen? | v1 nur `chemicals-clear`. Einwerfen per Endpunkt kommt später |
| D11 | Tastatur? | `1`–`5` werfen eine Portion der jeweiligen Chemikalie, `C` räumt auf |
| D12 | Sicherheitshinweis? | Ein Satz in `features.md`: Fireplace simuliert die Farben, also keine Chemikalien in ein echtes Feuer werfen |

## 3. Ist-Analyse: Was das Feature berührt

| Datei | Heute | Relevanz |
| --- | --- | --- |
| [src/burn.hpp](../src/burn.hpp) | `Burn`: Holzstücke, Brennstoff, `sinceLog`/`sinceDust`, Kapazität 5 | Vorbild für das Mengen- und Zeitmodell. Bleibt **unverändert** |
| [src/fire.cpp](../src/fire.cpp) | 288 × 120 Strömungsgitter, drei Gas-Ebenen, `advect → inject → project → driftSparks → shedCinders`, ein `mt19937` für alle Zufallswerte | Das Farbfeld wird als **zusätzlicher, passiver Pass** angehängt. Der RNG darf nicht mitbenutzt werden, sonst ändern sich alle Funken |
| [assets/fire.frag](../assets/fire.frag) | `flame()` mappt Gasdichte auf feste Orange-, Gelb- und Weißtöne. Dazu kommen Raumlicht (`base += … * light`), Streulicht (`scatter`) und versteckte Flammen-Buchstaben über `firelight.r` | Hier entsteht die Farbe. Der Buchstabe in den Flammen hängt am Rotkanal und muss bei blauen oder grünen Flammen sichtbar bleiben |
| [src/renderer.cpp](../src/renderer.cpp) | Ein Feuer-Programm, Textur-Units 0–4 (hearth, field, noise, wood, letter). Funken mit eigenem Mini-Shader. `reload()` behält das alte Programm, wenn das Kompilieren fehlschlägt | Zweite Programm-Variante, Unit 5 für das Farbfeld, eigener Shader für farbige Partikel |
| [src/remote.cpp](../src/remote.cpp) | `DisplayState` unter `lock`, `expire()` treibt `Burn` und Nachrichten pro Frame, `/api/*`-Routen, Button-Controls mit Token-Dateien | Neuer Zustand `Chemistry` in `DisplayState`, neue Route, neuer Control `chemicals-clear` |
| [src/main.cpp](../src/main.cpp) | Pro Frame `remote.state()` → `fire.setBurn()` → `fire.advance()` → `renderer.draw()`. Tastatur W/F/Space/↑↓/R/Q | `fire.setChemistry()`, Tasten `1`–`5`/`C`, CLI `--chemical` |
| [assets/index.html](../assets/index.html), [remote.js](../assets/remote.js), [remote.css](../assets/remote.css) | Feuer-Karte mit Holz-Block (`updateBurn`), HTTP-Endpunkte-Dialog, Home-Assistant-Generator | Neuer Block „Flame colors“, Endpunkt und HA-Button |

**Geprüft am 2026-12-17:** Zwei Läufe von `fireplace --snapshot … --size 1434x600 --frames 120` auf diesem Mac
ergeben byte-identische PNGs (SHA-1 `7f16c04…`). Der Render ist also deterministisch, und eine Golden-Image-Prüfung
(Abschnitt 13) ist ein harter Nachweis für „unverändert“.

## 4. Benutzererlebnis

### Remote: neuer Block in der Feuer-Karte

Er steht unter dem Holz-Block und über **HTTP endpoints**.

```text
Flame colors                                    2 of 5 scoops
(●) Strontium   ( ) Table salt   ( ) Boric acid
( ) Copper      ( ) Potassium
Amount   [−]  2 scoops  [+]                     ≈ 4 min
[ Throw into the fire ]                       [ Clean up ]

● Copper chloride · blue       ▓▓▓▓▓▓░░   3:40 left
● Strontium chloride · crimson ▓▓░░░░░░   1:10 left
```

- Die Chips sind eine Radiogruppe mit Farbpunkt **und** Namen, Farbe ist also nie die einzige Information.
- Die Menge ist auf den freien Platz begrenzt. Ist die Glut voll, wird der Wurf-Button deaktiviert, mit dem Hinweis
  „The coals hold up to 5 scoops.“
- Ist das Feuer aus oder kein Holz mehr da, ist Werfen deaktiviert: „Switch on the fire to add colors.“
- Bei Pause wird geworfen und das Feuer fortgesetzt, so wie **Add log** es heute auch tut.
- **Clean up** ist nur aktiv, wenn etwas in der Glut liegt. Die Liste zeigt Restzeit und Balken pro Chemikalie.
- Die Farbpunkte kommen über CSS-Klassen (`.chem-copper { --hue: … }`), nicht über Inline-Styles, wegen der
  Content-Security-Policy `default-src 'self'`.
- Synchronisiert über alle gekoppelten Geräte, über den bestehenden `/api/messages`-Poll.

### Auf dem Bildschirm

1. **Wurf (0–0,6 s):** Ein heller Pulverschwall fällt aus der Mitte in die Glut, mit eigenen Partikeln. Kupferchlorid
   ist blaugrün, die anderen sind weißlich.
2. **Aufleuchten (0,5–2 s):** An der Landestelle schießen farbige Funken hoch, und die Farbe startet mit einem kurzen
   Farbblitz.
3. **Brennphase:** Farbige Zungen steigen aus dem Bereich der Glut, wo die Chemikalie liegt, gemischt mit normal
   orangen Flammen. Mehr Portionen bedecken eine breitere Fläche. Bei 5 Portionen ist es fast die ganze Glut.
4. **Ausklingen:** In den letzten ~30 s der Wirkzeit wird die Farbe schwächer und verschwindet.
5. **Clean up:** Es entsteht kein neuer Farbstoff mehr. Der vorhandene steigt mit der Strömung ab, und nach 2–3 s ist
   das Feuer wieder exakt das ursprüngliche.

### Tastatur

| Taste | Aktion |
| --- | --- |
| `1`–`5` | Eine Portion Strontium, Salz, Borsäure, Kupfer oder Kalium einwerfen |
| `C` | Clean up |

Tastenwiederholung wird wie heute für alles außer ↑/↓ ignoriert, Gedrückthalten wirft also nicht mehrfach.

## 5. Die fünf Chemikalien

Die Shaderwerte sind Startwerte fürs Tuning. Das **Gewicht** bestimmt, wie stark sich eine Chemikalie in
Mischzonen durchsetzt. Natrium überdeckt in echt jedes Kalium-Lila, das ist hier bewusst nachgebildet.

| Key | Anzeige (Remote) | Flammenfarbe | Farbton `hue` | Pulver | Gewicht |
| --- | --- | --- | --- | --- | --- |
| `strontium` | Strontium chloride · crimson | Karminrot | `(1.00, 0.12, 0.16)` | weiß | 1.0 |
| `sodium` | Table salt · yellow | Leuchtendes Zitronengelb | `(1.00, 0.80, 0.12)` | weiß | 1.6 |
| `boron` | Boric acid · green | Hellgrün | `(0.30, 1.00, 0.18)` | weiß | 1.0 |
| `copper` | Copper chloride · blue | Blau mit türkisen Rändern | `(0.12, 0.50, 1.00)` | blaugrün | 1.0 |
| `potassium` | Potassium chloride · lilac | Zartes Lila | `(0.60, 0.34, 1.00)` | weiß | 0.7 |

## 6. Mengen- und Zeitmodell

Neuer Header `src/chemistry.hpp`, header-only wie `burn.hpp`:

```cpp
struct Chemistry {
    static constexpr int kinds = 5;
    static constexpr double capacity = 5;        // Portionen in der Glut, alle Sorten zusammen
    static constexpr double scoopSeconds = 120;  // pro Portion bei Hitze 100 und Tempo 100
    struct Charge {
        double scoops = 0;      // verbleibende Menge
        double since = 100;     // Feuer-Sekunden seit dem letzten Wurf (Aufleuchten)
        float x = 0;            // Landestelle in Hearth-Pixeln
        unsigned serial = 0;    // zählt Würfe, damit Fire neue Würfe erkennt
    };
    std::array<Charge,kinds> charges{};
    unsigned throws = 0;

    double load() const;                        // Summe aller scoops
    int add(int kind, int scoops);              // gibt die tatsächlich eingeworfene Menge zurück, 0 = voll
    void advance(double fireSeconds, int heat); // fireSeconds ist bereits mit dem Tempo skaliert
    void clear();
    float strength(int kind) const;             // 0..1, smoothstep(0, 0.25, scoops)
    double secondsLeft(int kind, int heat, int speed) const;
};
```

- **Verbrauch:** Jede Sorte brennt unabhängig mit `heat/100 / scoopSeconds` Portionen pro Feuer-Sekunde. Bei
  Standardwerten sind 5 Portionen nach 600 s verbraucht. Die letzten 0,25 Portionen (30 s) blenden aus. Die Rechnung
  ist `seconds*heat/(100*scoopSeconds)`, weil `heat*0.01` binär nicht exakt ist. Reste unter 1e-9 werden zu 0.
- **Kapazität:** `add()` wirft `min(scoops, capacity - load())` ein. Ein erneuter Wurf derselben Sorte addiert zur
  Menge, setzt `since = 0` und erhöht `serial`.
- **Landestelle:** Sie ist deterministisch, ohne Zufall. Aus der Liste
  `970, 690, 1250, 640, 1300, 830, 1110, 760, 1180, 900, 1040` wird die erste Stelle mit dem größten Abstand zu den
  anderen aktiven Sorten gewählt. Die erste Sorte landet also in der Mitte, fünf Sorten verteilen sich auf
  640/830/970/1110/1300. Folgewürfe derselben Sorte behalten ihre Stelle. Die ursprüngliche Formel mit dem goldenen
  Schnitt ließ drei Sorten fast an derselben Stelle landen. Die halbe Breite des Bereichs ist `240 + 180 * scoops`
  Hearth-Pixel, damit 5 Portionen das ganze Feuer färben.
- **Zeitquelle:** `Remote::Impl::expire()` ruft `chemistry.advance()` nur auf, wenn das Feuer an ist und nicht
  pausiert. Den Zustand dafür erfasst es **vor** `burn.advance()`, mit der aktiven Zeit × `speed/100`.
  `Burn::advance()` liefert bei Pause bewusst weiterlaufende Sekunden für die Nachrichten-Timer, die dürfen hier
  nicht durchschlagen.
- **Ausgebrannt:** Ist nach `burn.advance()` `!burn.power && burn.fuel == 0`, folgt `chemistry.clear()` (D8).

## 7. Architektur

```text
Browser ─POST /api/chemicals─▶ Remote::Impl (lock) ── DisplayState.chemistry ──┐
Taste 1–5 / C ─▶ Remote::throwChemical / clearChemicals                         │ Kopie pro Frame
/button/chemicals-clear/<token> ─▶ Remote::Impl::press                          ▼
                                                     main: fire.setChemistry(state.chemistry)
                                                     Fire::advance(): bestehende Schritte unverändert,
                                                                     danach Farbstoff-Pass (nur wenn aktiv)
                                                     Renderer::draw(): Programmvariante wählen
```

Es gibt keine neuen Threads und keine neuen Dateien unter `~/.fireplace`, außer der Token-Datei
`button-chemicals-clear.token`, sobald der Endpunkt aktiviert wird. Der Zustand folgt exakt dem Muster von `Burn`.

| Neue oder geänderte Datei | Änderung |
| --- | --- |
| `src/chemistry.hpp` (neu) | Mengen- und Zeitmodell, Farbtabelle, Namen ↔ Index |
| `src/fire.{hpp,cpp}` | `setChemistry()`, Farbstoff-Feld, eigene Partikel, `tint()`-Textur, `tinted()` |
| `src/renderer.{hpp,cpp}` | Zweite Programmvariante, Textur-Unit 5, Partikel-Shader für farbige Partikel |
| `assets/fire.frag` | Neuer Code ausschließlich innerhalb `#ifdef CHEMISTRY` |
| `src/remote.{hpp,cpp}` | `DisplayState::chemistry`, Route `/api/chemicals`, Control `chemicals-clear`, `throwChemical()`/`clearChemicals()`, JSON-Feld `chemicals` |
| `src/main.cpp` | `setChemistry`, Tasten, `--chemical NAME[:SCOOPS]`, Hilfetext |
| `assets/index.html`, `remote.js`, `remote.css` | Block „Flame colors“, Endpunkt, Home-Assistant-Button |
| `Makefile` | `smoke` um einen Farb-Snapshot erweitern |

## 8. Simulation: passives Farbstoff-Feld

Grundregel: **Der Farbstoff liest die Strömung, schreibt sie aber nie.** `air`, `pressure`, `glow`, `particles` und
`rng` bleiben unberührt.

```cpp
// fire.hpp, zusätzliche private Member
struct Dye { float r, g, b, a; };      // r,g,b vormultipliziert mit a
std::vector<Dye> dye, dyeNext;         // 288 × 120, erst beim ersten Wurf alloziert
Chemistry chemistry;
std::array<unsigned,Chemistry::kinds> seen{};   // zuletzt gesehene serial pro Sorte
std::array<double,Chemistry::kinds> burst{};    // Simulationszeit seit dem Wurf
std::mt19937 colorRng{7};              // getrennter RNG, der Haupt-RNG bleibt unangetastet
std::vector<Spark> colored;            // eigene Liste, höchstens 48 Einträge
std::array<std::uint8_t,Fire::width*Fire::height*4> tintPixels{};
```

`advance()` bekommt nur einen Anhang am Ende. Die bestehende Reihenfolge bleibt identisch:

```cpp
void Fire::advance() {
    ...                         // unverändert: stack.update, advect, inject, project, driftSparks, shedCinders
    if (chemistry.load()>0 || dyeLeft) {
        injectDye();            // in der Quellzone, proportional zur Gasdichte und Landestellen-Maske
        advectDye();            // Semi-Lagrange mit air[i].u/v, Verlust ähnlich wie Gas, etwas langsamer
        driftColored();         // Pulver und farbige Funken, colorRng, skaliert mit dem Sparks-Regler
    }
}
```

- **Injektion:** Die Zellen der Quellzone (je Spalte vom Boden bis `stack.sourceHeight()` + 4 Zeilen) werden
  jeden Schritt um 8 % in Richtung des Zielwerts gezogen. Das ergibt ~0,5 s Ein- und Ausblenden. Mit
  `w_k(x) = strength_k · reach_k(x) · weight_k` ist die Abdeckung `0.5 · min(1, Σw_k) + 0.5 · min(1, Σ flare_k)`. Die
  bestehende Funktion `flare()` liefert den Farbblitz. **Farbtrennung:** Ein lineares Mischen ergab bei Überlappung
  ein trübes Grau. Deshalb wird der Farbton mit `w_k⁴` gewichtet, sodass die stärkste Sorte gewinnt. Bei mehreren
  Sorten moduliert zusätzlich `0.55 + 0.45 · sin(0.03 · x + 2.4 · k + 0.5 · t)` die Gewichte, und benachbarte Sorten
  steigen als abwechselnde Zungen auf.
- **Neue Würfe erkennt** `setChemistry()` am Vergleich von `serial` mit `seen`. Dann wird `burst_k = 0` gesetzt und
  ein Partikelschwall erzeugt. `burst` läuft in Simulationszeit, die Snapshots bleiben dadurch reproduzierbar.
- **`dyeLeft`** wird beim Advect mitgeführt (max `a` > 1/255). Nach einem Clean-up ist das Feld in ~2–3 s leer. Danach
  läuft kein Farb-Pass mehr, und der Renderer nimmt wieder das Standardprogramm.
- **Kosten:** Ein zusätzlicher Pass über 34 560 Zellen mit 4 Floats, nur solange Farbe sichtbar ist. Dazu kommt ein
  Upload von 138 KB pro Frame. Ohne Chemikalien ist der Zusatzaufwand 0.

## 9. Rendering

### Zwei Programmvarianten aus derselben Datei

`compile()` stellt heute `version` voran. Die Variante bekommt zusätzlich `#define CHEMISTRY\n`. `reload()` linkt
**beide** Varianten zuerst und tauscht erst danach. Das bestehende Verhalten „bei Fehler das alte Programm behalten“
bleibt so für beide erhalten. `draw()` wählt `fire.tinted() ? chemistryProgram : program`. Die Uniform-Locations
werden wie bisher pro Frame über den Namen geholt, jetzt vom aktiven Programm.

Ohne Chemie entfernt der Präprozessor den gesamten neuen Code. Das Standardprogramm ist dann **textgleich mit
heute**, und Compiler-Effekte (FMA, Umordnung) können das Bild nicht verändern.

### Shader-Änderungen, nur in `#ifdef CHEMISTRY`

```glsl
uniform sampler2D tint;     // Unit 5: rgb vormultipliziert, a = Abdeckung
uniform vec4 tintLight;     // mittlere Farbe und Stärke für das Raumlicht

// Die Luminanz bleibt erhalten, nur der Farbton wird getauscht. Dadurch bleiben Form,
// Flackern und Kern exakt die des bestehenden flame().
vec3 recolor(vec3 c, vec3 hue, float amount) {
    float l = dot(c, vec3(0.30, 0.55, 0.15));
    float h = dot(hue, vec3(0.30, 0.55, 0.15));
    vec3 colored = hue * l / (0.35 + 0.65*h);
    colored = mix(colored, vec3(l), 0.35*smoothstep(0.75, 1.6, l)); // weißheißer Kern
    return mix(c, colored, amount);
}
```

- Das Farbfeld wird mit derselben verwirbelten Koordinate `uv + offset` gelesen wie `field`, damit die Farbe den
  Zungen folgt. `behind` und `between` werden voll eingefärbt, `front` nur zu 50 %. Die blauen Fußzungen bleiben.
- **Raumlicht:** Die Konstanten in `base += vec3(0.37,0.145,0.036) * light` und `scatter * vec3(1.31,0.51,0.097)`
  werden mit `tintLight.a * 0.5` Richtung `tintLight.rgb` gemischt. Der Kamin reflektiert die Farbe dann dezent mit.
- **Flammen-Buchstaben:** `burning` nutzt in der Variante `max(firelight.r, max(firelight.g, firelight.b))` statt
  nur `.r`. Sonst würden Buchstaben in blauen oder grünen Flammen unsichtbar.
- **Farbige Partikel:** eigener kleiner Shader mit Farbattribut, eigener Draw-Call nach `drawSparks()`. Der
  bestehende Funken-Shader und sein Vertex-Format bleiben unverändert.

## 10. HTTP API

POST-Bodies sind form-encoded mit `X-Fireplace: 1`, wie alle Routen. Jede Route erfordert Pairing.

| Methode und Pfad | Parameter | Ergebnis |
| --- | --- | --- |
| `POST /api/chemicals` | `action=add&chemical=copper&scoops=1..5` | 200 `{"chemical":"copper","added":3,"load":4,"capacity":5}`. Was nicht passt, wird gekappt. 400 bei unbekannter Sorte oder Menge, 409 bei Feuer aus, kein Holz oder voller Glut |
| | `action=clear` | 204, auch wenn nichts drin ist |
| `GET /api/state`, `GET /api/messages` | — | zusätzlich `"chemicals":{"capacity":5,"load":2.4,"items":[{"name":"copper","scoops":1.6,"seconds":192}]}` |
| `GET`/`POST /button/chemicals-clear/<token>` | — | 204 |

- Die Route kommt in die bestehende Post-Regex
  `/api/(pin|login|…|add-log|chemicals)` und läuft im `api()`-Handler unter `lock`. Sie ist schnell und ohne I/O.
- `chemicals-clear` wird ans **Ende** von `controls[]` angehängt. `press()` bedient ihn vor `guard.unlock()`. Der Name
  passt in die Regex `[a-z-]{1,24}`. Bestehende Token-Dateien und URLs ändern sich nicht.
- `seconds` = `ceil(scoops · scoopSeconds · 10000 / (heat · speed))`, analog zu `woodRemaining`.

## 11. Der Clean-up-Befehl

| Auslöser | Weg |
| --- | --- |
| Remote-Button **Clean up** | `POST /api/chemicals action=clear` |
| Home Assistant / Hardware-Taster | `/button/chemicals-clear/<token>` → `button.fireplace_chemicals_clear` („Fireplace Clean Up Colors“, `mdi:broom`) |
| Tastatur | `C` → `Remote::clearChemicals()` |
| Automatisch | Holz komplett abgebrannt (D8) |

Wirkung: `Chemistry::clear()` setzt alle Mengen auf 0. Danach entsteht kein Farbstoff mehr, der vorhandene steigt aus
dem Bild, und nach ~2–3 s schaltet der Renderer auf das Standardprogramm zurück. Holz, Hitze, Pause, Nachrichten
und Musik bleiben unberührt. Da die Simulation nie verändert wurde, ist das Bild danach identisch mit einem Feuer,
das nie Chemikalien gesehen hat.

## 12. Was unverändert bleibt und wie das gesichert ist

| Bereich | Schutzmaßnahme | Nachweis |
| --- | --- | --- |
| Flammenbild ohne Chemie | Standard-Shader textgleich (`#ifdef`), Farb-Pass läuft nur bei Bedarf | Golden-PNGs byte-identisch (Abschnitt 13) |
| Strömung, Gas, Funken, Glutbrocken | Farbstoff ist passiv, eigener RNG, eigene Partikelliste, `Spark` unverändert | `test_fire`: `texture()` und `sparks()` mit und ohne Chemie identisch |
| Holz, Burn down, Sägemehl, Brenndauer | `Burn` wird nicht angefasst | bestehende `checkBurn`/`checkFlare`/`checkWood` unverändert grün |
| Pause / Feuer aus / Bildschirm aus | Chemie hält bei Pause und aus, läuft bei Bildschirm-Standby weiter, wie das Holz | `test_remote` |
| Nachrichten (Flames, Embers, Smoke) | Embers- und Smoke-Overlays unverändert, Flames nur in der Variante angepasst | manueller Check: Flames-Nachricht + Kupfer |
| Bestehende HTTP-Endpunkte, Home Assistant | nur additive Keys und Routen, bestehende Token unverändert | bestehende Assertions in `test_remote` bleiben unverändert |
| Remote-JSON | nur neues Feld `chemicals` | ältere Remotes ignorieren es |
| Musik, Crackle, yt-dlp, Bildschirm, Autostart, Pairing | nicht berührt | `make test` |
| Performance | kein Zusatzaufwand ohne Chemie | Pi 4: `--frames 600` unverändert ohne, ≥ 28 fps mit allen fünf aktiv |

## 13. Tests und Verifikation

### Phase 0: Golden-Referenzen vor der ersten Code-Änderung

```sh
make -j4 && mkdir -p build/golden
for spec in "1434x600 0" "1280x720 960" "3440x1440 0"; do
  set -- $spec
  build/release/fireplace --snapshot build/golden/before-$1.png --size $1 --max-width $2 --frames 120
done
```

Nach der Umsetzung werden dieselben Befehle mit `after-…` wiederholt, und `cmp` muss für alle drei Paare Gleichheit
melden. Ein Abweichen ist ein Blocker.

### Automatisiert (`make test`)

| Test | Prüft |
| --- | --- |
| `tests/test_fire.cpp` · `checkChemistry()` | Kapazität 5 über alle Sorten. Kappen beim Einwerfen. 5 Portionen = 600 s bei 100/100, kürzer bei mehr Hitze oder Tempo. Ausklingen in den letzten 30 s. `clear()`. Unbekannte Sorte |
| `tests/test_fire.cpp` · `checkPassiveDye()` | Zwei `Fire(42)`: eines mit allen fünf Sorten. Nach 600 Schritten sind `texture()` und `sparks()` byte-gleich. Das Farbfeld ist dort gefüllt, wo Gas ist. Nach `clear()` ist `tinted()` innerhalb von 300 Schritten `false`. Farbige Partikel ≤ 48 und 0 bei Sparks = 0 |
| `tests/test_remote.cpp` | 400 bei falscher Sorte oder Menge. 409 bei Feuer aus und bei voller Glut. Kappen und `added`. Pause wird aufgehoben. Wirkzeit hält bei Pause und aus. `chemicals` in `/api/state` und `/api/messages`. Clean-up per API, Tastatur-Methode und Endpunkt `chemicals-clear` (204, 400 mit Suffix). Bestehende Controls unverändert. Das Leeren beim Ausbrennen ist nicht automatisch getestet, weil der Test dafür über 30 s warten müsste |

### Manuell

- Erledigt am 2026-12-17: Golden-Vergleich byte-identisch für alle drei Größen, `make test` und `make sanitize`
  grün, Sichtprüfung jeder Sorte und einer Mischung als Snapshot, Remote auf Desktop und Handy (Headless-Screenshot
  gegen einen Mock-Server). **Offen:** Messung auf dem Pi 4 und Lesbarkeit einer Flames-Nachricht in farbigen Flammen.
- `make smoke` mit einem dritten Snapshot:
  `--snapshot $(OUT)/colors.png --size 1434x600 --frames 240 --chemical copper:2 --chemical strontium:2`.
  Damit kompilieren beide Shader-Varianten auf macOS (GL 3.2) und Linux (GLES 3.0).
- Sichtprüfung jeder Sorte einzeln und gemischt, bei Hitze 50 und 140 sowie Helligkeit 30 und 125.
- Flames-Nachricht in Kupfer- und Borsäure-Flammen lesbar.
- Pi 4: `--frames 600` ohne Chemie (Vergleich mit vorher) und mit allen fünf.
- Remote auf dem Handy: Layout des neuen Blocks, Deaktivierungs-Zustände, Sync zwischen zwei Geräten.

## 14. Umsetzung in Phasen

1. **Golden-Referenzen** erstellen (Abschnitt 13), noch ohne Code-Änderung.
2. **`chemistry.hpp`** und `checkChemistry()`.
3. **Fire:** Farbstoff-Feld, Partikel, `checkPassiveDye()`.
4. **Renderer und Shader:** Varianten, Unit 5, Partikel-Shader, `--chemical`, Smoke-Snapshot, Golden-Vergleich.
5. **Remote:** Route, Zustand, `chemicals-clear`, Tasten, Tests.
6. **Web-UI:** Block „Flame colors“, Endpunkt im Dialog, Home-Assistant-Paket.
7. **Feintuning** der Farben auf Mac und Pi, Performance-Messung.
8. **Doku:** `features.md` (neuer Abschnitt *Flame colors*, Spalte in der Pause/Aus-Tabelle, Tastatur-, Endpunkt-
   und HA-Tabelle, Sicherheitssatz D12), `README.md` (Feature-Liste), `development.md` (Rendering-Absatz).

Alles kommt als ein Change-Set mit einem Patch-Bump in `VERSION` gemäß `AGENTS.md`.

## 15. Später

- Einwerfen per HTTP-Endpunkt: `/button/chemical/<token>/copper-2`. Das Suffix passt in die bestehende Regex
  `(/[^/]{0,12})?`, `press()` müsste dafür die Suffix-Regel von `music-volume` verallgemeinern.
- Knistern beim Einwerfen von Kochsalz über `FireAudio`.
- Weitere Sorten (Lithium, Calcium) oder ein „Mystery mix“.
