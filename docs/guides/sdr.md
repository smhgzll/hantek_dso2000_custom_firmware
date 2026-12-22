# SDR, step by step

[← Back to the README](../../README.md) · [Warnings](../../README.md#-warnings-and-risks-read-this-first) · unofficial, AI-generated firmware

Since 0.15.0. FM radio was tried on a real DSO2D15, the other modes in the emulator with made-up stations. Gapless has run on both.

**You need** one or two metres of wire, and for the sound the scope's [web page](../../README.md#first-installation) (WiFi or Ethernet). Without a network you can still see the stations, read their names and save the sound to a USB stick.

> Never connect an antenna outside during a thunderstorm, and never a transmitter. What you may listen to depends on your country: broadcasts and radio amateurs are for everybody, ships, planes and the police often are not.

## 1. Connect the wire

1. Put the bare end of the wire into the middle contact of the **CH1** socket, or clip a probe to it. For FM radio 75 cm is enough.
2. With a probe: set its switch to **1X**, press **CH1** and set **Probe** to `1X` as well.
3. Hang the wire near a window, away from the PC, LED lamps and power supplies.

## 2. Open the receiver

1. Press **Utility**, then the button next to **Apps**. Press the page button under the menu, until the top shows page 2, then press the button next to **SDR**.
2. `Starting…` appears, then the receiver's screen. At the top right it says **INPUT** (it sets V/div and looks at everything there is), **SCAN** (it looks for stations) and then **LISTENING**.
3. It starts with **FM Radio** and goes to the strongest station. If you were in another band last time, press **F1** (**Band**) until **FM Radio** is marked.
4. The green line at the bottom shows how far the next piece has been read. After the first one you see the sound at the bottom right and the station's strength at the top.
5. Wait for a few pieces: the station's name appears at the top right and its text under the frequency. `…` stands for a part that has not come yet.

## 3. Hear it

1. On your PC or phone, open the scope's web page and click **SDR** at the top.
2. Click **Play**. The scope's screen shows **WEB** at the top. Each piece plays when it is there, then it is quiet until the next one.
3. **Fill the gaps** repeats the last piece until the next one comes. **Volume** is beside it.
4. **.wav** saves everything that was played since Play as one file.

You can also open the receiver from here, with **Open the SDR on the scope**.

### Without a PC: headphones at GEN OUT

Only on models with a signal generator (DSO2D10, DSO2D15). You need headphones or an amplifier, and a way from the BNC socket to their plug (a BNC to RCA adapter, or the BNC cable with two clips).

1. Turn the volume of the headphones or the amplifier down. Take the generator's cable off your circuits.
2. Connect the middle of the **GEN OUT** socket to the tip of the plug (for both ears: to the tip and the middle ring), and the outside of the socket to the long sleeve of the plug. A loudspeaker needs an amplifier in between.
3. Press the page button under the menu until the top shows page 2, then **F2** (**Gen Sound**) until `0.2 Vpp` is marked for headphones, or `0.5 Vpp` for an amplifier. The list closes by itself.
4. **GEN OUT** appears at the top right, and after about half a second the generator plays. Turn the volume up slowly.
5. For sound without breaks go on with [Gapless](#5-sound-without-gaps); otherwise each piece plays once and it is quiet until the next.
6. **Gen Sound** → `Off`, or closing the receiver, gives the generator its own settings back.

`Gen Sound: this scope has no signal generator` stands there on the other models. `Gen Sound: the generator did not start …`: choose `Off`, then the voltage again; if it stays so, restart the scope. ([More](../SDR.md#sound-at-gen-out))

## 4. Go to another station

| On the scope | On the web page | What happens |
|---|---|---|
| **Auto** | **Strongest** | to the strongest station of the band |
| **trigger level** knob | **Next**, **Previous**, or click a station under the spectrum | to the next station of the list |
| **V0** knob | click into the spectrum | one step up or down; to that place |
| **horizontal position** knob | type a frequency into the large number, then Enter | a tenth of a step; exactly there |
| **time base** knob | the mouse wheel over the spectrum | shows more or less of the band |
| **F1** Band, **F2** Part, **F3** Mode | the lists at the right | another band, another kind of station |
| **Run/Stop** | **Listen** | the sound off: the spectrum and the waterfall run live |

Bands to try: **Medium Wave** after dark with as much wire as you have, **Shortwave** part `49 m` in the evening and `25 m` or `19 m` by day, **Air Band** near an airport, with **Squelch** (page 2) at `6 dB`.

## 5. Sound without gaps

1. Press **F1** (**Band**) until, for example, **FM Radio** or **Medium Wave** is marked, then **Auto** for the strongest station.
2. Press the page button under the menu twice: the top shows page 3. Press **F1** (**Pieces**) until **Gapless** is marked, then leave the buttons alone: the list closes by itself.
3. The spectrum is drawn once more, and after about two seconds `gapless` stands above the sound at the bottom right. On FM radio it can take up to ten seconds longer: the receiver listens first, tries up to four rates and keeps the cleanest. There the place at the bottom right has no picture of the sound but says how it goes, for example `48 % received, the web page fills in the rest` and `no gaps so far`.
4. On the web page click **Play**. (After an update of dsomod load the page again first, with **F5**.) The first sound comes after 1.5 seconds, then it goes on without a break. You can also choose **Pieces → Gapless** there.
5. The upper spectrum stands still meanwhile; that is right. To go back, choose **Auto** in **Pieces**.

If the line at the bottom says `In pieces: this station needs a tuned antenna for Gapless`, other FM stations cover this one, and the sound goes on in pieces. Move the wire, or try a stronger station: with a plain wire 22 stations of a full band worked and eight did not. For the others: [FM radio without gaps](#fm-radio-without-gaps).

If it **ticks** or hisses, the station is too weak for the place of the wire: move the wire, or stand elsewhere. Look at **SNR**: from 10 dB on there are no ticks. If high tones and an "s" sound **rough** although it does not tick, that comes from the part of the sound that is not received ([why](../SDR.md#fm-radio-with-parts-left-out)); a stronger signal lets the receiver take more of it.

`gapless, 2 gaps` means that something was lost twice, each time about a hundredth of a second. If a second station or a whistle can be heard that is not there with **Clean**, choose **Clean** again: that place on the band cannot be had without gaps ([why](../SDR.md#which-rate)).

### FM radio without gaps

With a plain wire the stations of a full band cover each other. The receiver goes to a higher rate then, where they do not, but the scope's wire cannot carry all of that: between a third and three quarters of the sound arrive, and the web page works out the rest. A strong station sounds good that way, a weak one has noise and ticks.

A ring of copper that is tuned to one station keeps the others out, so that all of the sound can be taken. By calculation nearly every station works with it. It was **not built yet**, so it may need some patience.

You need: 35 cm of copper wire 2 to 3 mm thick, 10 cm of thin wire, a trimmer capacitor of 3 to 20 pF, a soldering iron.

1. Bend a ring of about 10 cm across from bare or enamelled copper wire of 2 to 3 mm. Leave a gap of 1 cm between its ends.
2. Solder a small **trimmer capacitor of 3 to 20 pF** across the gap (one with air between its plates is best). Short, thick joints: every bit of resistance makes the ring less sharp.
3. Bend a second ring of about 2 cm from thin wire. Its two ends go to the probe (switch on **1X**): one to the tip, one to the ground clip. The two rings must not touch.
4. Hang the small ring inside the large one, at its edge. Closer gives more signal but makes the filter less sharp.
5. Connect the probe to **CH1**. Open **SDR**, band **FM Radio**, tune to the station and leave **Pieces** on **Auto** for now.
6. Turn the trimmer slowly, with a plastic or wooden tool (metal and your hand detune it), until the **dBm** number at the top is highest.
7. Page 3 → **F1** (**Pieces**) → **Gapless**. The scope measures the input again and starts if the station stands out. If not, the line at the bottom says how much it has, for example `now +2 dB, 4 needed`. Turn the trimmer a little further, move the small ring away, and choose **Gapless** once more. It also tries by itself about every 30 seconds.
8. For another station turn the trimmer again.

([Why it is like that, and other ways](../SDR.md#fm-radio-without-gaps))

## 6. Keep the sound without a network

Plug a FAT32 stick into the front port and press **Save**: a red **REC** appears at the top, and every piece from now on goes into a file like `dsomod_102.600MHz_001.wav`. Press **Save** again: `Saved to dsomod_…`.

## 7. Close it

Press **Menu**, or **Close** on page 4. The scope has all its settings back.

## If something does not work

| What you see | What it means and what to do |
|---|---|
| **SDR** is not in Apps | It is on page 2. If it is not there either, the scope has an older version: the dsomod menu shows the version at the top right |
| `No station found in this band` | Nothing stands out from the noise. A longer wire, nearer to the window; medium wave only after dark. Or tune by hand with V0 |
| `Only noise here. …` | No station at this frequency. Press **Auto** |
| `The input is too strong: …` | A transmitter is very near, or **Range** (page 3) is fixed and too small. Set Range to `Auto`, shorten the wire |
| `Waiting for the first piece of sound…` for more than half a minute | Press **Run/Stop** twice. If that does not help, close the receiver and open it again |
| `In pieces: this station needs a tuned antenna for Gapless (now … dB, 4 needed)` | You are on FM radio, and other stations cover this one. It goes on in pieces. What helps: [FM radio without gaps](#fm-radio-without-gaps) |
| `Gapless stopped: …` or `Gapless did not start: …` | The receiver goes on in pieces. Close other web pages of the scope and choose **Gapless** again; if it does not start, restart the scope |
| The station is loud but noisy | **Pieces** (page 3) to `Clean`: shorter pieces, less of the other stations in them |
| No name on an FM station | The name needs a station about 13 dB over the noise (tried on a PC), the sound much less. Some small stations send none |
| The voice on an amateur band is too high or too low | Turn the **horizontal position** knob until it sounds right. If it never does, change **Mode** from `LSB` to `USB` or back |
| The web page plays nothing, but counts pieces | The volume of the page, the browser or the PC; click **Stop** and **Play** once more |
| `Save Sound: no USB stick` | The stick is not in, or the WiFi dongle is in its place: the front port needs a hub for both |
