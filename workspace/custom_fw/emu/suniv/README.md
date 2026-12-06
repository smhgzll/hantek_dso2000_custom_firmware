# hantek-dso2c10: F1C200s makinesi (QEMU 11.1.4)

Upstream QEMU'da Allwinner suniv (F1C100s/F1C200s) makinesi yok; bu dizin onu ekliyor.
`versatilepb` emülatöründen (../README.md) farkı: burada **cihazın kendi kerneli, kendi DTB'si ve
NAND dump'ı değiştirilmeden** açılıyor. Kernel, gerçek SoC'nin register'larını görüyor: SPI-NAND
sürücüsü, sun4i-drm, pinctrl, watchdog, UBI/UBIFS cihazdakiyle aynı kod yolundan geçiyor. Bu yüzden
kernel bölümüne yazan her şey (net kernel, `dsomod kernel`) cihaza gitmeden önce burada denenebilir.

## Modellenenler

| Blok | Adres / IRQ | Model |
|---|---|---|
| ARM926EJ-S, 64 MiB DRAM | 0x80000000 | QEMU `arm926`, yüksek vektörler |
| SRAM A/D, BROM | 0x0, 0x10000, 0xffff0000 | RAM/ROM (BROM boş) |
| INTC | 0x1c20400 | `allwinner-suniv-intc` (yeni): 64 IRQ, mask/enable/force, IRQ+FIQ |
| CCU | 0x1c20000 | `allwinner-suniv-ccu` (yeni): register dosyası, PLL'ler hemen LOCK |
| PIO | 0x1c20800 / 38-40 | `allwinner-suniv-pio` (yeni): 6 bank, DATA giriş/çıkış GPIO hatları, PD/PE/PF dış kesmeleri (kenar/seviye, fonksiyon 6) |
| Timer, WDT | 0x1c20c00 / 13-15, 0x1c20ca0 | upstream A10 PIT + sun6i WDT; WDT reset = makine reset |
| SPI0, SPI1 | 0x1c05000 / 10, 0x1c06000 / 11 | `allwinner-sun6i-spi` (yeni): FIFO, burst, DHB, otomatik/manuel CS |
| SPI-NAND (SPI0 CS0) | | `spi-nand` (yeni): varsayılan W25N01GV, EF AA 21, 2048+64, 1024 blok; imaj = 128 MiB dump. Çip `-global spi-nand.jedec-id=0xc85100 -global spi-nand.oob-size=128` (GD5F1GQ5UExxG) / `0xc8d100` (GD5F1GQ4UExxG) ile değişir |
| Ölçüm FPGA'sı (SPI1 CS1 / CS0) | PE5, PE6, PE7 | `hantek-dso-fpga-cfg` + `hantek-dso-fpga` (yeni): Gowin SSPI yapılandırma (IDCODE, bitstream, CONF_DONE), phoenix'in register protokolü, ölçüm belleği okumalarına test sinyalleri: zaman tabanı, kenar tetiği, kalibre ön uç (V/div, konum, DC/AC/GND), tek/çift kanal (aşağıda) |
| TWI0 | 0x1c27000 / 7 | upstream sun6i I2C |
| Ön panel (MSP430, TWI0 0x37) | PE4 | `hantek-dso-kbd` (yeni): 36 tuş + 8 knob, kod kuyruğu, PE4 kesmesi, LED baytı; VNC klavyesi ve `key` özelliği |
| EEPROM (24C02, TWI0 0x50) | | upstream `at24c-eeprom`, 256 bayt; **yalnızca `EEPROM=<dosya>` ile** (`-M hantek-dso2c10,eeprom=`) (cihazdan alınmış döküm, örn. yedek UPK'nın `eeprom.bin`'i). Verilmezse 0x50 cevap vermez, eskisi gibi |
| UART0-2 | 0x1c25000.. / 1-3 | 16550, 4 bayt register aralığı |
| TCON + DEBE | 0x1c0c000 / 29, 0x1e60000 | `allwinner-suniv-lcd` (yeni): 60 Hz vblank IRQ, 4 katman → 800x480 konsol (VNC / screendump); `rb-swap` (hantek-dso'da açık): gerçek panel gibi kırmızı/maviyi değiştirir |
| USB OTG + PHY | 0x1c13000 / 26, 0x1c13400 | `allwinner-suniv-musb` (yeni): Mentor MUSB, **host rolü**, sunxi register düzeni (INDEX ile seçilen uç nokta penceresi, CONFIGDATA yok → 0xde), ep0 + 5 uç nokta, PIO FIFO'lar; arkasında QEMU USB veriyolu, tek kök port. Rol PHY'nin ISCR'sindeki ID/VBUS zorlamasından gelir (`usb_bord_mount.sh` → `mode = host`). `USB=<imaj>` ile usb-storage bellek takılı açılır |
| geri kalanı (DMA, PWM, MMC, codec...) | | `unimplemented-device`: okuma 0, yazma yok sayılır (`-d unimp` ile görünür) |

**U-Boot adımı emüle ediliyor** (`hantek-dso.c`). BROM, SPL ve U-Boot çalıştırılmıyor. Onların
yerine her reset'te cihazdaki `bootcmd`'nin yaptığı yapılıyor:

* NAND 0xf00000'dan **yalnızca 0x300000 bayt** (3 MiB), 0xd00000'dan 0x5000 bayt DTB okunur.
* uImage magic, başlık CRC'si, **veri CRC'si**, ARM/Linux/kernel/sıkıştırmasız alanları kontrol edilir.
  3 MiB'tan büyük bir imaj gerçek U-Boot'taki gibi "Bad Data CRC" ile durur.
* DTB'ye `/chosen/bootargs` yazılır (U-Boot env'i, ya da `APPEND=`).
* r2 = DTB ile kernel'e atlanır.

Sonuç: watchdog reboot'u kernel'i NAND'dan baştan yükler, yani kernel bölümüne yazılan yeni imaj
bir sonraki boot'ta gerçekten açılır. Boot bölümünü (mtd0: SPL/U-Boot) değiştiren işler burada
**denenemez**.

## Kullanım

```bash
make suniv-qemu        # qemu-system-arm'ı derle (podman, --memory=5g, JOBS=3)
make suniv-run         # konsol bu terminalde (root, şifre yok), çıkış Ctrl-A X
make suniv-headless    # arka planda; konsol build/suniv/console.log, soketler build/suniv/*.sock
make suniv-stop
```

