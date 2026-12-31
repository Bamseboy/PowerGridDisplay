# PowerGridDisplay

Elprisdisplay för Waveshare ESP32-C6-Touch-LCD-1.47. Svep i sidled mellan sidorna.

![Skärmarna, ritade i simulatorn med påhittade värden](docs/skarmar.png)

1. **Elpris nu**: spotpris per kvart, nästa 12 timmar och de billigaste 2 timmarna i följd
2. **Sol och batteri**: solel, laddnivå, husets förbrukning och köpt eller såld el (Sigenergy)
3. **Idag och imorgon**: timpriser med min, medel och max. Morgondagen kommer tidigast kl. 13
4. **Inställningar**: elområde SE1–SE4, moms och ljusstyrka

Efter en minut utan beröring går displayen tillbaka till sida 1.

## Installera

Inget behöver kompileras.

1. Ladda ner [release/PowerGridDisplay.bin](release/PowerGridDisplay.bin).
2. Koppla displayen till datorn med en USB-C-kabel som klarar data.
3. Öppna <https://espressif.github.io/esptool-js/> i Chrome eller Edge, anslut och välj porten som dyker upp.
4. Välj filen, skriv adressen `0x0` och starta programmeringen. Tryck på reset-knappen när det är klart.
   Hittas ingen port: håll in BOOT, tryck på RESET, släpp BOOT och försök igen.
5. Displayen visar en QR-kod. Skanna den med mobilen för att ansluta till displayens eget wifi och öppna `http://192.168.4.1`.
6. Fyll i ditt wifi (2,4 GHz) och spara.

Senare ändringar görs på `http://elpris.local` från samma nätverk. När ny firmware läggs in på adress `0x0` raderas inställningarna.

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
- Register: Sigenergy Modbus Protocol V2.10, via [Sigenergy-Local-Modbus](https://github.com/TypQxQ/Sigenergy-Local-Modbus)
- Typsnitt: Montserrat, [SIL OFL 1.1](fonts-licens/Montserrat-OFL.txt)
