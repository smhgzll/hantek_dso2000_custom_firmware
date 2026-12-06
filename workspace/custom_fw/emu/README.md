# dsomod emülatörü (QEMU)

Upstream QEMU'da Allwinner F1C100s/suniv makinesi **yok**. Ama CPU çekirdeği aynı olan
**`versatilepb` (ARM926EJ-S)** makinesi var. Cihazın kendi ARMv5 EABI userspace'i
(glibc 2.23, busybox, phoenix, dsomod) burada değiştirilmeden çalışır:

| Cihaz | Emülatör |
|---|---|
| F1C100s, ARM926EJ-S | versatilepb, `-cpu arm926` |
| Linux 5.2 licheepi | Linux 6.6 LTS (`versatile_defconfig` + `kernel.config`) |
| SPI-NAND UBIFS rootfs/cache/data | `build/rootfs.ext4` (gerçek DSO2C10 flash dump'ından) |
| sun4i-drm 800x480 fb0 | PL110 CLCD → fb0 (VNC'den görünür) |
| FPGA klavye (event0) | PS/2 klavye (VNC) → event* |
| USB bellek `/mnt/udisk` | 2. SCSI disk `build/usb.img` (FAT32, `../out/*.upk` içinde), mdev otomatik bağlar |
| FPGA / ADC / SPI / EEPROM | **yok** – phoenix GUI açılır ama ölçüm yapamaz, overclock register'ları simüle |
| ekran 800x480 | PL110 800x600 (phoenix üstteki 800x480'i kullanır) |

## Kullanım

```bash
make            # kernel (ilk sefer ~140MB indirir, birkaç dk) + disk imajları
make run        # ttyAMA1 root kabuğu bu terminalde, ekran VNC 127.0.0.1:5900, çıkış: Ctrl-A X
                # kernel konsolu + phoenix çıktısı (FPGA GPIO hataları) → build/console.log
make usb        # ../out/*.upk değişince sanal USB'yi yenile
make fresh      # rootfs'i dump'tan sıfırdan kur (kurulu modlar gider)
```

Emülatörde firmware kurulumunu denemek (phoenix'in Update menüsünün yaptığının aynısı):

```sh
emu-update /mnt/udisk/dso3kb_dsomod_backup.upk     # yedek → /mnt/udisk/dsomod_backup/
emu-update /mnt/udisk/dso3kb_dsomod_0.1.0.upk      # kurulum, sonra reboot
dsomod menu --no-stop                              # menü (VNC'de; ok tuşları, Enter, Esc)
dsomod oc status
```

Betikli kullanım (CI / otomatik test):

```bash
./run.sh --headless                 # arka planda (podman container "dsomod-emu")
podman exec dsomod-emu python3 emuctl.py login
podman exec dsomod-emu python3 emuctl.py sh 'dsomod info'
podman exec dsomod-emu python3 emuctl.py key down ret
podman exec dsomod-emu python3 emuctl.py screenshot build/shot.png
make stop
```

Not: Gerçek SoC'nin kendisi (F1C200s: INTC, CCU, SPI-NAND, LCD, watchdog) artık ayrı bir QEMU
makinesi olarak da var: **`suniv/README.md`** (`make suniv-qemu`, `make suniv-run`). Orada cihazın
kendi kerneli ve NAND dump'ı değişmeden açılıyor; kernel bölümüne yazan işler (net kernel,
`dsomod kernel`) önce orada denenir. Ön panel (tuşlar, knob'lar) de orada
modelli; dsomod menüsü ve HOTKEY gerçek panel sürücüsüyle denenebilir. USB OTG de modelli:
`USB=1` ile `build/usb.img` bellek olarak takılır, stok kernelin MUSB sürücüsü onu `/mnt/udisk`'e
bağlar ve UPK'lar phoenix'in kendi Utility → Update menüsünden kurulur (kurulum, yedek, kaldırma ve
kernel paketleri gerçek NAND'de denendi). Aynı `build/usb.img`'yi iki emülatörde aynı anda
kullanmayın. Sanal WiFi (mac80211_hwsim) ve TCP/IP testleri için bu versatilepb emülatörü
kullanılmaya devam ediyor (stok kernelde TCP/IP yok, gerçek WiFi dongle'ı emüle edilemiyor).

## Doğrulanmış senaryolar (2026-12-06)

* Stok sistem (DSO2C10 dump) boot → phoenix GUI açılıyor
* `dso3kb_dsomod_backup.upk` → USB'ye tam yedek (EEPROM hariç: emülatörde i2c yok)
* `dso3kb_dsomod_0.1.0.upk` → resmi 20250418 + 4 mod kurulumu, reboot, servisler çalışıyor
* USB `dsomod_menu` tetikleyici → menü; Overclock apply/save; Tools → logs; Exit → phoenix geri geliyor
* OC failsafe: OC açıkken stabil olmadan reboot → sonraki boot'ta OC otomatik kapandı
* `dso3kb_dsomod_uninstall.upk` → tüm modlar temizlendi
* HOTKEY + nograb.so (2026-12-06): phoenix'e tuş gittikten sonra Esc'yi 3,5 sn basılı tutmak
  (PC klavyesinde kod 1 = Esc) menüyü açtı; PC alt bilgisi, Overclock ekranı, Exit → reboot;
  phoenix çalışırken `dsomod keytest` tuşları görüyor
* **70-network (mac80211_hwsim ile sanal WiFi, SMC91C111 = sanal USB-Ethernet):**
  * USB'deki `dsomod_wifi.txt` (CRLF, yorumlar) → ayarlar kaydedildi, PSK host'ta hesaplananla aynı,
    USB'deki şifre silindi → `.applied`; hatalı dosya → `.failed`, mevcut ayarlar korunuyor
  * "dongle takma" (`modprobe mac80211_hwsim radios=2`) → wlan0 WPA2 ile sahte AP'ye bağlandı, DHCP
  * dongle çıkar/tak → temizlik + yeniden bağlanma; menüden Network OFF/ON
  * AP modu: scope 192.168.4.1'de WPA2 AP, istemci 192.168.4.100 aldı, durum `CLIENTS=1`
  * kablolu DHCP + dropbear: host'tan `ssh -p 2222 root@127.0.0.1` ecdsa anahtarla girdi,
    şifreyle giriş reddedildi (ed25519 anahtar dropbear 2017.75'te desteklenmiyor)
  * boşta CPU: dsomod-net ~%0.9 (ilk sürüm %26'ydı), date/bmp2png daemon'ları birkaç tick
  * uninstall → mdev.conf birebir eski hali, modüller/firmware silindi

Ağ testleri için kısayollar: emülatör `NET=1` (varsayılan) ile SMC91C111 + QEMU user-net açar,
guest'in 22 portu host'ta 127.0.0.1:2222. `USB_EXTRA=<dizin> ./mkimages.sh usb` ile sanal USB'ye
test dosyaları (örn. `dsomod_wifi.txt`, `authorized_keys`) konur.