* Ekran: `vnc://127.0.0.1:5901` (`VNC=<port>` değiştirir, `VNC=0` kapatır).
* `build/suniv/nand.bin` dump'ın kopyasıdır, guest buna yazar. `FRESH=1` dump'tan yeniler.
* `KERNEL=<uImage>` ile run.sh önce kernel bölümünü 0xFF ile silip imajı yazar
  (`dsomod kernel flash`'ın yaptığı gibi).
* `APPEND='...'` kernel komut satırını değiştirir.
* `USB=1`: USB bellek takılı açılır (`build/usb.img`, `make usb`'nin yazdığı FAT32 imaj, içinde
  `../out/*.upk`). Başka imaj: `USB=<dosya>` (workspace içinde olmalı). Guest imaja yazar;
  `make usb` imajı baştan yaratır. versatilepb de aynı imajı kullanır: ikisini aynı anda
  `build/usb.img` ile çalıştırmayın.
* `USB_DEBUG=1`: MUSB modelinin her USB işlemini `podman logs dsomod-suniv`'e yazar
  (`USB_DEBUG=2`: NAK tekrarları ve CSR0 yazmaları da).
* `USBNET=1`: USB ethernet (QEMU `usb-net`, Linux'ta CDC ECM → `cdc_ether`, `usb0`) ve
  arkasında QEMU'nun user-mode ağı (DHCP 10.0.2.15). Misafirin 22. portu host'ta
  `127.0.0.1:2223`'tedir (`SSH=<port>`), 80'i `127.0.0.1:8080` (`WEB=<port>`), SCPI 5025'i
  `127.0.0.1:5025` (`SCPI=<port>`). Yalnızca net kernel'de çalışır (stok kernelde TCP/IP
  yok). `USB=` ile birlikte verilince araya `usb-hub` konur: bellek 1.1, ağ 1.2.
* `HOSTUSB=<vid:pid>`: PC'ye takılı gerçek bir USB aygıtını (ör. WiFi dongle'lar `0cf3:9271`
  AR9271, `148f:5370` RT5370) QEMU `usb-host` (libusb) ile scope'un USB portuna verir. Kök port
  1'i alır, `USB=`/`USBNET=` ile birlikte verilemez: QEMU'nun `usb-hub`'ı full speed, dongle'lar
  yalnız high speed çalışıyor. QEMU açıkken aygıt PC'den gider (sürücüsü ayrılır, QEMU
  kapanınca geri bağlanır). Konteyner rootless olduğundan `/dev/bus/usb` düğümü kullanıcıya
  yazılabilir olmalı: `suniv/70-dsomod-usb.rules` (udev `uaccess`) bir kez root ile kurulur:
  `sudo cp suniv/70-dsomod-usb.rules /etc/udev/rules.d/ && sudo udevadm control --reload`,
  sonra dongle çıkarılıp yeniden takılır. Yalnızca o düğüm konteynere verilir (`--device`):
  dongle çıkarılıp takılırsa düğüm numarası değişir, emülatör yeniden başlatılmalı.
* `GDB=1234`: QEMU gdbstub'ı `127.0.0.1:1234`'te (`gdb -ex 'set architecture arm' -ex
  'target remote :1234'`). Breakpoint'ler sanal adrese göre, her süreçte tutar.
* `QEMU_EXTRA='...'`: QEMU'ya ek argüman, örn. `"-trace usb_msd_* -trace scsi_req_parsed"`.

## Ön panel (tuş takımı)

`hantek-dso-kbd`, cihazdaki `fpga_i2c_kb.ko`'nun beklediğini yapar:
* Kod baytı `(nokta << 1) | bırakıldı`; kod beklerken PE4'e yükselen kenar.
* Sürücü 128 bayt okur: `[adet, kod...]`.
* Bir knob tıkı 4 koddur (A, B kontakları).
* Tek baytlık yazma LED'leri ayarlar.

Sürücü tuşları **EV_KEY 1..36** (1 bas / 0 bırak), knob tıklarını **EV_KEY 37..52, yalnızca
value 0** olarak verir. Sürücüdeki `DSO_KEY_*` adları başka bir üründen (AFG3050) kalma ve bu
cihazla örtüşmüyor. Aşağıdaki adlar **phoenix'in o koda ne yaptığıdır**; phoenix'in Help
ekranlarıyla bulundu.

