# Polymer (VST3)

Generatywny sampler: wrzucasz sampla, wtyczka sama robi z niego chmurę wariacji.

## Jak używać
1. Przeciągnij plik (wav, aif, flac, mp3, ogg; do 8 s) w dowolne miejsce okna albo kliknij pole „Drag & drop sample". Kolba się napełnia, a sampel od razu gra jako odsłuch.
2. Ustaw **Chaos** (jak daleko wariacje mogą odejść od oryginału) i kliknij **Transmute**. Z kolby unosi się chmura 6 bąbli, każdy to inna wersja dźwięku.
3. **Kliknij bąbel**: słyszysz go i staje się dźwiękiem, który grają klawisze MIDI. Nic się nie generuje samo; kolejne wariacje powstają dopiero po ponownym Transmute (mutuje zaznaczony bąbel).
4. **Grab sample**: przeciągnij to pole do FL (Channel rack, Playlist, inny sampler) albo do folderu. Dostajesz zaznaczony dźwięk jako 24-bitowy .wav. Pliki lądują w Dokumentach, w folderze „Polymer exports", z datą w nazwie. Polymer ich nigdy nie nadpisuje ani nie kasuje.
4. Kliknięcie kolby wraca do oryginału. Transmute zawsze mutuje aktualnie zaznaczony dźwięk.
5. W FL Studio nuta **C5** (MIDI 60) gra dźwięk w oryginalnej wysokości.

Opcja „Note-off cut": gdy włączona, puszczenie klawisza ucina dźwięk. Domyślnie wyłączona, więc sampel gra do końca.

Chmura ma limit 36 bąbli, najstarsze „liście" rozpuszczają się same. Projekt FL zapisuje sampla i drzewo wariacji (nie same audio), po otwarciu projektu chmura odtwarza się sama w tle.

## Budowanie
Folder `Polymer` + plik `.github/workflows/build.yml` w repozytorium, zakładka Actions, pobierz artefakt `Polymer-VST3-Windows`.

## Zmiany (wersja 4)
- Nowy wygląd wg konceptu: czarne tło, neonowa zieleń (chmura, mikstura, ramka), wariacje w odcieniach czerwieni/bordo.
- **Reset** (mały przycisk na prawo od „chaos”): usuwa wszystkie wariacje, sampel zostaje; chmura „ulatnia się”, mikstura wraca do zieleni.
- Mikstura jest zielona, po „Transmute” robi się czerwona. Animacja wlewania sampla jest oszczędniejsza.
- Wariacje wariacji wyrastają z bąbelka-rodzica (nie z fiolki). Ich kolor jest bliski kolorowi rodzica (±0.08 w skali kolorów), a pierwsze pokolenie jest bardziej zróżnicowane.
- **Folder eksportu**: „grab sample” zapisuje .wav do wybranego folderu. Prawy klik na „grab sample” → „Choose export folder…” (np. folder projektu FL Studio). Folder jest zapamiętany w projekcie i jako domyślny dla nowych. Domyślnie: Dokumenty/Polymer exports.
  Uwaga: standard VST3 nie udostępnia wtyczce ścieżki projektu hosta, więc nie da się tego zrobić automatycznie – trzeba wskazać folder raz na projekt.
- Uwaga: kolory wariacji liczą się inaczej niż wcześniej, więc w starych projektach bąbelki mogą mieć inne kolory (dźwięk ten sam).

## Zmiany (wersja 5)
- **Wariacje zostają w tonacji sampla.** Usunięte: zmiana wysokości (varispeed) i rozciąganie/ściskanie widma. Resonator (comb) stroi się teraz do wykrytej wysokości sampla (jego oktawy); dźwięki bez wyraźnej wysokości (perkusja, szum) go nie dostają. Rozciąganie czasu działa w trybie WSOLA (ziarna w fazie), więc nie zmienia tonu. Wciąż zmieniają się: barwa, rytm, długość, obwiednia, pogłos, filtr, zniekształcenia, układ fragmentów, tremolo/auto-pan.
- Test `tests/key_test.cpp`: dla dźwięków tonalnych najsilniejszy prążek wariacji pozostaje wysokością sampla (lub jej oktawą/harmoniczną) w ok. 96% wariacji; stary silnik: ok. 46%.
- Wygląd: fala rozchodząca się od zagranej bąbelki, ramka „oddycha” z głośnością, lekkie pyłki w tle, połysk na bąbelkach i szkle, po najechaniu na bąbelkę pokazuje jej długość.

