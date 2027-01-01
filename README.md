# Easy Looper

Prosty looper na macOS (JUCE): 4 kanały A–D sterowane pedałem M-VAVE Chocolate. Działa jako samodzielna aplikacja i jako plugin VST3/AU, np. w FL Studio.

## Czego potrzebujesz

```bash
xcode-select --install   # narzędzia Apple
brew install cmake       # CMake 3.22+
```

Pierwsze `cmake -B build` pobiera JUCE i Signalsmith Stretch (MIT), więc wymaga internetu. Jeśli zgłosi inną ścieżkę w `CMakeCache.txt`, użyj innego folderu, np. `build2`.

## Samodzielna aplikacja

4 kanały A–D, metronom i MIDI prosto z pedału.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target EasyLooperApp MultiLooperTests -j 6
./build/MultiLooperTests
open "build/EasyLooperApp_artefacts/Release/Easy Looper.app"
```

- Klik na pusty kanał: nagrywanie. Drugi klik: granie. Kolejne: stop/start. Szybki dwuklik: wyczyszczenie.
- Stop i start wchodzą od następnego okrążenia najdłuższego grającego loopa, więc można przygotować kilka kanałów naraz. Ponowny klik przed końcem okrążenia odwołuje zmianę. Gdy nic nie gra, start jest natychmiastowy.
- **Zapisz loopy** tworzy w `Muzyka/Easy Looper` folder z datą, a w nim po jednym pliku WAV na kanał i `session.json`. Pliki ułożone od zera i zapętlone brzmią tak jak w looperze. Przycisk jest nieaktywny, dopóki od ostatniego zapisu nic się nie zmieniło. Po zmianie tempa `A.wav` jest w nowym tempie, a `A-original.wav` to pierwotne nagranie.
- **Otwórz…** wczytuje taki folder: przywraca kanały, tempo, metrum i tryb. Kanały, które grały przy zapisie, ruszają od razu.
- **Spacja** od razu zatrzymuje wszystkie loopy, a naciśnięta ponownie wznawia je razem od początku. Na czas tej pauzy gasną kreski taktu; po zatrzymaniu kanałów pedałem mrugają dalej, żeby nie zgubić tempa. Kanały zatrzymane wcześniej pedałem zostają zatrzymane; jeśli tak zatrzymano wszystkie, spacja rusza wszystkie. W trakcie nagrywania nie działa. W pluginie spacją steruje DAW.
- **Suwak pod kanałem** ustawia jego głośność od ciszy do +6 dB; podwójne kliknięcie wraca do 0 dB. Głośność zapisuje się w `session.json`, a pliki WAV zostają w oryginalnej głośności. Jeśli suma przesterowuje, ścisz „Głośność loopów”.
- Klawisz **M** włącza i wyłącza metronom (okno aplikacji musi być aktywne).
- **Do metronomu**: pierwszy klik daje takt odliczania; start i koniec nagrania są wyrównane do taktu.
- **Free**: pierwszy loop wyznacza długość, następne są jej wielokrotnością.
- **Tempo można zmienić także po nagraniu**: przesuń suwak, a po jego puszczeniu wszystkie loopy przeliczą się razem i zostaną równo. Wysokość dźwięku się nie zmienia, chyba że włączysz **Tempo jak taśma** (wolniej = niżej). Każda zmiana jest liczona od oryginalnego nagrania, więc powrót do pierwotnego tempa jest bezstratny. Do ok. 10% różnicy zwykle prawie nie słychać, przy dwukrotnej zmianie słychać wyraźnie. Nie działa w trakcie nagrywania ani w trybie Free.
- Metrum i tryb można zmienić, gdy wszystkie kanały są puste.
- Loop ma maksymalnie 60 s. Niezapisane loopy znikają po zamknięciu aplikacji; ustawienia zostają. Zmiana urządzenia audio zachowuje gotowe loopy.
- Pedał: domyślnie CC 1 o wartościach 1–4 oraz CC 20–23 (tryb "Manufacturer Control"). Przycisk "MIDI: …" pod kanałem uczy innego komunikatu.
- "Pomiń puszczenie": dla pedału, który wysyła ten sam komunikat przy naciśnięciu i puszczeniu.
- **Wejście stereo**: włącz dla źródeł stereo. Wyłączone sumuje oba wejścia, więc gitara z jednego wejścia gra w obu uszach.

Pedał po Bluetooth: Konfiguracja MIDI audio → Okno → Pokaż studio MIDI → Bluetooth → połącz `FootCtrl`.

## Plugin w FL Studio

Zamknij FL Studio (Cmd+Q) i w folderze repo uruchom, także po każdej aktualizacji:

```bash
git pull
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target EasyLooper_AU EasyLooper_VST3 -j 6
./scripts/install-macos.sh

codesign --force --deep --sign - ~/Library/Audio/Plug-Ins/Components/Easy\ Looper.component
codesign --force --deep --sign - ~/Library/Audio/Plug-Ins/VST3/Easy\ Looper.vst3
killall -9 AudioComponentRegistrar

strings -a ~/Library/Audio/Plug-Ins/Components/Easy\ Looper.component/Contents/MacOS/Easy\ Looper | grep '^v0\.'
git log --oneline -1
```

`codesign` podpisuje pluginy od nowa, a `killall` odświeża systemową listę pluginów AU (komunikat "No matching processes" jest w porządku). Dwie ostatnie komendy pokazują wersję zainstalowaną i wersję w repo: commit w obu powinien być ten sam. Jeśli `strings` nic nie wypisze, zainstalowana jest stara wersja.

1. **Options → Manage plugins**: włącz ponowne sprawdzanie pluginów z błędami i kliknij **Find installed plugins**. Easy Looper jest wśród efektów jako AU i VST3; wystarczy, że jeden z nich ma status OK. Jeśli plugin był już w mikserze, usuń go i dodaj ponownie.
2. Na ścieżce miksera z instrumentem wstaw najpierw efekty, a **Easy Looper jako ostatni**.
3. Ustaw brzmienie, kliknij A i nagraj. Zmień brzmienie, kliknij B i tak dalej. Nagrane loopy zachowują swoje brzmienie.

- Tempo i metrum pochodzą z projektu. Gdy projekt gra, nagrywanie rusza od taktu projektu; gdy stoi, looper daje własny takt odliczania.
- Stop w DAW zatrzymuje loopy, a play wznawia je od początku okrążenia. Zatrzymane pedałem pozostają zatrzymane.
- Loopy zapisują się w projekcie. Po zmianie tempa projektu zachowują tempo, w którym je nagrano.
- Jeśli na dole okna pluginu widać `MIDI: FootCtrl…`, pedał działa bezpośrednio i w FL nic nie ustawiasz (możesz go tam wyłączyć, żeby nie sterował czymś innym).
- Jeśli widać `MIDI: z portu DAW`, przekaż pedał przez FL: w **Options → MIDI settings** włącz `FootCtrl` (Enable) i nadaj mu wolny **Port**, np. 10. Potem w oknie pluginu kliknij zębatkę i w sekcji MIDI ustaw **Input port** na ten sam numer. Po naciśnięciu pedału powinien się zmienić „ostatni komunikat”.
- Nie używaj jednocześnie aplikacji i pluginu ani dwóch kopii pluginu: zareagują wszystkie.
- Jeśli kolejne warstwy są spóźnione, zwiększ **Korektę latencji**. DAW nie podaje pluginom pełnego opóźnienia karty.
- Jeśli loopy milkną przy ciszy na wejściu, wyłącz dla pluginu „Smart disable”.