| evdev | Ad | Phoenix | VNC |
|---|---|---|---|
| 1 | `menu` | yan menüyü kapatır | Esc |
| 2-6 | `f1`..`f5` | yan menü düğmeleri (yukarıdan aşağı) | F1-F5 |
| 7 | `page` | menüde sonraki sayfa (1/2 → 2/2) | F6 |
| 8 | `trigger` | Trigger | t |
| 9 | `save` | Save/Recall | v |
| 10 | `acquire` | Acquire | q |
| 11 | `display` | Display | d |
| 12 | `horizontal` | Horizontal | h |
| 13 | `decode` | Decode | o |
| 14 | `utility` | Utility | u |
| 15, 16 | `ch1`, `ch2` | CH1, CH2 | 1, 2 |
| 17 | `math` | Math | m |
| 18 | `measure` | Measure | e |
| 19 | `auto` | AutoSet | a |
| 20 | `single` | Single | s |
| 21 | `run` | Run/Stop | r, boşluk |
| 22 | `force` | Force Trig | f |
| 23 | `wavegen` | 2C10'da "Signal source not supported" (2D10: AFG) | w |
| 24 | `cursor` | Cursor | c |
| 25 | `key25` | phoenix'te karşılığı yok | – |
| 26 | `help` | Help | / |
| 27 | `usb` | Save to USB | p |
| 28 | `default` | Default setup | x |
| 29-36 | `ch1pos.push`, `ch2pos.push`, `hpos.push`, `level.push`, `multi.push`, `ch1scale.push`, `ch2scale.push`, `tbase.push` | knob basmaları (ch1/ch2scale basmasının işlevi yok) | `5` = level, Enter = multi |
| 37-52 | `ch1pos±`, `ch2pos±`, `hpos±`, `level±`, `multi±` (V0), `ch1scale±`, `ch2scale±`, `tbase±` | knob'lar; `+` = saat yönü (tek kod: 37, 39 … 45 = `multi+`), `-` = ters (çift kod) | `[ ]`, `, .`, Home/End, Del/Ins, ←↑ / →↓, `- =`, `; '`, PgUp/PgDn |

`+` yönü: `tbase+` 500us → 200us, `ch1scale-` 5V → 10V (saat yönü = daha hassas ölçek).
Phoenix kendinden ~100 ms sonra gelen bir knob tıkını yok sayıyor. Bu yüzden betikteki tıklar
250 ms aralıklı.

Betikten:

```bash
$X key 'utility f1'                    # tuşlar 100 ms basılı, 250 ms arayla
$X key 'tbase-*3 wait1000 ch1 multi+'  # *N tekrar, waitN ms bekle
$X key 'menu:3500 wait3000'            # ad:MS = MS ms basılı tut (dsomod HOTKEY'i 3 sn ister)
$X leds                                # phoenix'in yazdığı LED baytı (0x54 = RUN+CH1+CH2)
```

Doğrudan QMP: `qom-set /machine/keypad key "<adlar>"`, `qom-get ... busy`.

**Phoenix tuş takımını kendine alıyor:** `libanolis.so` ilk tuş olayından sonra
`EVIOCGRAB` yapar ve o andan sonra event0'ı başka hiçbir program okuyamaz. dsomod bunu
`/usr/lib/dsomod/nograb.so` ile aşıyor: 60-dsomod kurulumu `/dso/app/app`'e phoenix'i
`LD_PRELOAD` ile başlatan iki satır ekler, shim yalnızca `EVIOCGRAB` ioctl'ını yutar. Böylece
HOTKEY izleyicisi (Menu tuşu 3 sn) phoenix çalışırken de menüyü açar. Shim olmayan eski
kurulumlarda `dsomod keytest --stop` phoenix'i test süresince durdurur.

Betikli kullanım (komutu container içinde çalıştırın, yollar QEMU'nunkiyle aynı olsun):

```bash
suniv/run.sh --headless
X="podman exec dsomod-suniv python3 suniv/sunivctl.py"
$X wait 'spi_fpga_tn652'               # phoenix'in modülleri yüklendi
$X sh 'cat /proc/mtd'                  # root kabuğunda komut, çıkış kodu geri döner
$X screenshot build/suniv/shot.png     # LCD
$X stopapp                             # phoenix + dbus'ı durdur (UPK kurucuları gibi)
$X push ../build/dsomod/dsomod /tmp/dsomod   # konsoldan dosya (aşağıda)
$X usb-unplug; $X usb-plug             # USB belleği çek / geri tak (USB=... ile açıldıysa)
# USBNET=1 ile: dsomod web http://127.0.0.1:8080/ (WEB=<port>), ssh -p 2223 admin@127.0.0.1 (admin/admin),
#   SCPI TCP 127.0.0.1:5025 (SCPI=<port>)
$X quit
```

**Model.** phoenix modeli `/cache/system.inf`'in `Model=` satırından okur (adı programda sabit değil;
`/dso/app/root` → `/cache`). Dump bir DSO2C10'dan; kullanıcının cihazı DSO2D15 olduğu için emülatördeki
kopya DSO2D15 yapıldı (orijinali misafirde `/cache/system.inf.dso2c10`). D modelinde alt çubukta sinyal
jeneratörü (G, 1 kHz 1,5 Vpp) çıkıyor; jeneratör donanımı modellenmedi. `FRESH=1` dump'a döner, yeniden:

```sh
$X sh 'sed -i "s/^\(\s*Model=\).*/\1DSO2D15/" /cache/system.inf; sync'   # sonra phoenix'i yeniden başlat
```

`push` dosyayı konsoldan 256 KB'lık parçalar halinde `uudecode` ile gönderir. Her parça md5 ile
denetlenir, bozulan parça yeniden gönderilir. Konsolda akış kontrolü yok: phoenix çalışırken hem
CPU'yu hem konsolu (gpio135 hataları) doldurduğu için büyük dosyalardan önce `stopapp` yapın
(3 MB ≈ 75 sn).

## UPK kurulumu

**Cihazdaki gibi, USB bellekten:** `make usb` (`../out/*.upk` → `build/usb.img`), sonra
`USB=1 suniv/run.sh --headless`. Kurulumu phoenix'in kendi Update menüsü yapar (gpg, tar,
Manifest). Kurulum gerçek kernel, gerçek MTD/UBIFS ve gerçek rootfs üzerinde çalışır:

```bash
$X key 'utility wait1500 f3 wait1500 f1'   # Utility → Update → Update Firmware: /mnt/udisk listesi
$X key 'multi-'                            # V0 knob: multi- aşağı, multi+ yukarı
$X key 'multi.push'                        # dosyayı seç → sağda "Start update"
$X key 'f3'                                # Start update; sonunda reboot
$X wait 'dsomod-install: Done'
```

Liste alfabetik, ilk `.upk` seçili açılır (`..` onun üstünde). Kurulum logu ve yedekler
belleğe (`build/usb.img`) yazılır. Kernel paketlerinin istediği USB bellek de bu.

**Bellek olmadan** (USB=1 vermeden): `push` + `../guest/usr/bin/emu-update` aynı adımları
(gpg → tar → `/dso/var/run/package` → Manifest'teki komutlar) konsoldan yapar:

```bash
$X stopapp
$X push ../out/dso3kb_dsomod_0.1.0.upk /tmp/p.upk
$X push guest/usr/bin/emu-update /tmp/emu-update
$X sh 'sh /tmp/emu-update /tmp/p.upk >/dev/null 2>&1' 20   # sonunda reboot -f: zaman aşımı normal
$X wait 'dsomod-install: Done'
```

Kernel paketleri yedeği USB belleğe yazar ve USB yoksa reddeder. Bellek takılı değilse yerine
tmpfs bağlanabilir: `$X sh 'mkdir -p /mnt/udisk; mount -t tmpfs -o size=8m usbsim /mnt/udisk'`.

## Net kernel / `dsomod kernel` testi

Doğrudan açma:

```bash
FRESH=1 KERNEL=../build/pkg_kernel/package/kernel/uImage suniv/run.sh
```

### Gerçek cihazın yedeğiyle ve kendi NAND çipiyle

Tam yedekteki (`dsomod_backup/<seri>_…_full/`) bölümler sırayla birleşince cihazın 128 MiB'lık
NAND'i olur. Yeni üretim cihazlar GD5F1GQ5UExxG kullanıyor; modelin varsayılanı Winbond.
Çipin seçilmesi şart: Hantek'in eski kernel'leri ve yamasız ağ kernel'i bu çipte açılmaz
(`docs/NETWORK.md`, "NAND çipi matrisi").

```bash
cat <yedek>/mtd0_boot.bin <yedek>/mtd1_cache.bin <yedek>/mtd2_dtb.bin \
    <yedek>/mtd3_kernel.bin <yedek>/mtd4_rootfs.bin <yedek>/mtd5_data.bin > build/devnand.bin
NAND=build/devnand.bin EEPROM=<yedek>/eeprom.bin \
  QEMU_EXTRA="-global spi-nand.jedec-id=0xc85100 -global spi-nand.oob-size=128" suniv/run.sh --headless
```

Cihazdaki akışın aynısı: stok kernelle aç, kflash ile yaz, reboot.

```bash
FRESH=1 suniv/run.sh --headless
$X wait 'spi_fpga_tn652'; $X stopapp
$X push ../build/dsomod/dsomod /tmp/dsomod
$X push ../build/pkg_kernel/package/kernel/uImage /tmp/uImage
$X sh 'chmod +x /tmp/dsomod; mkdir -p /etc/dsomod; /tmp/dsomod kernel flash /tmp/uImage --backup /tmp/kbak.uImage --backup-once /etc/dsomod/kernel_orig.uImage' 300
$X sh 'sync; reboot'
podman logs dsomod-suniv | grep 'Booting kernel'      # hangi imaj yüklendi
```

## Ölçüm FPGA'sı (SPI1)

Gowin GW2A(R)-18 (IDCODE `0x0000081B`), SPI1'de iki port. Belge yok; aşağıdakiler
`spi-fpga-tn652.ko`'dan ve phoenix 20250418'in (strip'li) kodundan çıkarıldı. Adresler phoenix'in
sanal adresleri (dosya ofseti + 0x10000).

**Yapılandırma portu, CS1** (`hantek-dso-fpga-cfg`). `load_fpga_kb.sh` → `cfg_fpga` →
`tn652_fpga` sürücüsü `psram_board_test.fs.bin`'i (907418 bayt) Gowin SSPI ile yükler. Her
komut ayrı bir CS çerçevesi, aralarda 1 baytlık boş "saat" çerçeveleri var:

| Komut | Model |
|---|---|
| `11` READ ID | sonraki çerçeve (ya da aynı çerçevenin 4-7. baytları) IDCODE'u okur |
| `15` ENABLE CONFIG | CONF_DONE düşer, yazma açılır |
| `3B` WRITE SRAM | sonraki çerçeveler bitstream (20480'lik parçalar); `FFFF A5C3` sync aranır |
| `3A` DISABLE CONFIG | sync görüldüyse ve ≥ 500 bayt geldiyse CONF_DONE (PE6) = 1 |

PE5 (nCONFIG) düşen kenarı yapılandırmayı siler. Sürücü CONF_DONE'u 10 ms bekler; gelmezse
"FPGA CONFIGURE timeout" yazar ve PE7'yi (gpio135) bırakmaz. O zaman phoenix'in her SPI
erişiminde sysfs hatası konsolu doldurur. Model bu yüzden bitstream'i kabul eder; gerçek cihazda
olduğu gibi `gpio135` hatası yok.

**Çalışma portu, CS0** (`hantek-dso-fpga`, `/dev/spidev1.0`, 50 MHz). Phoenix her erişimi tek
full-duplex `SPI_IOC_MESSAGE` ile yapar (`c32b8`), PE7'yi etrafında 0 → 1 yapar:

| tx | İş | phoenix |
|---|---|---|
| `A8 rr hh ll` | register `rr` = `hhll` yaz (phoenix gölge kopya tutar) | `bf6a8`, 32 bit: `bf6f8` |
| `A0 rr<<2 x x ...` | register oku: rx[2..3] = `rr` (little endian), devamı `rr+1`... | `bf3f0` (16), `bf43c` (32), `bf4a4` (64) |
| `A4 00 00` | komut | `bf3bc` |
| `A9 ...` | toplu yazma, 2048'lik parçalar | `bf2d4` |
| `op a2 a1 a0 p0 p5 ...` | ölçüm belleğinden toplu okuma, uzunluk n + 16, veri rx[16]'dan | `bf238` |

Toplu okuma op'u `bf238`'in mod argümanından: 0 → `A1`, 1 → `A2`, 5 → `A3`, 3 → `A5`, 4 → `A7`.

Bilinen register'lar (okunan ve yazılan ayrı uzaylar):

| Register | Anlam | phoenix |
|---|---|---|
| oku 17 / yaz 30 | öz test: 30'a `0x5A5A` yazar, 17'den geri okur ("fpga ok") | `9da60` |
| oku 10 | FPGA sürümü: `& 0x7F00` = `0x4000` ise ince kazanç birimi `0x8000` (Q15) ve 0x44/0x46 = 0; değilse birim 1024 (Q10) ve 0x44 = sıfır × (1024 − kazanç). Yalnızca kazanç yolunda kullanılıyor. Model 0 döner (gerçek değer bilinmiyor) | `c0040`, `b7bb8`, `b7bd4`, `bb774` |
| oku 13 | durum: bit 11 FPGA PLL, bit 6 ADC PLL kilitli; bit 1 **veri hazır**; bit 0 **tetiklendi** (Auto'da "TD" / "AUTO" etiketi); bit 7-10 alanı = durum (1 ön-tetik doluyor → "ARM1", 2 tetik bekleniyor → "READY", > 2: scan/roll başlar); bit 2-4 okuma başlangıcına eklenir (muhtemelen tetiğin 8 baytlık grup içindeki yeri); bit 13, 14 (ters) de okunuyor, anlamları bilinmiyor | `b6004`, `56994`, `b5f74`/`b5fa4`/`b5fd4`, `5c378`, `b602c` |
| oku 14, 15 | normal: yakalamanın bittiği adres (8 bayt birim); scan/roll: halka yazma işaretçisi / ikinci işaretçi (hep 0 görüldü) | `b9ba0` |
| oku 26, 28 (32 bit) | derin bellek: 24 bitlik, 8 MiB'da sarılan adresler | `b9b44` |
| yaz 0x00 | bit 2 CH1 açık, bit 3 CH2 açık; bit 0-1: 2 çift kanal, 3 tek kanal (yavaş hızlarda), 0 hızlı hızlarda | |
| yaz 3:2 | 125 MHz / örnekleme hızı − 1, yavaş hızlarda (2.5 kSa/s = `0xC34F`) | |
| yaz 0x0f:0x0e:0x0d | **ön-tetik** süresi, 125 MHz saat (8 ns) birimi, 48 bit | |
| yaz 0x12:0x11:0x10 | **son-tetik** süresi, aynı birim. 4K bellekte yakalama 4080 örnek: D=0'da 2048 ön + 2032 son; yatay konum (D) süreyi birinden ötekine aktarır, toplam aynı kalır (5 µs/div: `0x1400`+`0x13D8`, D=3.7 µs: `0x1231`+`0x15A6`) | |
| yaz 0x13 / 0x14 | CH1 tetik seviyesi, ADC kodu: (L, L−7) / (L+7, L), 7 kod histerezis | |
| yaz 0x15 / 0x16 | CH2 tetik seviyesi, aynı düzen | |
| yaz 0x1f | bit 2-3 kaynak (0 CH1, 1 CH2, 2 external, 3 Line), bit 5-6 eğim (0 yükselen, 1 düşen, 2 ikisi) | |
| yaz 0x27 / 0x3e | CH1 / CH2 sıfırı: bit 4-15 = 128 + konum (ADC kodu, bölme başına 25, işaretli); bit 0 da yazılıyor (1) | `b7c90` |
| yaz 0x40 / 0x41 | CH1 / CH2 ince kazanç (0x7b / 0x7c aynı değer), Q15: kalibrasyondan (`cali.dat`), 0.7-1.1 arası, 1/30 adımlarla; tek ve çift kanal için ayrı tablo; GND'de `0x8000` | `bb7ec`, `ba908` |
| yaz 0x44 / 0x46 (32 bit) | CH1 / CH2 ofset terimi (bkz. oku 10) | `bb7ec` |
| yaz 0x73 / 0x72 | CH1 / CH2 ofset DAC'ı (16 bit, `0x8000` ortası): kalibrasyon tablolarından ve konumdan; 0x74 / 0x75 dört kanallı modeller için | `c0174`, `ba658` |
| yaz 0x7a | ön uç röleleri ve kazanç, CH1 düşük bayt, CH2 yüksek bayt (aşağıda) | `c0134`, `c35f4`, `c365c`, `c376c`, `c3860` |
| yaz 0x2c | bit 0 **Auto** (FPGA kendisi tetikler; Normal ve Single'da 0), bit 2 **scan** (YT, ≥ 100 ms/div), bit 1 **roll** (Horizontal → Mode → ROLL) | |
| yaz 0x2f | bit 7: Force Trig darbesi (0x80, sonra 0) | |
| yaz 0x7f | sonraki yakalamayı başlat (her yakalamada bir kez; Single'da bir kez) | `b5f44` |

Ölçüm belleği CH1/CH2 baytları iç içe tutar: phoenix bir kanalı taban + kanal adresinden okur
(normal: CH1 `0x012080`, CH2 `0x012081`), yani adresin tekliği kanalı, adres / 2 örneği seçer.
Normal modda döngü (`5aac8` → `b93e4`) 13'te veri hazırı bekler, 13, 14, 15'i okur, sonra kanal
başına 4000 örnek çeker (saniyede ~11 kez). Scan ve roll'da `0x14000` baytlık halkanın yalnızca
yeni kısmını okur: son işaretçiden 14'e kadar (`b9a44`). Phoenix'in yakalama modu
(`0x9b96f8 + 48`) scan'de 2: 4000 örnek dolunca 0x7f ile yeni yakalama başlatır (`5c594`), halka
baştan dolar, ekran soldan sağa yeniden yazılır. Roll'da 1: halka durmadan okunur, iz sola kayar.
Tek okumada 4000 örnekten fazlası gelirse "roll get data too much" yazıp kırpar (`ba178`).

**Ön uç** (0x7a, CH1 bitleri; CH2'de aynısı 8 bit yukarıda, ×2.5 hariç). Phoenix V/div
indeksini (2 mV .. 10 V = 2 .. 13) `0xdaa90`'daki tablodan bitlere çevirir (`bb990`):

| Bit | Anlam |
|---|---|
| 1 | ÷50 zayıflatıcı (500 mV/div ve üstü) |
| 2 | kuplaj: 1 DC, 0 AC |
| 3-5 | kazanç: 20 mV/div × 1, 2, 2.5, 0.5, 5, 0.25, 10 (kod 0-6); 7 = giriş toprakta (GND) |
| 6 (CH2: 7) | 0 = ek ×2.5 (yalnızca 2 mV/div) |
| 0 (CH2: 8) | GND'de 1, yoksa kanal ayarındaki bir bayrak (büyük olasılıkla BW 20M; doğrulanmadı) |

Böylece 2 mV = (0, 5, ×2.5), 5 mV = (0, 5), 10 mV = (0, 3), 20 mV = (0, 0), 50 mV = (0, 2),
100 mV = (0, 4), 200 mV = (0, 6), 500 mV = (÷50, 3), 1 V = (÷50, 0), 2 V = (÷50, 1),
5 V = (÷50, 4), 10 V = (÷50, 6). Kapalı kanal 10 V ayarında tutulur. Kalan hatayı phoenix
kalibrasyonla düzeltir: `/dso/app/root/cali.dat` (2172 bayt, cihaza özel) kanal ve aralık başına
ofset DAC'ının iki ucunu ve ince kazancı tutar. "Fine" V/div phoenix'in kendi ölçeklemesi, FPGA'ya
bir şey yazmaz. Tek kanal açıkken bellekte yalnızca o kanal vardır (bayt başına bir örnek;
phoenix 14 × 8 − 4032'den 4000 bayt okur), hızlı tabanlarda hız 1 GSa/s'e çıkar.

Normal modda phoenix okuma başlangıcını 14'ten hesaplar (`b9854`): başlangıç = 14 × 8 − 8064
(D=0'da; 4000 örnek, tetik ortada). Yani FPGA yakalamayı son-tetik süresi dolunca 14'te bitirir,
tetik örneği ondan 2032 örnek (D=0) öncedir. Gecikme verilince phoenix okuma adresini değiştirmez,
yalnızca ön/son-tetik sürelerini değiştirir.

**Model** (`acquire` açıkken, varsayılan; girişlerde test sinyalleri: CH1 `sine-mv` genlikli
sinüs (1.5 V), CH2 0 V ile `square-mv` (2 V) arası kare, `freq-millihz` frekansında
(1 kHz)):
* Örnekleme periyodu = (ön + son) × 8 ns / 4080; ikisi de yoksa 3:2 bölücüsü (roll ile açılış).
* Normal zaman tabanlarında yakalama sanal saatle yürür: 0x7f → ön-tetik dolar (durum 1) → tetik
  beklenir (durum 2) → son-tetik dolar → veri hazır, bit 0 = gerçek tetik mi. Tetik: kaynağın
  test sinyalinde seviyeyi histerezisle kesen ilk an, analitik olarak (sinüs için asin) ve örnek
  ızgarasına oturtulur. Auto'da 100 ms içinde tetik yoksa kendisi tetikler (iz kayar, "AUTO"),
  Normal/Single'da bekler ("READY"), Force anında tetikler. external ve Line kaynaklarında sinyal
  yok, hiç tetik olmaz. Toplu okumalar tetik anına göre zamanlanır; tetik örneği 14 × 8 − 2 ×
  son-tetik örnek sayısında, bu adres yakalama bitince kilitlenir (STOP'ta kaydırma çalışır).
* Scan/roll'da halka işaretçisi sanal saatle ilerler (0x2c ya da 0x7f yazılınca sıfırdan), alan
  "> 2" okunur, tetik yok. Halka konumu alındığı zamana çevrilir; sinyal okumalar, halka sarması
  ve yeniden başlatmalar boyunca kesintisiz sürer.
* Ön uç kalibre kabul edilir: V/div 0x7a'dan (tablo yukarıda), 0 V kanalın sıfır kodunda
  (0x27/0x3e), bölme 25 kod; kod 0-255'te kırpılır. AC ortalamayı çıkarır (kare ±1 V), GND
  girişi 0 V yapar. Ofset DAC'ı ve ince kazanç (0x72/0x73, 0x40/0x41, 0x44/0x46) alınır ama
  kullanılmaz: gerçek cihazda kalibrasyon bunların analog hatayı tam düzelttiğini varsayar.
  Tetik seviyeleri ADC kodu olduğu için tetik de bu ölçekte çalışır.
* Tek kanal açıkken (0x00 bit 2/3) bellek adresi doğrudan örnek, o kanalın sinyali.
  Diğer register'lar 0 okunur (`poke` ile değişir).

```bash
QEMU_EXTRA="-global hantek-dso-fpga.debug=1" suniv/run.sh --headless   # her çerçeve podman logs'a
QEMU_EXTRA="-global hantek-dso-fpga.freq-millihz=700" ...  # yavaş zaman tabanları için 0.7 Hz
$X qom /machine/fpga freq-millihz 50000    # çalışırken de değişir (50 Hz)
$X qom /machine/fpga sine-mv 5             # CH1 sinüs genliği 5 mV (2 mV/div denemesi)
$X qom /machine/fpga square-mv 3300        # CH2 kare 0 .. 3.3 V
$X qom /machine/fpga acquire false         # veri hazır düşer, iz güncellenmez ("-global ...acquire=off")
$X qom /machine/fpga status 0x842          # 13'ün taban değeri
$X qom /machine/fpga poke 26=0x100         # herhangi bir register'ın okunan değeri
$X qom /machine/fpga poke                  # 0 olmayanlar: "0x0d: rd 0x09c2 wr 0x8000" (rd = phoenix'in gördüğü)
GDB=1234 suniv/run.sh --headless; gdb -batch -x suniv/fpga-trace.py   # phoenix'in çağrıları
```

`fpga-trace.py` yukarıdaki yardımcılara gdb breakpoint'i koyar ve her çağrıyı argümanları ve
çağıran adresle `build/suniv/fpga-trace.log`'a yazar (`FT_SECONDS=60`). Adresler phoenix
20250418'in (0.1.0 UPK'sının kurduğu, md5 `c2a4d091…`); `FRESH=1` fabrika dump'ındaki phoenix
başka bir sürüm, orada breakpoint'ler tutmaz. gdb detach etmeden çıkarsa QEMU breakpoint'leri
tutar ve VM bir sonraki isabette "debug" durumunda kalır: `gdb -batch -ex 'set architecture arm'
-ex 'target remote 127.0.0.1:1234' -ex detach` temizler (betik bunu kendisi yapar).

## Doğrulanmış (2026-12-06)

* **Stok firmware** (DSO2C10 dump):
  * Kernel 5.2 açılıyor; NAND "Winbond SPI NAND was found" diyor, 6 MTD bölümü görünüyor.
  * UBI fastmap ile bağlanıyor, UBIFS recovery yapılıyor, rootfs mount oluyor.
  * phoenix GUI 800x480 VNC'de görünüyor (Hantek başlığı, ızgara, CH1/CH2, "Hardware initialize" ilerlemesi).
  * Login prompt'u yaklaşık 7 sn'de geliyor; TCON vblank modeli gelmeden önce DRM 30 sn takılıyordu.
* **Net kernel** (`Linux-5.2.0-licheepi-nano+net`, XZ, 2475688 bayt):
  * Cihazın DTB'siyle açılıyor; TCP/UDP yüklü, UBI/UBIFS ve phoenix stoktakiyle aynı çalışıyor.
  * Stok `.ko`'lar (spi_fpga_tn652, afg3050_kbd, usbtmc) sürüm uyuşmazlığı vermeden yükleniyor.
* **`dsomod kernel` gerçek spinand sürücüsü üzerinde** (nandsim'de değil):
  * `info` ve `check` bölümü doğru gösteriyor (mtd3, 6 MiB, 128 KiB blok, 0 bad block).
  * `flash` 24 blok sildi, yazdı ve doğruladı. Yedek, platform-tools uImage (FEL kurtarma imajı)
    ile bayt bayt aynı çıktı.
  * Reboot'ta net kernel açıldı. `kernel_orig.uImage`'dan geri yazınca stok kernel açıldı
    (stok, net, stok: tam tur).
* `reboot`: kapanış temiz, watchdog reset, kernel NAND'dan yeniden yükleniyor.
* 3.5 MiB'lık uImage U-Boot gibi reddediliyor; konsola hiç çıktı gelmiyor (cihazda da açılmaz).
* **Ön panel**:
  * Stok `fpga_i2c_kb.ko` PE4 kesmesini alıyor (`sunxi_pio_edge 36 Edge msp430`) ve her kodu okuyor.
  * Phoenix tuşlara tepki veriyor: CH1 ve Utility menüleri, F1 ile dil değiştirme, Help ekranları,
    AutoSet, Run/Stop, Single.
  * Knob'lar çalışıyor: time/div 500us → 1ms → 2ms → 5ms; V/div 5V → 10V.
  * Phoenix LED'leri yazıyor (0x54).
  * `dsomod menu` yalnızca panelle geziliyor: V0 knob ile seçim, V0 basma ile giriş, Menu ile geri.
  * HOTKEY: phoenix çalışırken (nograb.so ile) Menu tuşunu 3,5 sn basılı tutmak menüyü açıyor;
    6 sn basılı tutup bırakmak da menüyü kapatmıyor (menü tuşların bırakılmasını bekliyor).
    Exit → "Leaving dsomod..." → reboot → phoenix.
* **Ağdan SCPI** (nograb.so → `pscpi.c`, `USBNET=1`): phoenix'in kendi ayrıştırıcısı USB
  takılmadan çalışıyor. `dsomod scpi '*IDN?'`, kanal/zaman tabanı/tetik/acquire/DDS sorgu ve
  ayarları ekrana yansıyor, `:SYSTem:ERRor?` hatayı veriyor, ön panel kilitlenmiyor.
  `:MEASure:CHANnel1:ITEM? VPP` ~1 sn (phoenix'in kendi 600 ms beklemesi), RUN durdurulmuşken de
  cevap veriyor; web'in `#MEAS` yolu 5 kanalın 32 değerini ~0,1–0,2 sn'de getiriyor, değerler
  ITEM? cevaplarıyla aynı. Web sayfası headless Chrome ile: Settings, Generator, Measure, SCPI
  konsolu (Tab tamamlama, hata okuma, ikili cevap), tam ekran ve `?view&values`; 15 sn süren bir
  SCPI toplu sorgusu sırasında ekran akmaya devam ediyor (alt süreç).
  TCP 5025 (o an çalışan QEMU'da forward yoktu, SSH tüneliyle `-L 15025:127.0.0.1:5025`):
  `*IDN?`, sorgu/ayar, `;` ile birleşik sorgu, aynı pakette iki komut + CRLF, `:SYSTem:ERRor?`,
  fabrika komutu → -113, `:WAVeform:DATA:ALL?` paketleri + `\n`, 5000 baytlık satır atıldı,
  30 bağlan-sor-kapat döngüsü 30/30, 8 paralel bağlantı, 9.'su reddedildi; web sunucusu
  durdurulunca açık bağlantı kapandı, alt süreç kalmadı; dsomod menüsü açıkken (phoenix yok)
  bağlantı hemen kapanıyor.
* **UPK'lar** (`push` + `emu-update`, fabrika dump'ından başlayarak):
  * `dso3kb_dsomod_0.1.0.upk`: resmi 20250418 + 5 mod; `/dso/app/app` yamalı, phoenix
    `LD_PRELOAD=nograb.so` ile çalışıyor, watcher ve dsomod-net çalışıyor.
  * `dso3kb_dsomod_kernel_net.upk` (USB = tmpfs): yedekler doğrulandı, 24 blok yazıldı ve
    doğrulandı; ağ kernel'i açıldı, stok `.ko`'lar, phoenix ve panel çalışıyor.
  * `dso3kb_dsomod_uninstall.upk`: modlar gitti, `/dso/app/app` resmi dosyayla aynı md5; ağ kernel'i
    kuruluyken `/etc/dsomod/kernel*` korunuyor.
  * `dso3kb_dsomod_kernel_stock.upk`: cihazın kendi yedeğinden geri yazdı, `/etc/dsomod` silindi,
    kernel bölümü fabrika dump'ıyla bayt bayt aynı.
* **EEPROM** (`EEPROM=<dosya>`): `dsomod eeprom-dump` gerçek sun6i I2C sürücüsü üzerinden 256 baytı
  okudu, md5 dosyayla aynı; phoenix'in açılışı değişmedi.
* **USB** (`USB=1`, stok kernelin kendi `musb-hdrc` sunxi sürücüsü):
  * `usb_bord_mount.sh` host moduna geçirince ("Changing dr_mode to 1") bellek **high-speed**
    olarak tanınıyor: usb-storage, `sda: sda1`, mdev `/mnt/udisk`'e bağlıyor (yaklaşık 2 sn).
    Phoenix'in alt çubuğunda USB simgesi çıkıyor.
  * Phoenix'in **Utility → Update → Update Firmware** listesi bellekteki 5 UPK'yı gösteriyor.
    `dso3kb_dsomod_0.1.0.upk` oradan kuruldu: phoenix'in kendi gpg/tar adımları, "Updating..."
    ilerlemesi, 5 mod, reboot; kurulum logu belleğe yazıldı.
  * `dso3kb_dsomod_backup.upk` de Update menüsünden çalıştı: 157 MB yedek belleğe yazıldı
    (yaklaşık 6 dk). Reboot'tan sonra USB'den geri okunan 39 dosyanın hepsi `MD5SUMS` ile aynı;
    mtd0-3 ve mtd5 kopyaları host'taki NAND imajıyla bayt bayt aynı.
  * Tak/çıkar (`usb-unplug` / `usb-plug`): mdev ayırıp yeniden bağlıyor. Okuma sürerken çekmek:
    I/O hataları, temiz "USB disconnect", kernel ve QEMU ayakta.
  * `dsomod_menu` tetik dosyası: bellek çekiliyken imaja konup takılınca dsomod menüsü açıldı,
    dosya `dsomod_menu.used` oldu.
  * Hub: `port=1` verilmezse QEMU araya kendiliğinden full-speed `usb-hub` koyuyor. Hub ve
    arkasındaki bellek de enumerate oldu (`usb 1-1.1`).
* **USB ethernet** (`USB=1 USBNET=1`: hub, arkasında bellek ve `usb-net`): 0.1.0 ve net kernel
  UPK'ları Update menüsünden kuruldu. Net kernel'de `cdc_ether` → `usb0`, dsomod-net DHCP
  aldı (10.0.2.15) ve dropbear'ı açtı. Host'tan `ssh -p 2223` anahtarla girdi, şifre reddedildi;
  2 MB gidip geldi (md5 aynı, 4 MB 5.6 sn). Ayrıntılar: `../docs/NETWORK.md`.
  * Bu test modelde bir hata buldu ve düzeltildi. Interrupt uç noktaları RXINTERVAL'i
    beklemeden işleniyordu. `usb-net`'in bildirim uç noktası hiç NAK dönmediği için saniyede yüz
    binlerce MUSB kesmesi oluşuyordu (misafirde yük 9, DHCP 8 dk). Şimdi aralık başına bir
    işlem: ~32 kesme/s, hub + bellek + ağ ~2 sn'de tanınıyor.
* **Ölçüm FPGA'sı / izler**: fabrika açılışından itibaren phoenix "Hardware initialize"ı geçiyor
  ve iki kanalın izini çiziyor.
  * Zaman tabanı fiziksel davranıyor: 50 µs/div'de 1 kHz'in bir periyodu 20 bölme tutuyor
    (ekran 16 bölme); 10 ms/div'de sıkışmış bant. Run/Stop izi donduruyor.
  * 100 ms/div YT = scan: yeni tarama eski izin üstüne soldan sağa yazılıyor, arada boşluk var.
  * Horizontal → Mode → ROLL: iz kesintisiz sola kayıyor (0.7 Hz, ~0.8 sn'de ~395 px), "too
    much" uyarısı yok. XY modu da doğru (CH1 sinüs × CH2 kare = iki yatay çizgi).
* **Tetik** (kenar):
  * Tetik noktası ekrandaki tetik işaretinde, 1 px içinde: 500 µs/div, 5 µs/div (50 MSa/s),
    100 ns/div (500 MSa/s) ve phoenix'in sin(x)/x interpolasyon yaptığı 20 ns/div'de; 20 ms/div
    normal yakalamada da.
  * Kaynak CH1/CH2, eğim yükselen/düşen: kesişim tam seviye çizgisinde. Ön uçla birlikte:
    500 mV/div, CH1 sıfırı 40 adım aşağıda (kod 138), T 300 mV = kod 153: yükselen geçiş işaretin
    1 px yanında. external: tetik yok, Auto'da "AUTO" ve kayan iz.
  * Auto'da seviye sinyalin dışındayken iz her karede başka fazda ("AUTO"); içindeyken sabit, "TD".
  * Normal'de seviye dışındayken "READY" ve donuk ekran; her Force bir kare; Single bir kare alıp
    STOP. STOP'ta yatay kaydırma izi işaretle birlikte kaydırıyor.
  * Yatay konum: D = 3.7 µs / 0 / −8.8 µs'de tetik noktası işaretle birlikte (362/399/487 px), periyot
    değişmiyor.
* **Ön uç** (ekrandan ölçüldü, 50 px/bölme):
  * Default (1 V/div): CH1 sinüsü işaretinin (+2 bölme) etrafında ±1.49 bölme, CH2 karesi
    −2.02 .. 0 bölme (0 V işarette, 2 V iki bölme yukarıda).
  * V/div: CH1 2 V'ta ±0.77, 500 mV'ta −1 bölmeden ekranın üstüne; CH2 500 mV'ta −2 .. +2;
    5 mV'luk sinüs 5 mV/div'de ±1, 2 mV/div'de (×2.5 katı) ±2.5 bölme.
  * Konum: 20 adım = 20 kod, işaret ve iz birlikte 0.8 bölme kayıyor.
  * CH2 AC: kare işaretin etrafında ±2 bölme (500 mV/div); GND: işarette düz çizgi.
  * Tek kanal: yalnız CH1 200 µs ve 50 ns/div'de (1.00 GSa/s, 4 MHz: periyot 250 px), yalnız CH2
    50 ns/div'de (1 GSa/s) doğru. Çift kanalda 500 MSa/s. Scan (100 ms/div, 2 Hz) değişmedi.

* **Gerçek WiFi dongle** (`HOSTUSB=0cf3:9271`, AR9271): high speed tanıma, `ath9k_htc` firmware
  yüklemesi (kontrol transferleri), HTC (interrupt + bulk uçlar), `wlan0`, `iw scan` 8 BSS.
  Boşta MUSB kesmesi ~1.6/s. Misafir firmware yükledikten sonra aygıtın `bcdDevice`'ı ff.ff
  oluyor; QEMU bırakınca host onu "device firmware changed" ile yeni numarayla yeniden tanıyor.
  Misafir reboot'unda da aynısı oluyor (doğrulandı) ve dahası: PC'nin ath9k_htc'si çalışan
  firmware'in üzerine yeniden yükleyip kilitlenebiliyor, sonraki QEMU açılışı da onu bekleyip
  takılıyor (`qemu-system-arm` D durumunda, `ath9k_hif_usb_disconnect`; kurtarma: dongle'ı
  çıkarıp takmak). **AR9271 ile güvenli kapanış:** QEMU'dan çıkmadan ya da misafiri reboot
  etmeden önce misafirde `rmmod ath9k_htc`. Sürücü çıkarken firmware'e reboot komutu yolluyor,
  firmware ROM'a dönüyor; sonra QEMU'nun sıfırlaması PC'de aynı numarayla temiz bir reset oluyor
  ve PC'nin sürücüsü dongle'ı sorunsuz geri alıyor (doğrulandı). UPK'ları dongle'sız kurmak en
  kolayı (emu-update `reboot -f` yapar).
  TR: `iw reg set TR` sonrası `iw list`: kanal 12-13 20 dBm açık, 14 kapalı.
  RT5370 (`HOSTUSB=148f:5370`): `rt2800usb`, `wlan0`, arayüz açılınca `rt2870.bin`, `iw scan`
  6 BSS; boşta ~42 kesme/s (rt2x00 bağlantı ayarı).

## Eksikler

* **FPGA**: ölçüm yolu yalnızca test sinyali.
  * Tetik yalnızca kenar tipi: diğer tipler (Type menüsü), holdoff ve 0x0a (`0x007c`, anlamı
    bilinmiyor) yok sayılıyor. Histerezisin hangi eşikle kurulduğu tahmin (cihazda doğrulanmadı).
    Auto zaman aşımı (100 ms) tahmin.
  * Ön uç kalibre varsayılıyor: ofset DAC'ı (0x72/0x73) ve ince kazanç (0x40/0x41, 0x44/0x46)
    izi etkilemiyor, yani phoenix'in kalibrasyonu (`cali.dat`) ya da Self Cal burada
    sınanamaz. Bant genişliği yok: BW 20M (büyük olasılıkla 0x7a bit 0/8) yok sayılıyor, hızlı
    tabanlarda kare kenarında phoenix'in sin(x)/x'i salınım çiziyor. AC kuplaj ortalamayı tam
    çıkarıyor (alçak frekans köşesi, eğim yok).
  * FPGA sürümü (oku 10) 0 okunuyor: phoenix o yüzden "eski FPGA" yolundan 0x44/0x46'ya Q15
    kazançla tutarsız bir değer yazıyor (model kullanmıyor). Gerçek sürüm bilinmiyor; kazanç
    tablosu Q15 olduğuna göre büyük olasılıkla `0x40xx`.
  * Kapalı bir kanal tetik kaynağıysa model o kanalı phoenix'in kapalı kanal ayarıyla (10 V/div)
    görür, seviye ulaşılmaz ("AUTO"); gerçek cihazda nasıl olduğu bilinmiyor.
  * Derin bellek (4K'dan büyük: 26/28, 8 MiB halka) ve 13'ün bit 2-4'ü (alt-grup tetik yeri)
    modellenmedi; ölçüm ve decode için gerçek veri yok.
  * Kaynak değişince phoenix yeni kaynağın seviye register'larını seviye düğmesi dönene kadar
    yazmıyor; model register'ı izlediği için o arada eski seviyeyle tetikler (gerçek cihazda da
    böyle olabilir, doğrulanmadı).
  * Roll ile açılışta üst çubuk "0.00Sa/s" gösteriyor (phoenix o durumda 0x0d-0x0f'u yazmıyor;
    gerçek cihazda nasıl göründüğü bilinmiyor).
* **EEPROM** içeriği yok: phoenix kalibrasyonu oradan okuyabildiği için boş bir EEPROM varsayılan
  yapılmadı. Gerçek döküm `EEPROM=<dosya> suniv/run.sh` ile verilir (kopyası
  `build/suniv/eeprom.bin`, `EEPROM=1` o kopyayı yeniden kullanır). Misafirin yazdıkları QEMU
  kapanana kadar bellekte kalır, dosyaya geri yazılmaz: QEMU'nun blok katmanı 256 baytlık bir
  dosyayı 512'ye yuvarlıyor ve at24c onu kabul etmiyor.
* MSP430'un `/dev/msp430` durum okuması (`00 80` yaz + oku) sıfır döner; gerçek içeriği bilinmiyor.
* **USB**: yalnızca host rolü. Cihaz (gadget) rolünde register'lar var ama USB'ye bir şey
  çıkmaz. DMA yok (sunxi sürücüsü de kullanmıyor, PIO). İzokron transfer denenmedi. Hub
  arkasındaki cihazlara QEMU doğrudan adresle ulaşır; split işlemleri ve hub adres register'ları
  (TXHUBADDR/PORT) yok sayılır. Gerçek USB aygıtı `HOSTUSB=` ile yalnız kök porta, tek başına
  takılabilir (high speed aygıt full speed `usb-hub` arkasına giremez).
* QEMU kapatılınca bellek bağlıyken kalır: sonraki takışta "FAT-fs: Volume was not properly
  unmounted" uyarısı normal.
* **BROM/SPL/U-Boot çalıştırılmıyor** (yukarıda anlatıldığı gibi emüle ediliyor).
* SPI-NAND yazması yavaş: emülasyonda 2.4 MB kernel flash'ı yaklaşık 70 sn sürüyor. Bu süre
  cihazdaki hızı göstermez.

## Dosyalar

* `qemu/`: QEMU kaynak ağacına kopyalanan yeni dosyalar (`hw/arm`, `hw/intc`, `hw/misc`,
  `hw/ssi`, `hw/block`, `hw/display`, `hw/input`, `hw/usb`, `include/hw/...`).
* `patches/`: QEMU'nun kendi dosyalarına düzeltmeler.
  * `0001-usb-storage-short-pad.patch`: SCSI cevabı CBW'nin istediğinden kısa olunca usb-storage,
    paketin geri kalanını CBW'nin kalan uzunluğu kadar değil **paketin tamamı** kadar sıfırla
    dolduruyordu. EHCI/xHCI cihaza kalan URB kadar yer verdiği için orada görünmüyor. MUSB ise
    wMaxPacketSize (512) verir: 96 baytlık REQUEST SENSE'e 512 bayt geliyor, Linux `-EOVERFLOW`
    alıp cihazı resetliyordu.
* `apply-overlay.sh <qemu-src>`: dosyaları kopyalar, Kconfig ve meson eklerini yapar
  ("# dsomod: suniv machine" işareti; ek değişince yenilenir), `patches/*.patch`'leri bir kez
  uygular, `configs/devices/arm-softmmu/suniv.mak` yazar (usb-storage, usb-hub dahil).
* `build-qemu.sh`: indirir/açar (`../dl/qemu-11.1.4.tar.xz`), overlay'i uygular, yalnızca
  bu makineyle `arm-softmmu` derler (`--without-default-devices`).
* `run.sh`, `sunivctl.py`: çalıştırma ve betikli kullanım.