## Zmiany (wersja 6): jak prostszy Synplant 2 (w v7 "Genopatch" nazywa się ALEMBIC)
Polymer jest teraz **syntezatorem, który uczy się brzmienia z sampla**, a nie przerabiaczem sampla.

1. Przeciągnij sampla do pola **SAMPLE** (albo kliknij je). Sampel staje się nasionem w kolbie na środku. Kliknięcie kolby gra oryginał.
2. **GENOPATCH**: wtyczka analizuje sampla (widmo w czasie, obwiednię, szumność, wysokość) i przez ok. 15 s hoduje 6 gałęzi.
   Każda gałąź to ustawienie syntezatora szukane osobno (algorytm ewolucyjny), które ma brzmieć jak sampel. Gałąź rośnie, gdy dopasowanie się poprawia;
   po najechaniu widać % dopasowania. Na koniec zaznacza się najlepsza.
3. **Kliknij liść**: słyszysz go i grasz nim klawiszami MIDI, chromatycznie (C5 = wysokość sampla), z prawdziwą obwiednią (trzymasz klawisz, dźwięk trwa).
4. **Przeciągnij od liścia (albo od kolby)**, żeby wyhodować nową gałąź, jak w Synplancie: **kierunek** wybiera rodzaj zmiany (bliskie kierunki = podobne dźwięki),
   **długość** = jak bardzo nowy dźwięk odejdzie od rodzica. Kropkowane kółko pokazuje zasięg.
5. **MUTATE** wyrasta 6 gałęzi z zaznaczonego liścia; **MUTATION** ustawia, jak daleko.
6. **DNA** na dole: 6 alchemicznych żywiołów zaznaczonego liścia, zmieniasz je przeciągając w górę/w dół:
   FIRE (przester, FM, jasność), WATER (rezonans, filtr), AIR (szum, oddech, szerokość), EARTH (sub, dół), SALT (krótki/perkusyjny), MERCURY (ruch, LFO, rozstrojenie).
7. **GRAB SAMPLE**: przeciągnij do FL; dostajesz zaznaczony dźwięk jako .wav (24 bit; liść jest renderowany na nucie C5). Prawy klik = folder eksportu.
   **RESET** usuwa gałęzie (sampel zostaje), **NOTE CUT** dotyczy grania samego sampla, **VOLUME** = głośność wyjścia.

Syntezator: 2 oscylatory (sinus > trójkąt > piła > kwadrat) z FM, sub, filtrowany szum, filtr LP/BP/HP z obwiednią, ADSR, obwiednia wysokości, LFO, przester, szerokość stereo.
Okno skalowalne 75-200 % (rożek w prawym dolnym rogu).

Uwaga: stare projekty Polymera otwierają się z samplem, ale bez dawnej chmury wariacji (to był inny silnik). Trzeba wyhodować roślinę na nowo.
Parametr "Chaos" nazywa się teraz "Mutation" (to samo ID, automatyka zostaje).

Testy: `cmake -DPOLYMER_BUILD_TESTS=ON`, potem `proc_test sample.wav`, `rt_test sample.wav`, `render_editor sample.wav folder`, `alembic_test`.

## Zmiany (wersja 7): ALEMBIC
- **ALEMBIC** (dawniej Genopatch) szuka mądrzej: algorytm CMA-ES uczy się, które ustawienia trzeba ruszać razem. Przy tej samej liczbie prób
  dopasowania w testach: szarpana struna 39% -> 54%, stopa 85% -> 88%, werbel 66% -> 76%, pad 54% -> 60%.
- Liczy na kilku rdzeniach naraz (6 hodowli równolegle) i ma stały czas, ok. 12 s: szybszy komputer = więcej prób = lepsze dopasowanie.
- Lepsze porównanie z samplem: atak liczy się podwójnie, osobno porównywane jest, czy dźwięk jest tonalny czy szumowy i jak zmienia się jego jasność; analizowane jest do 2,5 s sampla.
- Syntezator ma nową **strunę/rezonator** (plucki, struny, dzwony) i drugi filtr (górnoprzepustowy).
- **Podgląd na żywo**: gdy ciągniesz nową gałąź, słyszysz, jak dźwięk się zmienia; gałąź powstaje po puszczeniu myszy.
- **Prawy klik na liść**: Play, Distill more from here (Alembic szuka dalej od tego liścia, 6 nowych gałęzi z niego), Grow 6 branches,
  Keep only this branch, Delete this branch. Prawy klik na kolbę: zagraj sampla / Alembic.
