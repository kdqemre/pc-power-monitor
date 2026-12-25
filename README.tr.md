# PC Güç İzleme

[English](README.md) | **Türkçe**

PC Güç İzleme, bilgisayarınızın güç tüketimini ölçen ve anlık/geçmiş istatistikleri GNOME üst çubuğunda tutan yerel **C++20** GNU/Linux uygulamasıdır. Üst çubuktaki şimşek simgesine tıklayarak canlı bileşen dağılımı, günlük/haftalık/aylık enerji toplamları, maliyet ve grafikler içeren GTK4 panelini açabilirsiniz.

> Masaüstü arayüzü şu an Türkçe; dokümantasyon İngilizce ve Türkçe olarak hazırlanmıştır.
>
> Ubuntu 24.04, GNOME 46 (X11), Intel Core i9-12900KS ve NVIDIA GeForce RTX 4090 üzerinde geliştirilip test edilmiştir. Diğer dağıtımlar ve masaüstü ortamları küçük uyarlamalar gerektirebilir.

## Ekran Görüntüsü

![PC Güç İzleme paneli](docs/screenshots/dashboard.png)

*Panel: anlık güç, bileşen dağılımı, günlük/haftalık/aylık toplamlar, 24 saat ve 14 günlük grafikler.*

## Özellikler

- Üst çubukta anlık toplam güç ve bileşen dağılımı (`⚡ 180 W`)
- GTK4 + libadwaita paneli: anlık güç, bileşen ayrıntıları, günlük/haftalık/aylık kWh, maliyet, 24 saat ve 14 gün grafikleri
- Intel RAPL ile **ölçülen** işlemci gücü ve NVIDIA NVML ile **ölçülen** ekran kartı gücü
- **Tahmin** edilen RAM, NVMe ve anakart/fan gücü; arayüzde açıkça etiketlenir
- Yapılandırılabilir elektrik tarifesi (₺/kWh) ve tahmin katsayıları
- Yerel SQLite geçmişi (1 saniyelik örnekleme, 400 gün saklama); telemetri ve ağ erişimi yok
- Systemd entegrasyonu: açılışta root RAPL yardımcısı, grafik oturumda kullanıcı daemon/tray servisi
- Kurulabilir Debian paketi (`.deb`) ve eski kullanıcı kurulumundan otomatik geçiş
- Yerel ikili: GTK4, Cairo grafikleri, doğrudan GDBus StatusNotifierItem + DBusMenu, `dlopen` NVML

## Güç kaynakları

| Bileşen | Kaynak | Etiket |
|---|---|---|
| İşlemci | Intel RAPL paket gücü (`package-0`, en fazla 3 sn eski) | Ölçüm |
| İşlemci (yedek) | `idle + (PL1 − idle) × (yük/100)^1,15` | Tahmin |
| Ekran kartı | NVIDIA NVML `power.draw` (GPU 0) | Ölçüm |
| RAM | DIMM sayısı × (2,2 W + 3,0 W × bellek kullanımı) | Tahmin |
| NVMe | Sürücü başına: 1,5 W + 3,5 W × min(1, MB/s ÷ 1000) | Tahmin |
| Anakart + fanlar | 14 W + 6 W + işlemci gücünün %10'u (VRM kaybı) | Tahmin |

Toplam, bu bileşenlerin toplamıdır. PSU verim kaybı, monitör, USB çevre birimleri ve priz tüketimi **dahil değildir**. RAM, NVMe ve anakart/fan gücü model tahminidir; çünkü çoğu tüketici donanımı bu bileşenler için standart Linux güç telemetrisi sunmaz. Arayüz her değeri *Ölçüm* veya *Tahmin* olarak etiketler. Varsayılan katsayılar `config.json` içindeki `estimates` altındadır.

## Gereksinimler

- systemd kullanan Linux x86_64
- Üst çubuk simgesi için `ubuntu-appindicators` (veya başka bir StatusNotifierItem sunucusu) ile GNOME Shell
- GTK4, libadwaita, Cairo, GLib/GIO, SQLite3, JSON-GLib
- Ekran kartı ölçümü için NVIDIA sürücüsü (`libnvidia-ml.so.1`); CPU RAPL erişimi paketteki root yardımcısıyla sağlanır
- Derleme araçları: `g++` (C++20), `cmake`, `pkg-config` ve aşağıdaki geliştirme paketleri

```bash
sudo apt install g++ cmake pkg-config dpkg libgtk-4-dev libadwaita-1-dev \
     libglib2.0-dev libcairo2-dev libsqlite3-dev libjson-glib-dev
```

## Derleme

```bash
git clone https://github.com/kdqemre/pc-power-monitor.git
cd pc-power-monitor
./scripts/build.sh
./build/pc-power-tests
```

Çıktılar:

- `build/pc-power` — daemon, panel, CLI
- `build/pc-power-rapl-helper` — root RAPL okuyucusu
- `build/pc-power-tests` — C++ birim testleri

Geliştirme paketleri eksikse `scripts/build.sh` gerekli `apt install` komutunu yazar.

## Kurulum

