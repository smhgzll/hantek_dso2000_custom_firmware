# Hantek DSO2x1x – custom firmware çalışma alanı

Hedef cihaz: **Hantek DSO2C10 / 2C15 / 2D10 / 2D15** (firmware ailesi `dso3kb`).

| | |
|---|---|
| SoC | Allwinner **F1C100s / F1C200s** ("suniv") |
| CPU | **ARM926EJ-S**, ARMv5TEJ, tek çekirdek, VFP yok (soft-float, EABI5) |
| Saat | stok CPU 408 MHz (PLL_CPU N=16), DDR 312 MHz (PLL_DDR N=12) |
| RAM | 64 MB SIP DDR (kullanılabilir ~55 MB) |
| Flash | 128 MB SPI-NAND (W25N01GV / GD5F1GQ5), UBI/UBIFS |
| Ekran | 800x480 RGB, `/dev/fb0` (sun4i-drm), 16 bpp |
| Kernel | Linux 5.2.0-licheepi-nano (Buildroot 2017.02, gcc 5.4) |
| Userspace | glibc 2.23, busybox, gpg 1.4.21, `phoenix` (Hantek GUI), FPGA (SPI) |
| Tuşlar | FPGA → i2c (`fpga_i2c_kb.ko`, input "afg3050_kbd" → `/dev/input/event0`) |

## Klasörler

Proje kökü:

```
hantek_dso_custom_firmware/
├── workspace/          ★ bu klasör: araçlar, çıkarılmış referans, custom_fw
├── dsomod_backup/      cihazın tam yedeği (seri no + kalibrasyon içerir – paylaşmayın)
├── gallery/            proje fotoğrafları
└── resources/          indirilmiş üçüncü taraf malzeme (salt okunur girdi)
    ├── docs/           ★ bilgi: hardware/ (DSO2D10 şeması, blok görselleri, seri konsol),
    │                   manuals/ (kullanım + SCPI kılavuzu), datasheets/ (F1C200s, W25N01GV),
    │                   device_logs/ (stok cihazdan dmesg, /proc, phoenix strace)
    ├── firmware/       OficialFirmware (20250418 taban + 20240326 FPGA 3209), NewFirmware (20250509 4PDA)
    ├── community/      "Hantek DSO2x1x" topluluk paketi: tüm resmi sürümler, platform-tools,
    │                   FEL sürücüleri, GPL kaynakları, NAND dump'ları, kurtarma araçları; Mods
    ├── tools/          FlashTools (Hantek'in PhoenixSuit + platform-tools_2D1XX kurtarma aracı)
    └── logos/          açılış logoları (RGB565 .bin + .png)
```

`workspace/`:

```
workspace/
├── tools/                  host araçları
│   ├── upk_extract.sh      .upk → package/   (gpg "dso3000c" → tar.gz → dso3kb.upk.tar)
│   ├── upk_build.sh        package/ → .upk   (resmi paketlerle aynı GPG paket yapısı)
│   ├── extract_all.sh      tüm resmi firmware + mod UPK'lerini extracted/ altına açar
│   ├── extract_dumps.sh    128MB NAND dump'larını MTD bölümlerine ayırır, UBIFS açar (container içinde)
│   └── psf2h.py            konsol fontu → C header (dsomod menü fontu)
├── toolchain/Containerfile podman imajı "dsomod-env": arm-linux-gnueabi gcc, qemu, ubi_reader, mtd-utils
├── extracted/              (üretilen, salt okunur referans)
│   ├── official/<tarih>/   37 resmi güncelleme (20201118 … 20250418, usb_fix)
│   ├── mods/<mod>/         topluluk modları (DavidAlfa / EEVblog), zip'liler dahil
│   └── dumps/
│       ├── DSO2C10_DUMP_ORIGINAL/parts/   boot,cache,dtb,kernel,rootfs,data .bin + *_fs/ (açılmış)
│       ├── DSO2XXX_GD5F1GQ5UEYIG/parts/   (rootfs UBI'si bozuk: LEB 321 – sadece ham bölümler)
│       ├── platform-tools/                2022.10.28 rootfs/cache/data, uImage, dtb(+dts)
│       └── filesystem_20210416_FW3000/    EEVblog dosya sistemi kopyası
└── custom_fw/              ★ bizim firmware projemiz – bkz. custom_fw/README.md
```

Hızlı başlangıç:

```bash
cd workspace
tools/extract_all.sh                         # resmi + mod UPK'leri aç (tekrar çalıştırılabilir)
podman run --rm -v "$PWD/..":/proj:Z -w /proj/workspace dsomod-env tools/extract_dumps.sh
cd custom_fw && make                         # dsomod + 3 UPK → custom_fw/out/
cd emu && make run                           # QEMU'da boot (VNC 127.0.0.1:5900)
```

## Firmware sürümleri hakkında notlar

* **20250418** (`resources/firmware/OficialFirmware/`) – en güncel resmi paket. Yalnızca `phoenix`, `libanolis`,
  kaynaklar, yardım, font ve FPGA bitstream'i (20240326 ile aynı, FW 3209) günceller.
  `custom_fw` bunu taban olarak kullanır.
* **20250509** (4PDA) – normal bir güncelleme değil, birinin cihazından alınmış **tam `/dso` yedeği**
  (`backup.tar.gz`, `rm -rf /dso/app …` yapıp geri açıyor). İçindeki `phoenix` 20250418'den farklı
  (Haziran 2025 tarihli). Taban olarak **kullanılmamalı** (başkasının kalibrasyon/model dosyalarını taşır);
  `mkpkg.sh` bu tür paketleri reddeder. İnceleme için: `extracted/official/20250509/backup_contents/`.
* Güncelleyici akışı: Utility → Update → `.upk` → `/dso/var/run/package/` → `Manifest.xml`
  içindeki `<cmd>`'ler (`do_update.sh`). Topluluk modları kendileri `reboot -f` yapar
  ("updater'ın update sonrası factory reset'ini önlemek için").

## Kaynaklar

* EEVblog – Hacking the DSO2X1X: https://www.eevblog.com/forum/testgear/hacking-the-dso2x1x/
* EEVblog – firmware updates FAQ: https://www.eevblog.com/forum/testgear/hantek-dso2x1x-firmware-updates-and-best-use-practices/
* F1C100s/F1C200s datasheet ve user manual: `resources/docs/datasheets/`