- Pasek DNA jest schowany (przycisk **DNA** po lewej go wysuwa), roślina ma więcej miejsca.
- Projekty z v6 otwierają się ze wszystkimi gałęziami (nowe geny są wtedy wyłączone).

## Zmiany (wersja 8): wygląd "Orbita"
- Minimalistyczny wygląd jak przyrząd: prawie czarne tło, roślina z cienkich białych linii na orbitach z podziałką, liście jako kwadraty,
  zaznaczony liść na limonkowo. Wszystkie kontrolki to słowa w pasku na dole (ALEMBIC, MUTATE, MUTATION, VOLUME, NOTE CUT, RESET, DNA, SCALE, GRAB SAMPLE).
  MUTATION i VOLUME zmieniasz przeciągając w lewo/prawo (Shift = dokładnie, dwuklik = domyślne). Sampel: przeciągnij w dowolne miejsce okna albo kliknij nazwę pliku u góry.
- Czcionka **Inter** (w stylu Apple, licencja SIL OFL w Resources/fonts) jest wbudowana, więc wtyczka wygląda tak samo na Windows i macOS.
- **SCALE**: wybór rozmiaru okna 75 / 100 / 125 / 150 / 175 / 200 %; rozmiar zapisuje się w projekcie (rożek do przeciągania też działa).
- DNA otwiera się jako cienki panel nad paskiem.

## Zmiany (wersja 9): bogatszy syntezator, miara barwy, sieć neuronowa
- **Syntezator**: trzeci oscylator (własny interwał), filtr formantowy (samogłoski U-O-A-E-I) i osobna obwiednia szumu.
- **Miara barwy (MFCC)**: Alembic porównuje też barwę tak, jak grupuje ją ucho, a nie tylko widmo.
- **Sieć neuronowa (próbna)**: mała sieć wytrenowana na 80 000 losowych brzmieniach syntezatora Polymera patrzy na sampla
  i proponuje ustawienia; trzy z sześciu hodowli Alembica startują od jej propozycji, trzy od zera (żeby wyniki się różniły).
  Wynik (ta sama liczba prób, 2 pomiary): dopasowanie średnio o 7-9 % bliższe niż w v8 (stopa, werbel, struna najwięcej;
  pad raz lepiej, raz gorzej). Sama propozycja sieci, bez dalszego szukania, jest jeszcze słaba: to dopiero próbny trening.
  Większy zbiór (setki tysięcy przykładów) i większa sieć powinny dać więcej.
- Uczciwie: sam bogatszy syntezator i miara MFCC, bez sieci, dały w testach wynik na remis (więcej ustawień = trudniej szukać
  w tym samym czasie); dopiero z siecią całość jest lepsza od v8.
- Procent dopasowania liczy się teraz z barwą, więc liczby nie są wprost porównywalne z v8.
- Projekty z v6-v8 otwierają się normalnie (nowe geny są wtedy wyłączone).
- Folder tools/: generator danych (nn_dataset.cpp) i skrypt treningu (train_alembic_net.py) do przyszłego, większego treningu.

## Zmiany (wersja 10): GLIDE, BEND, poprawka mutacji bez Alembica
- **GLIDE** (pasek na dole): kliknięcie włącza/wyłącza, przeciągnięcie w lewo/prawo ustawia czas (5-1000 ms, dwuklik = 80 ms).
  Gdy włączony, Polymer gra jedną nutą naraz; nuty zachodzące na siebie w piano rollu nie atakują od nowa, tylko płynnie
  zjeżdżają/wjeżdżają na nową wysokość w ustawionym czasie (jak slide 808). Po puszczeniu górnej nuty dźwięk wraca do wciąż trzymanej.
  Działa na liściach i na samym samplu (nasieniu).
  Uwaga: natywnych "slide notes" z FL nie da się podłączyć do żadnej zewnętrznej wtyczki VST (FL ich nie wysyła), glide to zamiennik.
