# dsomod – Hantek DSO2x1x custom firmware

Resmi Hantek güncellemesi (taban) + seçilmiş topluluk modları + kendi aracımız **dsomod**
(Overclock ve Tools ekranları), tek bir `.upk` güncelleme paketi olarak.

```
custom_fw/
├── config.mk          FW_VERSION, BASE_FW (resmi taban), MODS (dahil edilecek modlar)
├── Makefile           make / make upk / make backup / make uninstall / make emu / make shell
├── mods/NN-isim/      her mod: mod.conf, rootfs/ (cihazda / altına kopyalanır),
│                      preinstall.sh, install.sh, uninstall.sh (opsiyonel, cihazda source edilir)
├── src/dsomod/        C kaynak: menü (fb + evdev), overclock, eeprom, watcher
├── templates/         do_update.sh şablonları (install / uninstall / backup)
├── scripts/mkpkg.sh   paket dizinini kurar → tools/upk_build.sh → doğrulama (round-trip)
├── emu/               QEMU versatilepb emülatörü (bkz. emu/README.md)
├── build/             (üretilen)
└── out/               ★ çıktı: dso3kb_dsomod_<ver>.upk, dso3kb_dsomod_backup.upk, dso3kb_dsomod_uninstall.upk
```

## Derleme

Gereken: `podman` (ilk `make` "dsomod-env" imajını kurar), `gpg`.

```bash
make            # hepsi
make dsomod     # sadece cihaz aracı (statik armv5te, ~550KB)
make shell      # container içinde kabuk
```

## Paketler

| Dosya | Ne yapar |
|---|---|
| `dso3kb_dsomod_backup.upk` | **Önce bunu çalıştırın.** Stok cihazda çalışır, hiçbir şey değiştirmez. USB'ye tam sistem yedeği alır: tüm MTD bölümleri (ham), `/`, `/dso`, `/cache`, `/data` tar.gz, EEPROM (model/seri/kalibrasyon), sistem bilgisi, MD5SUMS. ~250MB boş alan ister, birkaç dakika sürer. Çıktı: `USB:/dsomod_backup/<seri>_<tarih>_full/` |
| `dso3kb_dsomod_<ver>.upk` | 1) resmi `BASE_FW` güncellemesini **kendi orijinal do_update.sh'ı ile** uygular, 2) önceki sürümde olup artık olmayan modları kaldırır, 3) `MODS`'u kurar, 4) `/etc/dsomod/version` yazar, reboot. Kurulum logu ekranda görünür, ayrıca `USB:/dsomod_install.log`. |
| `dso3kb_dsomod_uninstall.upk` | Tüm dsomod modlarını kaldırır (resmi firmware kalır). |

## Modlar (varsayılan: config.mk → MODS)

| Mod | Varsayılan | Kaynak |
|---|---|---|
| 10-usb-console | ✔ | DavidAlfa – USB CDC-ACM root konsolu (inittab artık ezilmiyor, satır ekleniyor) |
| 20-bmp2png | ✔ | DavidAlfa – USB'deki ekran görüntülerini PNG'ye çevirir (daemon yeniden yazıldı: boştayken süreç açmıyor) |
| 30-date-daemon | ✔ | DavidAlfa – RTC yokken tarihi korur (USB'de `date` dosyası ile ayar; daemon yeniden yazıldı: 5 sn'de 3-4 `date` süreci ve dakikada bir dmesg mesajı yok) |
| 35-factory-reset-daemon | – | DavidAlfa – 3x hızlı güç kesme → UI ayarlarını sıfırla |
| 40-small-english-font | – | DavidAlfa – küçük İngilizce font (eski FW'den, önce test edin) |
| 60-dsomod | ✔ | bizim menü: Overclock + Tools (ekran renkleri dahil) + Network + System info |
| 70-network | ✔ | bizim: WiFi (TL-WN722N v1 / AR9271, RT5370) + USB-Ethernet + SSH + **web arayüzü** (tarayıcıdan canlı ekran, ön panel, renkler), ayarlar USB'deki `dsomod_wifi.txt`'den. **Ağ kernel'i olmadan sadece ayarları saklar** (stok kernel'de TCP/IP yok) – bkz. `docs/NETWORK.md` |

Yeni mod eklemek: `mods/NN-isim/` oluşturun, `config.mk` → `MODS`'a ekleyin, `make upk`.

## dsomod menüsü

