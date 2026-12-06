# WiFi / ağ desteği – inceleme (2026-12-06)

Hedef: ön USB porta **TP-Link TL-WN722N v1 (Atheros AR9271, `ath9k_htc`)** takınca scope ağa bağlansın.
İkinci desteklenen dongle: **Ralink RT5370 (`148f:5370`, `rt2800usb`, firmware `rt2870.bin`)**.
WiFi ayarları USB bellekteki bir metin dosyasından okunup saklansın.

## Bulgular

| Konu | Durum | Kanıt |
|---|---|---|
| Stok kernel'de TCP/IP | **YOK** – `# CONFIG_INET is not set`, `# CONFIG_NETDEVICES is not set`, `# CONFIG_WIRELESS is not set` | Hantek GPL kaynağı `.config`; stok dmesg'de "protocol family 2" yok |
| Modülle eklenebilir mi | **Hayır** – `CONFIG_INET` bool, built-in olmak zorunda → **kernel değişmeli** | |
| Kernel kaynağı | ✔ Hantek GPL paketi `SourceCode.rar` → `linux_220412.tar.gz` (5.2.0-licheepi-nano + `.config`) | `workspace/extracted/sources/` |
| Modern toolchain ile derleme | ✔ gcc 12 ile derlendi (stok 2.97MB, ağ'lı 3.29MB; kernel bölümü 6MB) | `kernel/build.sh stock|net` |
| Hantek kapalı modülleri (FPGA SPI, klavye, usbtmc) | ✔ **ABI uyumlu**: kaynakları stok ve ağ'lı config'e karşı derlenince nesne kodu bit-bit aynı, `struct module` aynı | `kernel/abi_check.sh` |
| vermagic | ✔ `5.2.0-licheepi-nano mod_unload ARMv5` – aynı, MODVERSIONS kapalı | |
| Kablosuz modüller | ✔ derlendi: cfg80211, mac80211, ath9k_htc (+rtl8xxxu, rt2800usb, mt7601u, hwsim), USB-Ethernet (asix, ax88179, r8152, cdc_ether) | `kernel/build/out-net` |
| Userspace | ✔ cihazda hazır: `wpa_supplicant` 2.6 (nl80211, libnl, libcrypto), `wpa_passphrase`, `hostapd`, `iw`, `udhcpc`, `dropbear`, `lighttpd`, `/www` (LXI), mdev'de `wlan[0-9]` kuralı | DSO2C10 dump rootfs |
| Kernel yazma araçları | ✔ cihazda `flash_erase`, `nandwrite`, `nanddump`, `flashcp` | |
| USB denetleyici | MUSB (tek OTG, ön/arka port GPIO mux ile), 5 TX + 5 RX EP (ep0 hariç; 4+4 olan H3 yapılandırması, suniv onu kullanmıyor), 512B FIFO, PIO. QEMU modeli: `emu/suniv` (`allwinner-suniv-musb`). `ath9k_htc` 2 OUT + 2 IN pipe → **sığıyor**. Hız: birkaç Mbit/s beklenir (PIO, 408MHz) | `drivers/usb/musb/sunxi.c` |
| Ön port akımı | **bilinmiyor** – şemada limit görünmüyor; AR9271 TX'te ~250-300mA. Sahada test | |
| phoenix ağ özelliği | TCP portu **dinlemiyor** (emülatörde netstat). SCPI-over-LAN için ileride köprü gerekir | |
| AndrewBCN/Hantek_DSO2x1x_Linux | FEL ile RAM'den açılan ayrı bir Buildroot Linux; NAND'e dokunmuyor, phoenix'ten bahsetmiyor, ağ/WiFi içermiyor | GitHub README |

| Stok mdev hatası | `mdev.conf`'taki `wlan[0-9] … @(/etc/mdev/mount.sh $INTERFACE)` kuralı mount noktası vermeden çağırıyor → her wlan arayüzü için saniyede bir `mount`+`dbus_snd` yapan **sonsuz döngü**. 70-network en üste zararsız bir `wlan[0-9]*` kuralı ekler (kaldırınca birebir geri alınır) | emülatörde `ps`: 4× `mdev net` |
| dropbear 2017.75 | ecdsa / rsa anahtarlar çalışır, **ed25519 desteklenmez** (2020.79'da geldi) | emülatörde test |

## Mimari (uygulandı: mod `70-network`, Faz 1 – emülatörde doğrulandı)

```
USB bellek: dsomod_wifi.txt ─┐
                             ▼  (dsomod watch, USB takılınca)
            /etc/dsomod/wifi.conf  +  /etc/dsomod/wpa_supplicant.conf (PSK hash'li)
            USB'deki dosyadaki şifre silinir → dsomod_wifi.txt.applied
                             │
WiFi dongle takılınca ───────▼  mdev: wlan0 eklendi
   modprobe ath9k_htc (firmware: /lib/firmware/htc_9271-1.4.0.fw)
         rt2800usb (RT5370, firmware: /lib/firmware/rt2870.bin)
   wpa_supplicant -B -D nl80211 -i wlan0 -c /etc/dsomod/wpa_supplicant.conf
   udhcpc -i wlan0 (veya statik IP)
   → dropbear (SSH: admin + parola, root yalnız anahtarla) + dsomod web (tarayıcıdan ekran/panel/renkler)
   + SCPI: TCP 5025 (LAN cihazlarının ham soket protokolü) ve web/SSH üzerinden
   ileride: NTP saat
Menü → "Network": durum, SSID, IP, sinyal; Bağlan/Kes; AP modu
```

`dsomod_wifi.txt` örneği:

```
SSID=MyNetwork
PASSWORD=gizli-sifre
COUNTRY=TR
IP=dhcp              # veya 192.168.1.50/24
#GATEWAY=192.168.1.1
#DNS=1.1.1.1
SSH=1                # ssh admin@<IP>, parola web'inkiyle aynı; authorized_keys varsa root'a kopyalanır
#SSH_PASSWORD=0      # parolayla girişi kapatır (yalnız anahtar)
WEB=1                # web sayfası (http://<scope>/), varsayılan açık
#WEB_PASSWORD=...    # web + SSH parolası, 4+ karakter; verilmezse "admin" (menü → Network)
#WEB_PORT=80
#SCPI_PORT=5025      # ağdan SCPI (ham TCP, PAROLASIZ – LAN cihazlarında olduğu gibi); 0 = kapalı; WEB=1 ister
#MODE=ap             # scope kendi WiFi'ını yayınlar (hostapd), router gerekmez
```

Not: ön port tek; dosyayı önce USB bellekle okut, sonra dongle'ı tak (kullanıcının önerdiği akış). Hub ile ikisi aynı anda da olabilir.

## Kullanım

1. `make upk` (config.mk'de `70-network` var) – mod, ağ kernel'inin modüllerini (`kernel/stage_modules.sh`:
   cfg80211, mac80211, ath9k_htc yığını, rt2800usb yığını, usbnet/asix/ax88179/r8152/cdc_ether),
   açık kaynak AR9271 firmware'ini (`ath9k_htc/htc_9271-1.4.0.fw`) ve RT5370 için Ralink
   firmware'ini (`rt2870.bin`, 8 KB, yalnız ikili; ikisi de linux-firmware'den, lisansları
   `/usr/share/dsomod-net/` içinde) kurar. RT5370'in USB kimliği `CONFIG_RT2800USB_RT53XX=y`
   ile gelir (`kernel/net.config`; seçenek yalnız `rt2800usb.c`'ye ID ekler).
2. USB belleğe `dsomod_wifi.txt` (örnek: `/usr/share/dsomod-net/dsomod_wifi.txt.example`) ve
   istenirse `authorized_keys` (ecdsa/rsa) koy, ön porta tak → ayarlar alınır, dosya `.applied` olur.
3. Belleği çıkar, dongle'ı tak → bağlanır. Durum: menü → Network, ya da USB konsoldan `dsomod-net status`.

Bileşenler:

| Dosya | Görev |
|---|---|
| `/usr/sbin/dsomod-net` | `import`, `daemon`, `stop`, `reconnect`, `enable/disable`, `status` |
| `/etc/init.d/S98network.sh` | açılışta daemon |
| `/etc/dsomod/network.conf` | ayarlar (şifre yok, sadece WPA PSK hash'i; shell olarak *source edilmez*) |
| `/etc/dsomod/ssh/` | kalıcı dropbear host anahtarı (`/etc/dropbear` tmpfs'e bağlı) |
| `/etc/dsomod/web_password` | web sayfasının ve SSH `admin`'in parolası (600, yoksa `admin`) |
| `/etc/passwd`, `/etc/shadow` → `admin` | `dsomod ssh-user`: uid 0, GECOS `dsomod admin`, `$5$` (SHA-256 crypt) hash; kaldırıcı siler |
| `/usr/bin/dsomod web` | web sunucusu (mod 60-dsomod'un ikilisinde; daemon başlatır) |
| `/tmp/dsomod-net/` | `status` (KEY=VALUE, menü okur), `log`, pid'ler, `tick` fifo |
| `/usr/share/dsomod-net/udhcpc.script` | stok script yerine (dbus/avahi yan etkisi yok) |

Davranış: daemon 2 sn'de bir (fifo üzerinde `read -t`, boştayken süreç açmaz) USB'deki ayar
dosyasına, wlan*/eth*/usb* arayüzlerine bakar; dongle takılınca wpa_supplicant (veya AP modunda
hostapd+udhcpd) + udhcpc başlatır, çıkarılınca temizler; ilk IP alınınca dropbear'ı açar
(önce `dsomod ssh-user` ile `admin` hesabını web parolasıyla eşitler; `SSH_PASSWORD=0` ise `-s` ile
yalnız anahtar, o zaman `authorized_keys` şart); aynı anda `dsomod web`'i başlatır. Stok
kernel'de (TCP/IP yok) sadece ayar alır, durum `no-kernel` olur.

## Web arayüzü (`dsomod web`, `src/dsomod/web.c`)

Adres alınınca daemon başlatır (`WEB=0` kapatır), bağlantı gidince durdurur. Tarayıcıda
`http://<scope IP>/`, kullanıcı `admin`, parola `admin` (`WEB_PASSWORD=` ile değişir; menü → Network). Tek süreç, poll döngüsü, ek bağımlılık yok
(SCPI istekleri phoenix'i beklediği için bağlantıyı devralan bir alt süreçte cevaplanır, ekran akmaya devam eder).

* **Üst çubuk:** model, RUN/STOP (tıklayınca değiştirir), tetik durumu, bağlantı.
* **Scope sekmesi:** canlı ekran (`/dev/fb0`, değiştiğinde), yanında F1–F5 / Page / Menu, altında
  Run/Stop, Single, AutoSet, Force, Default, Screenshot, Full screen, dsomod menu. Sağdaki panel:
  * **Panel:** gruplu ön panel tuşları ve 8 knob (⟲ ● ⟳, üzerinde fare tekerleği, klavye: emülatörün
    VNC eşlemesiyle aynı). "dsomod menu" Menu'yü 3,5 sn basılı tutar (HOTKEY).
  * **Settings:** CH1/CH2 (açık, V/div – probe'a göre, offset, kuplaj, probe, 20 MHz, invert), zaman
    tabanı (s/div, konum, Y-T/X-Y/Roll), tetik (sweep, kaynak, kenar, seviye, holdoff), acquire
    (mod, ortalama, bellek). SCPI ile doğrudan ayarlanır, 5 sn'de bir okunur; sayılarda `k m u`
    ekleri geçer (`1.5k`, `200m`). Hata olursa `:SYSTem:ERRor?` mesajı gösterilir.
  * **Measure:** seçilen ölçümler CH1/CH2 tablosu, saniyede bir (aşağıda "Ölçümler").
  * **Generator** (D modelleri): DDS çıkışı, dalga, frekans, genlik, offset, duty, modülasyon.
* **Tam ekran:** "Full screen", ekrana çift tık ya da `Shift+F`: yalnız ekran, siyah zemin, oran
  korunur (monitör/TV için). Fare durunca üstteki çubuk (Run/Stop, Single, AutoSet, Values,
  Screenshot, Exit) gizlenir. "Values" seçili ölçümleri ekranın altında büyük yazar.
  **Kiosk/monitör adresi:** `http://<IP>/?view` doğrudan bu görünümle açılır (`?view&values` ölçüm
  şeridiyle); bir tıklama gerçek tam ekrana geçirir (tarayıcılar tam ekranı yalnız tıklamayla açar).
* **SCPI sekmesi:** komut konsolu: geçmiş (↑↓, tarayıcıda saklanır), `Tab` tamamlama (bu
  firmware'in 519 komutu; kısa biçim de olur: `chan1:sc` → `:CHANnel1:SCALe`), süre, soru işaretsiz
  komuttan sonra otomatik `:SYSTem:ERRor?`, ikili cevaplar (`:WAVeform:DATA:ALL?`) indirme bağlantısı
  olarak, çok satır yapıştırınca satır satır gönderir, log kaydetme, hazır komut grupları.
  Fabrika komutları (`PRIVate:*` – seri no/model/EEPROM, `DDS:CAL:*`) web'den reddedilir.
* **Colors sekmesi:** Tools → Display colors ile aynı ayarlar + istenen renk (renk seçici), önizleme;
  "Save + restart scope" phoenix'i yeniden başlatır (~10 sn, dalga ayarları kalır).
* **Info sekmesi:** model, ağ durumu, SSH, klavye kısayolları.

Nasıl:
* Tuşlar ön panelin evdev düğümüne (`afg3050_kbd`) yazılır (`EV_KEY` 1/0 + `SYN`); phoenix, dsomod
  menüsü ve HOTKEY izleyicisi olayları oradan okur, phoenix'te değişiklik yok. Knob tıkı da 1+0 olarak
  yazılır (input çekirdeği basılmamış tuşun tek başına 0'ını düşürür); phoenix 1'i yok sayar, dsomod
  menüsü knob kodlarında yalnız 0'ı sayar. Kuyruktaki tuşlar 250 ms arayla gider (phoenix ~100 ms
  içindeki ikinci tıkı ve zaman tabanı değişirken gelen girişi düşürüyor).
* Ekran: RGB565 run-length + gzip (sabit Huffman, kendi kodlayıcımız) → kare başına 8–17 KB
  (ham 768 KB, yalnız RLE 80–550 KB). Değişmediyse `204`. Tarayıcı 120 ms'de bir sorar.
  Panel kırmızı ile maviyi ters bağlanmış: bellekteki `0x00ffff` panelde sarı (CH1) görünür. Web
  ekranı kırmızı/maviyi değiştirip panelde görüneni gösterir (`PANEL_RB_SWAP=1`,
  `/etc/dsomod/dsomod.conf`, varsayılan; 0 = düz kanal sırası).
* API (hepsi parola ister; POST'lar ayrıca `X-DSO: 1` başlığı – başka bir sitenin sayfası bunu
  gönderemez): `GET /api/screen?h=<son hash>`, `GET /api/status`, `GET|POST /api/colors`,
  `POST /api/key` (`k=<ad>&n=<adet>&hold=<ms>`, adlar `emu/suniv/README.md` tablosundaki gibi),
  `POST /api/restart`, `POST /api/scpi` (`c=<komut>` → ham cevap), `POST /api/scpi/batch` (gövde:
  satır başına bir komut, en çok 48 → `{"a":[cevap|null,...]}`), `GET /api/meas?m=<CH1 maske>,<CH2
  maske>` (aşağıda). Örnekler: `curl -u admin:admin -H X-DSO:1 -d 'k=tbase%2B&n=2' http://scope/api/key`,
  `curl -u admin:admin -H X-DSO:1 --data-urlencode 'c=*IDN?' http://scope/api/scpi`.
* Güvenlik: HTTP Basic, şifresiz HTTP (yerel ağ için); 5 farklı yanlış parola → o adres 30 sn
  bekler (aynı yanlış parolanın tekrarı sayılmaz: parola değişince açık kalan eski bir sekme onu
  gönderip durur; sayfa 401 alınca kendini yeniler, tarayıcı yeni parolayı sorar). Varsayılan
  admin/admin ağdaki herkese açık demek – değiştirin. Parola `/etc/dsomod/web_password`'da düz metin
  (600) çünkü menüde gösteriliyor; `dsomod_wifi.txt` içindeki `WEB_PASSWORD=` içe aktarılınca USB'den
  silinir.
* SSH aynı kullanıcı/parola: `ssh admin@<IP>`. `admin` root'un ikinci adı (uid 0). Stok `root`'un
  parolası boş (seri konsol parolasız açılıyor) ve dropbear boş parolayı kabul etmez, o yüzden root'a
  dokunulmadı: SSH'de root yalnız anahtarla girer. Araç zincirinde statik `libcrypt` olmadığı için
  hash `passwd.c`'de üretiliyor (`openssl passwd -5` ile birebir aynı çıktığı doğrulandı).
* Emülatörde doğrulandı (USBNET=1, `http://127.0.0.1:8080/`, headless Chrome): ekran, tuş/knob,
  HOTKEY ile dsomod menüsü, renk kaydet + phoenix yeniden başlat, 401/403/204 yolları, SCPI konsolu,
  Settings/Generator, ölçümler, tam ekran ve `?view`.

### SCPI ağdan (`src/dsomod/pscpi.c`, `scpi.c`)

Phoenix SCPI'yi yalnız USB'den çalıştırır: PC takılınca tek USB denetleyicisini cihaz moduna alır
(WiFi dongle'ı ile aynı anda olmaz), `/dev/usb_tmc`'den okuyan bir thread komutları kendi
ayrıştırıcısına (j123b567 scpi-parser) verir. `nograb.so` (yalnız phoenix 20250418, kullandığı her
adresi önce kontrol eder) aynı ayrıştırıcıyı kendi thread'inden çağırır: abstract unix soketi
`@dsomod-scpi`, cevap çıktısı o istemciye. USB'deki gibi her komut phoenix'in olay kilidi altında
çalışır; USB'nin ön panel kilidi ("remote") konmaz, panel çalışmaya devam eder.

* Cihazda: `dsomod scpi '*IDN?' ':CHANnel1:SCALe?'` ya da stdin'den satır satır.
* Web: SCPI sekmesi, `/api/scpi`, `/api/scpi/batch`.
* **TCP 5025** (`dsomod web -s`, `dsomod_wifi.txt` → `SCPI_PORT=`, `0` kapatır): LAN osiloskoplarının
  ham soket protokolü. VISA adresi `TCPIP::<IP>::5025::SOCKET` (pyvisa: `read_termination='\n'`,
  `write_termination='\n'`), ya da düz TCP: komut `\n` ile biter, boş olmayan her cevap `\n` ile
  döner (`;` ile birleşik sorgular tek satır). Aynı anda en çok 8 bağlantı, her biri ayrı bir alt
  süreç (web sunucusu durunca kapanır); phoenix çalışmıyorsa (dsomod menüsü açık) bağlantı kapanır.
  **Parola yok** (her LAN cihazı gibi): ağdaki herkes osiloskopu yönetebilir. Fabrika komutları
  (`PRIVate:*`, `DDS:CAL:*`) tanımsız bir başlıkla değiştirilir: cevap gelmez,
  `:SYSTem:ERRor?` → `-113,"Undefined header..."`. 4096 karakterden uzun satırlar atılır.
  Örnek (Python, kütüphanesiz):
  ```python
  import socket
  s = socket.create_connection(("192.168.1.50", 5025)); f = s.makefile("rb")
  s.sendall(b"*IDN?\n"); print(f.readline())
  s.sendall(b":CHANnel1:SCALe 0.5\n:CHANnel1:SCALe?\n"); print(f.readline())
  ```
  `:WAVeform:DATA:ALL?` Hantek'in paketi: `#9` + 9 hane, ama bu sayı IEEE bloğundaki gibi kalan
  veri değil, **başlık dahil paketin tamamı** (kılavuz 7.1); ilk çağrı 128 baytlık başlık paketi,
  sonrakiler veri.
* Belgelenmemiş ama çalışan: `RUNning ON|OFF|?`, `SINGle`, `AUToset`, `TFORce`, `*RST`.
* Ölçüm adları phoenix'inkiler: `FREQuency PERIod VAVG VMAX VMIN VPP VTOP VMID VBASE VAMP RMS
  OVERshoot PREShoot PERIodRMS PERIodMEAN RTIMe FTIMe PPULses NPULses PDUTy NDUTy ...` (kılavuzdaki
  `VRMS` gibi adlar sessizce frekansa düşer).

**Ölçümler.** Phoenix'in `:MEASure:CHANnel<n>:ITEM? X` sorgusu değer başına ~1 sn sürer ve bu
sürede olay kilidini tutar (ekran ve tuşlar durur): ölçüm kuyruğunu açar, 600 ms uyur, sonra yeni bir
kare gelene kadar 50 ms'de bir yoklar. Ayrıca sorgulanan öğeyi ekranın 4 ölçüm yuvasına ekler.
Web'in Measure paneli bunun yerine `#MEAS` (shim'e özel) kullanır: aynı kuyruktan kareyi kilitsiz
alır (kuyruğun kendi mutex'i var), karedeki 5 kanal × 32 değerin hepsini tek seferde döner
(~0,1–0,2 sn), sorulduğu sürece kuyruk açık kalır (4 sn sorulmazsa kapanır, boşaltılır). Phoenix
yalnız kanal başına bir bit maskesinde açık olan öğeleri hesaplar; `/api/meas?m=` sayfanın gösterdiği
öğelerin bitlerini phoenix'in kendi yaptığı gibi (olay kilidi altında) açar, ekrandaki ölçüm
yuvalarına dokunmaz. Açılan bitler phoenix yeniden başlayana kadar açık kalır (biraz daha hesap).

## Fazlar

0. ✔ **Emülatör (risksiz) – tamamlandı 2026-12-06** (bkz. `emu/README.md`): emu kernel'e cfg80211/mac80211/`mac80211_hwsim` ekle; `hostapd` ile sahte AP kur, `70-network` modunu (dosya okuma, wpa_supplicant, udhcpc, dropbear, menü) uçtan uca test et.
1. ✔ **Kernel paketi – hazır, emülatörde doğrulandı 2026-12-06** (aşağıda "Kernel paketi"). Eski plan: `dso3kb_dsomod_kernel_net.upk` → mevcut kernel bölümünü (`mtd3`) USB'ye ve `/data`'ya yedekle, yeni uImage'ı `flash_erase`+`nandwrite` ile yaz, `nanddump` ile geri okuyup md5 doğrula; uninstall orijinali geri yazar. Kurtarma: FEL + platform-tools `fastboot flash kernel images/uImage`.
2. **Cihaz testi:** TL-WN722N v1, güç, MUSB host kararlılığı, hız, RAM (55MB'ın ne kadarı kalıyor).
3. **Ekstralar:** AP modu, arka USB'den RNDIS/ECM ağ (PC'ye kablo ile ağ), USB-Ethernet adaptörleri, NTP ile saat (RTC yok). (Web'den ekran görüntüsü, HTTP ve TCP 5025 üzerinden SCPI: yapıldı.)

## Kernel paketi (Faz 2)

`make kernel-upk` → `out/dso3kb_dsomod_kernel_net.upk` (ağ kernel'ini yazar) ve
`out/dso3kb_dsomod_kernel_stock.upk` (orijinal kernel'i geri yazar). `make all` bunları **üretmez**.

### Bulgular (neden böyle)

| Konu | Bulgu |
|---|---|
| U-Boot | `bootcmd=spi_nand probe 0 40000000; spi_nand read 80500000 f00000 300000; …; bootm 80500000 - 80c00000` → kernel bölümünün **sadece ilk 3 MiB'ı** okunur, bad block atlanmaz. Env flash'ta ayrıca saklanmıyor (sadece U-Boot'un içinde) |
| Stok kernel | 3.071.480 bayt (gzip), 5.2.0-licheepi-nano #127 2021-04-30 – platform-tools `images/uImage` ile birebir aynı |
| Yeni cihazlar (gerçek DSO2D15 yedeği, 2026-12-06) | Kernel **#156 2024-01-02**, U-Boot 2018.01 **2023-06-12** (bootcmd aynı: 3 MiB okur). #156 = #127 + tek bir SPI NAND kaydı: **GigaDevice GD5F1GQ5UExxG (ID 0x51)**, GD5F1GQ4UExxG kaydının kopyası. Hantek bunu 2023'te eklemiş (#146 2023-06 dump'ında da var, U-Boot 2023'e de "GD5F1GQ" eklenmiş): yeni üretim bu çipi kullanıyor. Diğer her şey #127 ile aynı (dizeler bazında). Yedekte çip ayırt edilemiyor (OOB 128: ya 0xd1 ya 0x51) |
| GPL kaynak (2022) ve Q5 | GPL kaynağında 0x51 **yok** → eski ağ kernel'i ve #127 böyle bir cihazda NAND'i tanımaz, rootfs bağlanmaz: emülatörde `unknown raw ID 00c85100` + `VFS: Unable to mount root` panic. Kurtarma da zor (aşağıda). **Düzeltme:** `kernel/patches/0001-spinand-gigadevice-GD5F1GQ5UExxG.patch` Hantek'in kaydını birebir ekler (+ dmesg'e `GigaDevice device ID 0x..` yazar). `build.sh` yamaları uygular; `mkpkg.sh`, #156'nın bildiği 15 SPI NAND çipinin hepsini ağ kernel'inde arar, biri eksikse paket üretmez |
| Açılış logosu (karlı ekran) | Hantek'in `drm_fb_helper.c` değişikliği, sun4i-drm açılınca kernel'e gömülü bir logoyu framebuffer'a kopyalar (phoenix çizene kadar ekranda kalır). GPL kaynağındaki `drivers/gpu/drm/logo.h` ise boş bir 320x240 dizi (153.600 bayt); kopya 768.000 bayt (800x480 RGB565) olduğundan geri kalanı arkasındaki kernel verisi → ağ kernel'inde açılışta karlı ekran (emülatörde de). **Düzeltme:** `kernel/boot_logo.py` logoyu stok #156'dan (açılmış Image'da 0x6174cc, md5 `12e606b6…`, stok açılış ekranıyla bayt bayt aynı) alıp `logo.h`'yi yazar; yoksa kaynağın 800x480 `logo_hantek.h`'si. `patches/0002-drm-fb-helper-boot-logo-bounds.patch` kopyayı dizinin boyuyla sınırlar, kalanı siyah yapar. uImage +2.9 KB |
| Stok paketin son çaresi | `kernel_stock.upk` önce cihazın kendi kaydettiği kernel'i kullanır; o yoksa pakete gömülü kernel'i. Gömülü kernel artık **#156** (`extracted/dumps/hantek-kernel-156/`); #127 yeni cihazda açılmazdı |
| İlk ağ kernel'i | 3.451.008 bayt (gzip) → **açılmazdı** (U-Boot kesik okur, CRC hatası) |
| Çözüm | `CONFIG_KERNEL_XZ=y` → **2.475.688 bayt** (670 KB pay). Derleme 3 MiB'ı aşarsa `kernel/build.sh` hata verir |
| GPL kaynak ↔ cihaz | Cihaz kernel'i ile GPL derlemesinin dizeleri karşılaştırıldı: tek fark `DMA_SUN4I` + suniv codec (DTB'de düğümleri yok, hiçbir zaman probe olmazlar) → `kernel/device.config` ile kapatıldı |
| Hantek modülleri | `spi-fpga-tn652`, `fpga_i2c_kb`, `usbtmc` yeni config'e karşı birebir aynı derleniyor (`abi_check.sh`); vermagic aynı. `tp-adc.ko` hiç yüklenmiyor (load_fpga_kb.sh'ta yorumda) |
| XZ açıcı | ağ zImage'ı QEMU ARM926'da kendini açtı: RAM'deki kernel derleme `Image`'ı ile %98,2 sayfa aynı (kalan = çalışan kernel'in değiştirdiği veri; gzip'li stok ile aynı oran) |

### Paketin yaptığı (`dsomod kernel flash`, C, `src/dsomod/kflash.c`)

1. Scope uygulamasını durdurur; **USB yoksa reddeder** (yedek oraya yazılır).
2. `/proc/mtd`'de adı `kernel` olan bölümü bulur; 6 MiB, NAND, yazılabilir olmalı.
3. Yeni imaj: uImage magic, başlık+veri CRC, ARM/Linux/kernel/sıkıştırmasız, load=entry=0x80008000, ad `Linux-5.2.0-licheepi-nano…`, **≤ 3 MiB**.
4. U-Boot'un okuduğu 3 MiB'ta bad block varsa **reddeder**.
5. Mevcut kernel geçerli uImage değilse reddeder; zaten aynıysa "already installed".
6. Yedek: `USB/dsomod_backup/kernel/<seri>_<tarih>_kernel.uImage` (her seferinde) ve
   `/data/dsomod/kernel_orig.uImage` (sadece bir kez; çalışan kernel dsomod'unsa – adı `+net` – yazılmaz). Yedekler geri okunup doğrulanır.
7. 3 MiB'ı siler, yazar, **geri okuyup bayt bayt karşılaştırır**, sonra CRC ile bir daha.
8. Hata → bir kez daha dener → yine olmazsa eski kernel'i geri yazar (kod 2). O da olmazsa (kod 3)
   **reboot etmez**, scope uygulamasını geri açar (güncelleme tekrar denenebilsin).
9. Kritik bölümde SIGINT/TERM/HUP/PIPE yok sayılır. Log: USB'de `dsomod_kernel.log`.

### Emülatörde doğrulananlar (nandsim, cihazla aynı bölüm adları/geometri: 2 KB sayfa, 128 KB blok)

* stok kernel (cihaz dump'ı) → ağ kernel paketi: yazıldı; flash içeriği host'taki uImage ile aynı md5,
  3 MiB'ın kalanı 0xFF, iki yedek de stok kernel ile aynı md5
* aynı paket tekrar → "already installed"; `/data` yedeği korunuyor
* stok paket → cihazın kendi yedeğinden geri yazdı, md5 = stok
* bad block (bölüm içi 0xA0000) → reddedildi, flash değişmedi
* silme hatası (weak block) → 2 deneme + geri yükleme denemesi → kod 3, reboot yok, phoenix geri geldi

### suniv emülatöründe doğrulananlar (cihazın kendi kernel'i, DTB'si ve NAND dump'ı; `emu/suniv/README.md`)

Paketler phoenix'in Update adımlarıyla (`emu-update`) kuruldu. USB bellek yerine tmpfs kullanıldı.

* Fabrika dump'ı → `dso3kb_dsomod_kernel_net.upk`:
  * Yedekler USB'ye ve `/etc/dsomod/kernel_orig.uImage`'a yazıldı ve doğrulandı. Dump'ta `/data`
    bağlı değil, bu yüzden yedek `/etc`'ye gidiyor.
  * 24 blok silindi, yazıldı, geri okunup doğrulandı.
  * Reboot'ta emüle U-Boot ağ kernel'ini NAND'den yükledi ve kernel açıldı.
  * Stok `.ko`'lar yüklendi; phoenix ve ön panel çalışıyor.
* `dso3kb_dsomod_kernel_stock.upk`, cihazın kendi yedeğinden geri yazdı. Kernel bölümü fabrika
  dump'ıyla bayt bayt aynı.
* **NAND çipi matrisi (2026-12-06):** gerçek DSO2D15'in tam yedeğinden NAND imajı
  (`cat mtd0..mtd5` = 128 MiB). Kernel bölümüne sırayla her kernel yazıldı. Model çip kimliği
  `-global spi-nand.jedec-id=… -global spi-nand.oob-size=…` ile seçildi.
  Ölçüt: UBIFS bağlandı + `login:`.

  | Çip | Kernel | Sonuç |
  |---|---|---|
  | GD5F1GQ5UExxG (0xc851) | cihazın #156'sı | açıldı |
  | GD5F1GQ5UExxG | #127 (platform-tools) | **panic** (unknown raw ID) |
  | GD5F1GQ5UExxG | ağ kernel'i, yamasız (eski `kernel_net.upk`) | **panic** |
  | GD5F1GQ5UExxG | ağ kernel'i, yamalı | açıldı, `GigaDevice device ID 0x51` |
  | GD5F1GQ4UExxG (0xc8d1) | ağ kernel'i, yamalı / #156 | açıldı |
  | W25N01GV (model varsayılanı) | ağ kernel'i, yamalı | açıldı |
* Ağ kernel'i kuruluyken `dso3kb_dsomod_uninstall.upk`: modlar gidiyor, ağ kernel'i ve
  `/etc/dsomod/kernel*` (orijinal kernel yedeği) **kalıyor**. Ardından stok paketi kernel'i geri
  yazıp `/etc/dsomod`'u tamamen siliyor (hiç mod kurulu değilse).

**Uçtan uca, gerçek USB yığını üzerinden (2026-12-06):** `USB=1 USBNET=1 suniv/run.sh`. Kök
porta bir hub, arkasında USB bellek (1.1) ve QEMU `usb-net` (1.2, CDC ECM) bağlı.

* Fabrika dump'ı → phoenix'in **Utility → Update** menüsünden önce `dso3kb_dsomod_0.1.0.upk`,
  sonra `dso3kb_dsomod_kernel_net.upk` kuruldu. Kernel yedeği belleğe yazıldı ve doğrulandı,
  ağ kernel'i NAND'dan açıldı.
* `cdc_ether` → `usb0`. dsomod-net belleğe konan `dsomod_wifi.txt`'i (`IP=dhcp`, `SSH=1`) ve
  `authorized_keys`'i aldı; DHCP `10.0.2.15`, dropbear açıldı (`STATE=wired`, `SSH=on`).
* Host'tan `ssh -p 2223 root@127.0.0.1` anahtarla girdi; şifreyle giriş reddedildi
  ("Permission denied (publickey)"). 2 MB'lık dosya gidip geri geldi, md5 aynı (4 MB 5.6 sn).
* Bu test MUSB modelinde bir hata buldu: periyodik (interrupt) uç noktalar aralık beklemeden
  işleniyordu. `usb-net`'in hiç NAK dönmeyen bildirim uç noktası saniyede yüz binlerce kesmeye yol
  açıyordu, misafir neredeyse durmuştu. Düzeltildi: kesme hızı ~32/s, açılışta USB tanıma ~2 sn.
* Bilinen davranış: `ssh scope 'komut'` biçiminde (giriş kabuğu yok) dropbear 2017.75'in derleme
  anındaki `PATH=/usr/bin:/bin` geçerli. `ip`, `ifconfig`, `reboot` bulunmaz. Etkileşimli
  oturumda `/etc/profile` PATH'e `/sbin:/usr/sbin`'i ekliyor. Komut verirken tam yol ya da
  `ssh scope '. /etc/profile; ip addr'` kullanın.

**Gerçek WiFi dongle ile (2026-12-06):** `HOSTUSB=0cf3:9271 suniv/run.sh` (TL-WN722N v1, PC'nin
USB'sinden QEMU `usb-host` ile scope'un MUSB portuna). Ağ kernel'i ve 0.1.0 kurulu NAND.

* musb-hdrc dongle'ı high speed tanıdı; `modprobe ath9k_htc` → `htc_9271-1.4.0.fw` (51008 B)
  kontrol transferleriyle yüklendi, "HTC initialized with 33 credits", FW 1.4, `phy0: Atheros
  AR9271 Rev:1`, `wlan0`.
* `iw dev wlan0 scan`: 2.4 GHz'de 8 erişim noktası (-55…-69 dBm). Boşta MUSB kesmesi ~1.6/s.
* Bu test bir paketleme hatası buldu: `cfg80211` kernel'de modül olan `rfkill`'e, `ath9k_htc` ve
  `rt2800usb` de `led-class`'a bağlı, ama ikisi pakette yoktu ("Unknown symbol rfkill_register").
  `stage_modules.sh` bağımlılıkları yalnızca gönderilen modüllere depmod çalıştırarak
  hesaplıyordu; depmod olmayan modülü listeye hiç yazmadığı için kontrol bunu kaçırdı. Artık
  liste tam derlemenin `modules.dep`'inden kapanıyor, `depmod -e -F System.map` çözülemeyen
  sembolde derlemeyi durduruyor. Düzeltmeden önceki 0.1.0 paketiyle (18:13) WiFi yüklenemiyordu.
* `regulatory.db`: 70-network artık wireless-regdb 2026.09.03'ü (Fedora paketi, ISC, `rpm -V`
  temiz) `regulatory.db` + `.p7s` olarak kuruyor. Bu sürüm Chen-Yu Tsai'nin (`wens`) anahtarıyla
  imzalı; Hantek'in 5.2'si yalnızca `sforshee`'ye güveniyordu ("regulatory.db is malformed or
  signature is missing/invalid"). Upstream `net/wireless/certs/wens.hex` (kernel.org; parmak izi
  p7s'deki imzacıyla aynı) `kernel/certs/` altında, `build.sh` kaynak ağacına kopyalıyor.
  cfg80211 modül olduğundan yalnızca `cfg80211.ko` değişti; çekirdek kodu aynı (yalnızca sürüm
  damgası #5 oldu), kernel UPK'sı yeniden yapılmadı. Emülatörde #4 kernel ile: "Loaded X.509 cert
  'wens: …'", `iw reg set TR` → `country TR: DFS-ETSI (2400 - 2483 @ 40), 20 dBm`; AR9271 ile
  `iw list`: kanal 12-13 20 dBm açık, 14 kapalı.
  dsomod-net `COUNTRY=` ayarını wpa_supplicant/hostapd'ye geçiriyor.
* RT5370 (`HOSTUSB=148f:5370`): tanındı ("RT chipset 5390, rev 0502", "RF chipset 5370"),
  `rt2800usb` bağlandı, `wlan0`. `ip link set wlan0 up` ile `rt2870.bin` (sürüm 0.36) yüklendi,
  `iw scan` 6 BSS. Sinyal -85…-97 dBm: aynı dongle PC'de de %9-29 gösteriyor (AR9271 %55-85),
  yani zayıflık dongle'ın kendi küçük anteninden, emülatörden değil. Boşta (arayüz açık, bağlı
  değil) MUSB kesmesi ~42/s: rt2x00'ın saniyelik bağlantı ayarı register okumaları.
* PC tarafında: RT5370 ön portta kendi kendine -71 (EPROTO) ile düştü; arka portta çalıştı.
* **Tuzak (AR9271):** misafir firmware yükledikten sonra QEMU dongle'ı sıfırlarsa (QEMU'dan çıkış
  ya da misafir reboot'u), firmware çalışmaya devam ediyor; PC "device firmware changed" görüp
  kendi ath9k_htc'siyle çalışan firmware'in üzerine yeniden yüklüyor. 18:56'da bu dongle'ı -71
  ile düşürdü (ön port sanılmıştı), 19:14'te PC sürücüsünü "HTC initialized" sonrası D durumunda
  kilitledi; sonraki QEMU açılışı da sürücüyü ayırırken onu bekleyip takıldı. Çözüm: dongle'ı
  çıkarıp takmak (güç kesilince firmware ROM'a döner). Önlem (doğrulandı): QEMU'dan çıkmadan ya da
  misafiri reboot etmeden önce misafirde `rmmod ath9k_htc`; sürücü firmware'i ROM'a döndürüyor,
  sonraki sıfırlama temiz geçiyor. Gerçek scope'ta reboot'ta VBUS kesiliyorsa
  sorun olmaz; ön portun VBUS'unun reboot'ta kesildiği doğrulanmadı.

Emülatörde test **edilemeyen**: gerçek donanımda açılış (saat/DRAM zamanlaması, gerçek SPI-NAND),
ön portun dongle'a yetecek akımı verip vermediği.

### Kurtarma (yeni kernel açılmazsa)

Sadece kernel bölümü değiştiği için tam restore gerekmez, seri/model bilgileri etkilenmez:

1. Ön USB boş, arka USB → PC. Hantek belgesindeki tuşa basılı tutarak aç, 2 sn sonra bırak (ekran karanlık kalır = FEL modu).
   Sürücüler: `resources/community/Hantek DSO2x1x/Firmware/FEL_Fastboot Driver/` (Windows); Linux'ta `sunxi-tools` + `fastboot`.
2. `resources/tools/FlashTools/platform-tools_2D1XX/` içinde:
   ```
   sunxi-fel uboot images/uboot_fb.bin
   fastboot flash kernel images/uImage
   fastboot reboot
   ```
   (`images/uImage` cihazın stok kernel'iyle birebir aynı.) Ya da USB'deki
   `dsomod_backup/kernel/*.uImage` yedeğini `fastboot flash kernel <dosya>` ile yaz.

   **Yeni cihazlarda (kernel #146/#156, U-Boot 2023) dikkat:**
   * platform-tools'un U-Boot'ları (2018.01 2020/2021 ve `uboot_fb.bin` 2020.07) GD5F1GQ5UExxG'yi
     tanımıyor. Cihazda bu çip varsa yukarıdaki FEL + fastboot yolu büyük olasılıkla NAND'i
     açamaz.
   * `images/uImage` (#127) de o çipte açılmaz. Yazılacak kernel cihazın kendi yedeği
     (`mtd3_kernel.bin` / `dsomod_backup/kernel/*.uImage`) ya da #156 olmalı.
   * Bu yüzden böyle bir cihaza yalnız yukarıdaki matristen geçmiş (yamalı) ağ kernel'i
     yazılmalı. Önce cihazın kendi yedeğiyle emülatörde prova et (`emu/suniv/README.md`).