- **BEND** (kliknij): zakres pitch bendu +-2 / 7 / 12 / 24 półtony; przy 12 lub 24 można rysować w FL automatykę zjazdów o oktawę i więcej.
- **SCALE** przeniesione na górny pasek.
- **Poprawka**: MUTATE i gałęzie ciągnięte od nasiona przed wciśnięciem ALEMBIC startowały od zwykłej piły (dlatego w drugiej kopii
  wtyczki brzmiały jak warianty saw wave). Teraz po wczytaniu sampla Polymer w tle (ok. 1-2 s) przygotowuje przybliżone brzmienie sampla
  (sieć + krótkie dopracowanie) i od niego startują takie gałęzie. Dopasowanie takich mutacji w testach: 808 19% -> 71%, werbel 4% -> 39%.
  Kilka kopii Polymera w jednym projekcie działa niezależnie (sprawdzone: dwie kopie liczą Alembic jednocześnie, obie ok. 70-75%).
- Test 808 (tests/test_808.cpp): czysta / ciepła / przesterowana 808 na G1: Alembic 88-95 %, wysokość w granicach 25 centów,
  sub i "ostrość" jak w samplu, bez trzasków; mutacje: na nucie lub oktawie 16-20 z 20, wszystkie bez trzasków i bez ostrych wysokich.

## Zmiany (wersja 11): jeden guzik MUTATE, wygląd "rysunek botaniczny"
- Usunięte: ALEMBIC (osobny guzik), NOTE CUT, GLIDE, BEND. Sampel zawsze gra do końca; pitch bend działa w zakresie +-2 półtony.
- **MUTATE** na pustej roślinie (po wczytaniu sampla i po RESET): przez ok. 12-15 s rośnie ok. 20 dźwięków:
  6 podobnych do sampla (wyrastają z nasiona jeden po drugim) i 14 ich wariantów (wyrastają z nich chwilę później).
  Każdy dźwięk pojawia się dopiero, gdy jest gotowy, i od razu można go kliknąć i grać; potem już się nie zmienia.
  MUTATION % ustawia, jak daleko od sampla odchodzą warianty.
- **MUTATE** na wyrośniętej roślinie: 4-6 nowych dźwięków z zaznaczonego.
- Wygląd: kremowy papier, ciemnozielone nieregularne gałęzie z kolcami, rosnące w nierównym tempie; dźwięki to kółka
  (zaznaczony czerwony), wokół nasiona czerwony pierścień postępu; małe słowa na dolnym pasku (pole klikania = sam napis).
- Prawy klik na dźwięku: Play, Mutate from here, Keep only this branch, Delete this branch.

## Instalacja (od wersji 11)
Po każdej zmianie w repozytorium GitHub sam buduje instalatory i wrzuca je na stronę **Releases** jako "Polymer (latest)":
- Windows: `Polymer-Setup-Windows.exe`: wtyczka trafia do `C:\Program Files\Common Files\VST3`; odinstalowanie przez
  Ustawienia > Aplikacje ("Polymer (VST3)").
- macOS: `Polymer-Setup-macOS.pkg` (VST3 i AU do `/Library/Audio/Plug-Ins`); przy pierwszym otwarciu: prawy klik > Otwórz.
Potem w FL Studio: Options > Manage plugins > Find plugins.

## Zmiany (wersja 12)
- **Czystszy dźwięk**: nowe brzmienia liczą się z 2x nadpróbkowaniem, a fale piły i prostokąta są wygładzane także przy FM, więc w górze jest mniej fałszywych, "cyfrowych" tonów. Kosztuje to ok. 2x więcej CPU na głos niż w v11.
- Brzmienie nie zależy już od częstotliwości próbkowania projektu (szum, najniższy bas, strojenie struny).
- **Stare projekty grają jak dawniej**: dźwięki zapisane w v11 i wcześniej zostają na starym silniku.
- Pedał sustain (CC 64), płynna zmiana głośności, kradzież głosu bez trzasku.
- **MUTATE szybszy**: wyszukiwanie korzysta z 3/4 rdzeni, z niskim priorytetem, żeby nie przeszkadzać w graniu.
- Eksport .wav brzmi dokładnie tak, jak klawisze.