Açma yolları (phoenix durdurulur, çıkışta reboot – `EXIT_ACTION=restart` ile phoenix yeniden başlatılır):
* USB'nin köküne **`dsomod_menu`** adında boş bir dosya koyup takmak (2 sn içinde açılır, dosya `dsomod_menu.used` olur)
* USB konsoldan: `dsomod menu`
* Ön panelden: **Menu tuşunu 3 sn basılı tutmak** (`/etc/dsomod/dsomod.conf` → `HOTKEY=1`,
  `HOTKEY_HOLD_MS=3000`; `HOTKEY=0` kapatır). Menü açılınca tuş bırakılana kadar bekler, basılı
  tutulan tuş menüde iş yapmaz. Phoenix ilk tuştan sonra tuş takımını kendine alır (EVIOCGRAB);
  60-dsomod bunu `/usr/lib/dsomod/nograb.so` ile engeller (`/dso/app/app`'e phoenix'i `LD_PRELOAD`
  ile başlatan iki satır ekler, kaldırıcı siler). Not: `dsomod.conf` yalnızca ilk kurulumda
  yazılır; eski bir kurulumun üstüne kurulursa eski `HOTKEY=0` kalır, elle `1` yapın.

Ön panelle kullanım (kodlar suniv emülatöründe, gerçek `fpga_i2c_kb.ko` ve phoenix'in kendi yardım
ekranlarıyla bulundu; `emu/suniv/README.md`):
**V0 knob** seçim, **yatay konum (H-POS) knob'u** değer değiştirme, **V0'a basmak** giriş,
**Menu** (menüyü kapatan) tuşu geri. `dsomod.conf` → `PANEL_*` ile değiştirilebilir; `KEY_*`
PC/USB klavyeler içindir. Kodları cihazda görmek: `dsomod keytest 60` (shim'siz eski kurulumda
`--stop` ekleyin: phoenix'i test süresince durdurur, yoksa olaylar görünmez).

### Overclock
* CPU: 408 (stok) → 456 … 648 … 720 MHz; DDR: 312 (stok) → 336 … 408 MHz. `f = 24 MHz × (N+1)`.
* PLL'ler N bir adım değiştirilerek, her adımda lock beklenerek ayarlanır (DavidAlfa oc_manager mantığı, C'ye taşındı).
* **Apply now** – sadece şimdilik, kaydedilmez (kilitlenirse güç kapat-aç yeter).
* **Save + enable at boot** – `/etc/dsomod/oc.conf`; açılışta `BOOT_DELAY` (30 sn) sonra uygulanır.
* **Failsafe:** OC uygulandıktan sonra `STABLE_SECS` (120 sn) dolmadan sistem çökerse/kapanırsa
  bir sonraki açılışta OC otomatik kapatılır. Ayrıca USB kökünde `DISABLE_OC` dosyası varsa uygulanmaz.
* Gerçek suniv donanımı değilse (QEMU) register'lar **simüle edilir** – versatilepb'de 0x01C20000 RAM'dir.
* Topluluğun eski overclock modu (S99overclock.sh) kurulumda kaldırılır, ikisi aynı anda çalışmamalı.

### Tools
* Full system backup → USB (yukarıdaki backup paketiyle aynı betik: `/usr/share/dsomod/backup.sh full`)
* Logs + system info → USB (hızlı)
* USB serial console ON/OFF
* Reset scope UI settings (`/data/setup/last.pho`, `/dso/etc/aslf/*`)
* Display colors (aşağıda)
* Reboot

### Display colors (Tools içinde)
CH1 / CH2 / Math iz rengi, ızgara ve arka plan: H-POS knob'u ile hazır renkler arasında gezilir
(`stock` = phoenix'in kendi rengi), sağda canlı önizleme vardır. **Save** `/etc/dsomod/colors.conf`'u
yazar; phoenix renkleri açılışta okuduğu için menüden çıkınca (reboot / restart) görünür.
Konsoldan: `dsomod colors`, `dsomod colors set CH1 ff8000` (anahtarlar `CH1 CH2 MATH GRID BG`,
değer `RRGGBB` ya da `stock`), `dsomod colors reset`.
Değerler panelde görünen renktir. Panel kırmızı/maviyi ters bağlanmış olduğundan dsomod, menüyü
çizerken, renkleri phoenix'e verirken ve web ekranında ikisini değiştirir (`PANEL_RB_SWAP=1`,
`/etc/dsomod/dsomod.conf`).

