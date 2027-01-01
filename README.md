# PowerGridDisplay

Elprisdisplay för Waveshare ESP32-C6-Touch-LCD-1.47. Svep i sidled mellan sidorna.

![Skärmarna, ritade i simulatorn med påhittade värden](docs/skarmar.png)

1. **Elpris nu**: spotpris per kvart, nästa 12 timmar och de två billigaste timmarna i följd idag kl. 08–24 (efter kl. 22 visas morgondagens)
2. **Elbilen**: laddarens läge, nattens valda timmar och en knapp för att starta eller stoppa
3. **Sol och batteri**: solel, laddnivå, husets förbrukning och köpt eller såld el (Sigenergy)
4. **Idag och imorgon**: timpriser med min, medel och max. Morgondagen kommer tidigast kl. 13
5. **Inställningar**: elområde SE1–SE4, moms, ljusstyrka och uppdatering

Efter en minut utan beröring går displayen tillbaka till sida 1.

Samma sidor visas på `http://elpris.local`, med samma värden som på displayen. Knapparna fungerar också där, så alla på hemmanätet kan till exempel starta och stoppa billaddningen. Koden för uppladdning visas inte på webbsidan.

![Sidorna på elpris.local, med påhittade värden](docs/webbsida.png)

## Installera

Inget behöver kompileras.

1. Ladda ner [release/PowerGridDisplay.bin](release/PowerGridDisplay.bin).
2. Koppla displayen till datorn med en USB-C-kabel som klarar data.
3. Öppna <https://espressif.github.io/esptool-js/> i Chrome eller Edge, anslut och välj porten som dyker upp.
4. Välj filen, skriv adressen `0x0` och starta programmeringen. Tryck på reset-knappen när det är klart.
   Hittas ingen port: håll in BOOT, tryck på RESET, släpp BOOT och försök igen.
5. Displayen visar en QR-kod. Skanna den med mobilen för att ansluta till displayens eget wifi och öppna `http://192.168.4.1`.
6. Fyll i ditt wifi (2,4 GHz) och spara.

Senare ändringar görs på `http://elpris.local` från samma nätverk.

Läggs USB-filen in på adress `0x0` raderas sparade inställningar. För att behålla dem, lägg i stället in programfilen med [esptool](https://github.com/espressif/esptool):

```
esptool --chip esp32c6 erase-region 0xe000 0x2000
esptool --chip esp32c6 write-flash 0x10000 release/firmware-v….bin
```

Första raden behövs eftersom displayen efter en uppdatering via wifi kan köra från minnets andra programplats.

## Uppdatering via wifi

Från version 2 letar displayen själv efter nya versioner i `release/` på `main`, var sjätte timme. Nya versioner installeras mellan kl. 03 och 05. Det går att stänga av på inställningssidan. Knappen på displayens sida 5 söker eller installerar direkt.

- Filen hämtas över HTTPS och används bara om kontrollsumman (SHA-256) stämmer.
- Startar en ny version om innan den har nått repot, till exempel för att den kraschar, går displayen tillbaka till den förra.
- Wifi och övriga inställningar behålls.

## Testa egna byggen

På `http://elpris.local` kan du ladda upp en programfil direkt, utan att gå via GitHub. Koden står längst ner på displayens sida 5, och webbläsaren minns den. Från en terminal:

```
curl -H "X-Kod: 12345678" -F "fil=@PowerGridDisplay.ino.bin" http://elpris.local/upload
```

En version som ligger i `release/` på en gren i repot (`main` eller `claude/…`) kan displayen hämta själv, utan kod:

```
curl -X POST -H "X-Elpris: 1" "http://elpris.local/install?gren=claude/min-gren"
```

Alla på hemmanätet kan skicka det anropet, men bara för att lägga in något som redan finns i repot. Nyss pushade filer kan dröja några minuter hos GitHub.

Använd programfilen (`PowerGridDisplay.ino.bin` eller `release/firmware-v….bin`), inte USB-filen `PowerGridDisplay.bin`. Har bygget lägre `FW_VERSION` än den publicerade versionen ersätts det på natten, om automatisk uppdatering är på. Ett uppladdat bygge behöver nå GitHub en gång innan det startas om, annars går displayen tillbaka till det förra.

Den som kan pusha till repot bestämmer alltså vad som körs på displayen.

För att publicera en ny version: höj `FW_VERSION` i `version.h`, kör `tools/publicera.sh` och pusha till `main`.

## Ladda elbilen på nattens billigaste timmar

Displayen styr en Shelly som slår på och av laddaren. Den laddar de 5 billigaste hela timmarna mellan kl. 19 och 06, och de behöver inte ligga i följd. Övrig tid är Shellyn av.

1. Ge Shellyn en fast IP-adress i routern och stäng av dess eget schema.
2. Skriv in adressen på `http://elpris.local`. Där går det också att stänga av automatiken, så att bara knappen styr.

- **Knappen**: en manuell start gäller tills nästa laddpass tar slut, eller till kl. 06 om inget pass är kvar. Ett manuellt stopp gäller resten av passet.
- **Shelly-appen**: en start därifrån räknas som en manuell start. Ett stopp under ett pass ångras av displayen, så använd knappen till det.
- **Effekten** visas under PÅ/AV om Shellyn är en EM. Laddaren ska sitta på den första mätkanalen.
- **Planen** görs när morgondagens priser har kommit, och sparas så att den klarar en omstart. Saknas priserna laddar den kl. 01–06.
- **Om displayen slutar fungera** stänger Shellyn av själv en minut efter passets slut, med sin inbyggda timer. Den startar däremot inte nästa pass. Timern är högst 4 timmar och förnyas under tiden, så ett längre pass kan ta slut i förtid.
- Shellyn får inte kräva lösenord, och det är alltid kanal 0 som styrs.

## Koppla till Sigenergy

Displayen läser växelriktaren lokalt med Modbus TCP på port 502, var femte sekund. Den innehåller bara läskommandot (0x04) och kan inte styra något.

1. Be installatören slå på Modbus TCP för anläggningen.
2. Ge växelriktaren en fast IP-adress i routern.
3. Skriv in adressen på inställningssidan.

Husets förbrukning räknas ut som sol + nät − batteriladdning.

## Bygga själv

```
arduino-cli compile -m c6 firmware/PowerGridDisplay
```

I Arduino IDE: esp32-paketet 3.3.13, biblioteket lvgl 8.4.0, kortet *ESP32C6 Dev Module*, *USB CDC On Boot: Enabled*, *Flash Size: 8MB* och *Partition Scheme: 8M with spiffs*.

`test/run.sh` testar logiken på en dator och ritar alla skärmar till `test/build/all.png`.

## Källor

- Priser: [elprisetjustnu.se](https://www.elprisetjustnu.se/elpris-api), exklusive moms, avgifter och skatt
- Skärmens stift och startsekvens: [Waveshare](https://docs.waveshare.com/ESP32-C6-Touch-LCD-1.47)
- Shelly: [/relay/0](https://shelly-api-docs.shelly.cloud/gen2/ComponentsAndServices/Switch/), som finns i alla generationer
- Register: Sigenergy Modbus Protocol V2.10, via [Sigenergy-Local-Modbus](https://github.com/TypQxQ/Sigenergy-Local-Modbus)
- Typsnitt: Montserrat, [SIL OFL 1.1](fonts-licens/Montserrat-OFL.txt)