### Debian/Ubuntu paketi (önerilen)

Önceden derlenmiş paketi [GitHub Releases](https://github.com/kdqemre/pc-power-monitor/releases/tag/v2.0.0-4) sayfasından indirin:

```bash
curl -LO https://github.com/kdqemre/pc-power-monitor/releases/download/v2.0.0-4/pc-power-monitor_2.0.0-4_amd64.deb
sudo apt install ./pc-power-monitor_2.0.0-4_amd64.deb
systemctl --user daemon-reload
pc-power start
```

Veya paketi kaynaktan üretin:

```bash
./scripts/build-deb.sh
sudo apt install ./dist/pc-power-monitor_2.0.0-4_amd64.deb
systemctl --user daemon-reload
pc-power start
```

`sudo` kendi Linux hesabınızın parolasını ister; yazarken ekranda karakter görünmez.

Kurulumdan sonra:

- **Açılışta:** `pc-power-rapl.service` sistem servisi olarak otomatik başlar.
- **Grafik oturum açılışında:** `pc-power-monitor.service`, global kullanıcı birimi (`/etc/systemd/user/graphical-session.target.wants/`) ve yedek olarak `/etc/xdg/autostart/pc-power-monitor.desktop` üzerinden otomatik başlar.
- **Kurulumdan hemen sonra:** mevcut oturumda bir kez `pc-power start` çalıştırın veya oturumu kapatıp açın. Sonraki açılışlarda ek işlem gerekmez.
- **Eski kurulumdan geçiş:** paket maintainer betikleri önceki root RAPL kurulumunu devralır; düzenli kullanıcıların eski `~/.config/systemd/user/pc-power-monitor.service`, `~/.local/bin/pc-power`, masaüstü girdisi ve uygulama dosyalarını temizlerken `~/.local/share/pc-power-monitor/data` geçmişini korur.

Paket yolları: `/usr/bin/pc-power`, `/usr/lib/pc-power-monitor/`, `/usr/lib/systemd/{system,user}/`, `/etc/systemd/*/*.wants/`, `/etc/xdg/autostart/`, `/usr/share/applications/`, `/usr/share/doc/pc-power-monitor/`.

Ayar ve geçmişi koruyarak kaldırma:

```bash
sudo apt remove pc-power-monitor
```

### Elle kurulum

Elle kurulum `~/.local` altına kurar ve kullanıcı systemd birimi kullanır. `.deb` kurulumuyla aynı makinede karıştırmayın.

```bash
./scripts/install.sh
sudo ~/.local/share/pc-power-monitor/scripts/install-rapl-helper.sh
```

İkinci komut `sudo` isteyen tek adımdır; C++ RAPL yardımcısını kurar ve açılışta başlatır. Her iki yöntem de sonraki oturum açılışlarında otomatik başlar. Veri `~/.local/share/pc-power-monitor/data/power.db`, ayarlar `~/.config/pc-power-monitor/config.json` altında tutulur.

## Kullanım

| Komut | Amaç |
|---|---|
| `pc-power status` | Anlık özeti ve bugün/hafta/ay toplamlarını yazar |
| `pc-power dashboard` | İstatistik panelini açar |
| `pc-power dashboard --settings` | Panel/ayar penceresini açar; açıksa mevcut örneğe iletir |
| `pc-power start` / `stop` / `restart` | Kullanıcı systemd servisini yönetir |
| `pc-power version` | Sürümü yazar |

Üst çubuk simgesi:

- **Sol tık:** anlık toplam, bileşen satırları, bugün/hafta/ay toplamları, **Ayrıntılı İstatistikler…**, **Ayarlar…** ve **Çıkış** menüsünü açar.
- Şimşek simgesinin yanındaki etiket canlı toplam watt değerini gösterir (`panel_show_watts` ile kapatılabilir).
- İstatistik/ayar seçildiğinde panel ayrı süreçte açılır; panel `state.json` dosyasını her saniye okur ve `Canlı`, `Gecikmeli` veya `Servis kapalı` durumunu gösterir.
- Temiz çıkış daemon'ı durdurur; `pc-power start` yeniden başlatır.

## Yapılandırma

`~/.config/pc-power-monitor/config.json` (paneldeki Ayarlar penceresinden de düzenlenebilir):

```json
{
  "tariff_try_per_kwh": 0.0,
  "panel_show_watts": true,
  "estimates": {
    "cpu_idle_w": 10.0,
    "cpu_default_pl1_w": 100.0,
    "ram_idle_w_per_dimm": 2.2,
    "ram_load_w_per_dimm": 3.0,
    "nvme_idle_w": 1.5,
    "nvme_active_extra_w": 3.5,
    "nvme_active_throughput_mbps": 1000.0,
    "board_base_w": 14.0,
    "fans_w": 6.0,
    "vrm_loss_ratio": 0.10
  }
}
```

- `tariff_try_per_kwh`: kWh başına TL cinsinden elektrik fiyatı; `0` maliyeti kapatır.
- Bilinmeyen alanlar yok sayılır; geçersiz/negatif değerler varsayılana döner; bozuk JSON ezilmez.
- Daemon dosyayı izler ve değişen ayarları yaklaşık bir saniye içinde yeniden yükler.

## Veri ve doğruluk

- 1 saniyelik örnekleme; enerji `W × dt / 3600` Wh olarak SQLite (`WAL`) içindeki yerel dakika kovasına eklenir.
- Zaman farkı monotonik saatten alınır; 10 saniyeden uzun boşluklar tahmin edilmez, atlanır.
- Gün sınırı yerel gece yarısı; hafta Pazartesi başlar; toplamlar enerji, aktif süre ortalaması, zirve güç ve tarife girilmişse maliyeti içerir.
- Günlük/aylık toplamlar, son 24 saat (saatlik ortalamalar) ve son 14 gün (günlük enerji) `minute_buckets` üzerinden hesaplanır.
- 400 günden eski kovalar budanır. Kurulum öncesi geçmiş doldurulmaz.
- Çalışma zamanı durumu `$XDG_RUNTIME_DIR/pc-power-monitor/state.json` dosyasına atomik yazılır; `daemon.lock` tek toplayıcıyı garanti eder.
- Tazelik etiketleri: ≤ 3,5 sn **Canlı**, ≤ 20 sn **Gecikmeli**, sonrası **Servis kapalı**.
- Tüm veriler yerelde kalır; analitik, hesap veya ağ çağrısı yoktur.

## Proje düzeni

| Yol | İçerik |
|---|---|
| `src/common.*` | Yollar, atomik dosyalar, Türkçe sayı/tarih biçimlendirme, dönem sınırları, log |
| `src/config.*`, `src/json_util.*` | Doğrulanan JSON yapılandırması |
| `src/sensors.*` | RAPL/sysfs, NVML, `/proc/stat`, meminfo, NVMe modeli, güç örnekleyici |
| `src/storage.*` | SQLite şeması, dakika kovaları, dönem toplamları, seriler, budama |
| `src/metrics.*`, `src/presentation.*` | Anlık metrikler, durum serileştirme, menü/etiket sunumu |
| `src/icon.*`, `src/indicator.*` | Cairo şimşek simgesi, GDBus üzerinden StatusNotifierItem + DBusMenu |
| `src/daemon.*` | Ana döngü, örnekleme, ayar izleme, durum yazma, panel başlatma |
| `src/dashboard.*` | GTK4/libadwaita panel, ayar penceresi, Cairo grafikler |
| `src/rapl_core.*`, `src/rapl_helper_main.cpp` | Root RAPL yardımcısı |
| `src/cli.*`, `src/main.cpp` | Komut satırı girişi |
| `tests/` | Kendi kendine yeten C++ test altyapısı ve birim testleri |
| `scripts/` | Derleme, `.deb` paketleme, elle kurulum, RAPL yardımcı kurulumu |
| `desktop/`, `systemd/` | Masaüstü girdisi ve servis birimi şablonları |
| `packaging/` | Debian maintainer betikleri, paket birimleri, XDG autostart girdisi |

## Testler

```bash
./build/pc-power-tests
# veya:
ctest --test-dir build --output-on-failure
```

Test paketi biçimlendirme ve dönem sınırları, ayar doğrulama, sensör formülleri ve RAPL tazeliği, NVMe/RAM modelleri, SQLite upsert/dönem/seri/saklama, metrikler ve `state.json` gidiş-dönüşü, menü/simge sunumu, RAPL yardımcı davranışı ve daemon tik/ayar/yenileme/kilit davranışını kapsar (**63 test, 541 kontrol**).

## Sorun giderme

```bash
systemctl --user status pc-power-monitor.service
journalctl --user -u pc-power-monitor.service -n 50 --no-pager
pc-power status
gnome-extensions info ubuntu-appindicators@ubuntu.com
sudo journalctl -u pc-power-rapl.service -n 50 --no-pager
```

- **Üst çubuk simgesi yok:** kullanıcı servisinin etkin olduğundan, `ubuntu-appindicators` eklentisinin açık olduğundan ve günlükte SNI kaydının bulunduğundan emin olun.
- **CPU *Tahmin* görünüyor:** root RAPL yardımcısı çalışmıyor veya `/run/pc-power-monitor/rapl.json` eski/okunamıyor olabilir. `systemctl status pc-power-rapl.service` komutuna bakın.
- **Panel “Servis kapalı” diyor:** `pc-power start` çalıştırın ve kullanıcı günlüğünü kontrol edin.
- **Servis yeniden başlarken panel kapanıyor:** panelin açık kalması beklenir (`KillMode=process`); systemd “left-over process … Ignoring” bilgilendirmesi yazabilir.
- **Paket kurulumundan sonra elle kurulum:** eski kullanıcı dosyalarını silin veya `.deb` kurulumunun otomatik geçişini kullanın; iki kurulumu etkin tutmayın.

## Lisans

[MIT](LICENSE) © 2026 Emre Öztürk.

Hata bildirimleri, öneriler ve katkılar için [GitHub](https://github.com/kdqemre/pc-power-monitor) üzerinden issue/PR açabilirsiniz.