Renkleri phoenix'in içinde `nograb.so` uygular (`src/dsomod/phook.c`); yalnızca phoenix
20250418'de çalışır, başka sürümde dokunduğu kodu tanımaz ve hiçbir şeyi değiştirmez:
* kanal rengi: phoenix'in "kanal → renk" fonksiyonunun iki kopyası (0x71d78 izler, 0x71ef8
  etiketler) kontrol edilip `chn_color()`'a yönlendirilir. Tetik seviyesi yazısı da bu rengi alır.
* kanal resimleri (alttaki `1 DC` / `2 DC` kutuları, soldaki konum ve tetik işaretleri, menü
  öğeleri): phoenix bunları hem `res/drawable/*.ico` dosyalarından hem `res_drawable.bin`'den
  yükler. İkisi de yüklenirken bellekte yeniden boyanır (stok tonun ±30°'si yeni renge, parlaklık
  korunur). Diskte kopya yoktur.
* ızgara: her yeni dalga alanına `anolis_wave_plot_set_grid_color`. Phoenix'in grid parlaklık
  ayarı rengi ölçeklemeye devam eder.
* arka plan: dalga alanının arka plan resmindeki (siyah + ızgara) siyah pikseller boyanır.
  Ekranın üst/alt çubukları siyah kalır.

### Network
Sağda canlı durum (bağlantı, SSID, IP, sinyal, kablolu, SSH, web adresi ve parolası). Network ON/OFF
(kalıcı), Reconnect, USB'den `dsomod_wifi.txt` içe aktarma, log. Kurulum ve dosya formatı:
`docs/NETWORK.md`.

### Ağdan erişim
Kullanıcı **`admin`**, parola **`admin`** (web ve SSH aynı; `dsomod_wifi.txt` → `WEB_PASSWORD=` ile
değiştirin, menü → Network gösterir).
* **SSH:** `ssh admin@<IP>`. `root` yalnız anahtarla (USB'de `dsomod_wifi.txt`'nin yanındaki
  `authorized_keys`); `SSH_PASSWORD=0` parolayla girişi kapatır.
* **Web:** `http://<IP>/` – canlı ekran, ön panelin tüm tuşları ve knob'ları, Run/Stop/Single/AutoSet,
  ayar paneli (kanallar, zaman tabanı, tetik, acquire, sinyal üreteci), canlı ölçüm tablosu,
  **SCPI konsolu**, **tam ekran** (monitör/TV için; `http://<IP>/?view` doğrudan tam ekran görünümü,
  `?view&values` altta büyük ölçüm değerleriyle), ekran görüntüsü, renk ayarı, dsomod menüsü.
  Ayrıntı: `docs/NETWORK.md` → "Web arayüzü".
* **SCPI:** USB'deki komutların aynısı, ağdan: **TCP 5025** (LAN cihazlarının ham soket protokolü,
  VISA `TCPIP::<IP>::5025::SOCKET`; parolasız, `SCPI_PORT=0` kapatır), web'in SCPI sekmesi ya da SSH'de
  `dsomod scpi '*IDN?'` (yalnız phoenix 20250418; `docs/NETWORK.md` → "SCPI ağdan").

## Ağ kernel'i (opsiyonel, ayrı paket)
`make kernel-upk` → `dso3kb_dsomod_kernel_net.upk` / `dso3kb_dsomod_kernel_stock.upk`. Kernel bölümünü
yazar – önce `docs/NETWORK.md` → "Kernel paketi" ve "Kurtarma" bölümlerini okuyun.
`dso3kb_dsomod_uninstall.upk` kernel'e dokunmaz: ağ kernel'i kuruluysa yerinde kalır ve orijinal
kernel yedeği (`/etc/dsomod/kernel_orig.uImage`) korunur. Orijinal kernel'e dönmek için
`dso3kb_dsomod_kernel_stock.upk`. Paketlerin hepsi suniv emülatöründe cihazın kendi NAND
dump'ı üzerinde denendi (`emu/suniv/README.md`).

## Geri dönüş / kurtarma

1. Mod sorunu → `dso3kb_dsomod_uninstall.upk`.
2. Overclock ile açılmıyor → USB'ye `DISABLE_OC` koyun; ya da failsafe zaten kapatır.
3. Sistem açılmıyor → FEL + platform-tools (`resources/tools/FlashTools/`), sonra yedekteki `fs_*.tar.gz` / EEPROM.
   Ham `mtdX_*.bin` dosyalarından boot/dtb/kernel fastboot ile yazılabilir; UBI bölümleri (cache/rootfs/data)
   ham olarak geri yazılmamalı, tar.gz'lerden dönülmeli.
