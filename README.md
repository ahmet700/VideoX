# VideoX Studio

**VideoX Studio**, C++17 ve yerel Windows (Win32) arayüzü ile geliştirilmiş, **FFmpeg** tabanlı hızlı, çok pencereli ve donanım hızlandırmalı bir video işleme uygulamasıdır.

## Modüller (Her Modül Ayrı Bağımsız Pencerede)

1. **Video Bölme (Splitter)**
   - Aralık kesme (Başlangıç – Bitiş), eşit süreli parçalara bölme ve eşit sayıda (N) parçaya bölme
   - Kayıpsız anında kesim (`-c copy`) veya NVIDIA NVENC destekli kare hassas kesim (`-forced-idr 1`)
2. **Video Birleştirme (Merger)**
   - Çoklu video seçimi, sürükle-bırak ve sıra düzenleme (`▲` / `▼`)
   - Otomatik uyumluluk denetimi: aynı formatlarda kayıpsız anında birleştirme (`concat` demuxer), farklı çözünürlük/codec/ses formatlarında otomatik normalize eden **Uyumlu Birleştirme (`filter_complex`)**
3. **Video Dönüştürme (Converter)**
   - **Formatlar:** MP4, MKV, MOV, AVI, WEBM, 2-aşamalı paletli GIF ve ses çıkarma (MP3, WAV, M4A)
   - Kayıpsız konteyner dönüşümü (Remux), H.264 / H.265 (CPU & NVIDIA NVENC GPU), VP9, çözünürlük, FPS, CRF kalite ve ses ayarları
4. **Video Kalite İyileştirme (Enhancer)**
   - Tek tıkla hazır profiller (Genel Kalite Artırma, 1080p Netleştirme, Gece/Kumlu Video Kurtarma, Eski Kamera/VHS Restorasyonu, Canlı Sinematik)
   - `1080p / 2K / 4K / 2x` Lanczos yükseltme, Contrast Adaptive Sharpening (`cas`), 3D/gece gürültü giderme (`hqdn3d` / `atadenoise` / `nlmeans`), bantlanma giderme (`deband`), sarsıntı azaltma (`deshake`), `bwdif` deinterlace, renk/kontrast ayarı (`eq` + `colorbalance`), ses gürültü temizleme & EBU R128 dengeleme (`afftdn` + `loudnorm`)
   - Uzun videolarda hızlı kontrol için **5 sn Önizleme** modu

## Teknik Özellikler

- **Tek parça yerel `.exe`:** Statik olarak derlenir, harici C++/MinGW DLL gerektirmez.
- **Akıcı arayüz:** Tüm FFmpeg/FFprobe işlemleri arka planda çalışır; gerçek zamanlı ilerleme çubuğu (`-progress pipe:1`), hız (`x`), canlı işlem günlüğü ve anında iptal (Windows Job Object ile kalıntı bırakmadan sonlandırma) sunar.
- **Tam Unicode desteği:** Türkçe karakterli (`ğ, ü, ş, ı, İ, ö, ç`), boşluklu ve kesme işaretli dosya yollarıyla sorunsuz çalışır.
- **Otomatik NVIDIA NVENC algılama:** Sistemde destekli NVIDIA GPU varsa H.264 ve HEVC donanım hızlandırmasını otomatik etkinleştirir.

## Gereksinimler ve `include\` Klasörü

- **Merkezi Bağımlılık Klasörü (`include\`):**
  `VideoX.exe` başlatıldığında yanındaki `include\` klasörünü otomatik olarak Windows DLL arama dizini (`SetDllDirectoryW` / `AddDllDirectory`) ve `PATH` önceliği olarak kaydeder.
  - FFmpeg paylaşımlı (Shared) DLL dosyaları (`avcodec-*.dll`, `avdevice-*.dll`, `avfilter-*.dll`, `avformat-*.dll`, `avutil-*.dll`, `swresample-*.dll`, `swscale-*.dll`) ile `ffmpeg.exe` / `ffprobe.exe` doğrudan `include\` klasöründen yüklenip çalıştırılır.
  - Uygulama ayarları (`include\videox_settings.ini`) ve projeye sonradan eklenecek tüm ek DLL, model veya yardımcı dosyalar da merkezi olarak `include\` klasöründe tutulur.
- **Sistem:** Windows 10/11 (64-bit).
- **Derlemek için:** MinGW-w64 / WinLibs GCC (`g++` ve `windres`).

## Derleme

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

Derleme sonucunda proje kök dizininde bağımsız `VideoX.exe` dosyası oluşturulur.

## Proje Yapısı

```text
├── src/
│   ├── main.cpp             # Uygulama giriş noktası (DPI awareness & mesaj döngüsü)
│   ├── common.h             # Ortak yardımcılar, Unicode dönüşümü ve zaman ayrıştırma
│   ├── ffmpeg_engine.h/.cpp # FFprobe analizi, NVENC testi, komut üreticileri ve süreç yöneticisi
│   ├── ui_helpers.h/.cpp    # Win32 Form tema, DPI ölçekleme, vektör ikonlar ve modern dosya diyalogları
│   ├── main_window.h/.cpp   # Ana kontrol merkezi (4 modül kartı)
│   ├── split_window.h/.cpp  # Video Bölme penceresi
│   ├── merge_window.h/.cpp  # Video Birleştirme penceresi
│   ├── convert_window.h/.cpp# Video Dönüştürme penceresi
│   └── enhance_window.h/.cpp# Video Kalite İyileştirme penceresi
├── include/
│   ├── README.txt           # Merkezi çalışma & DLL klasörü açıklaması
│   └── (FFmpeg DLL'leri, paylaşımlı ffmpeg.exe/ffprobe.exe ve tüm ek çalışma dosyaları)
├── resources/
│   ├── app.manifest         # ComCtl32 v6 Visual Styles, PerMonitorV2 DPI ve UTF-8
│   ├── app.rc               # İkon, manifest ve sürüm bilgisi
│   └── videox.ico           # Çoklu çözünürlüklü uygulama ikonu
├── tests/
│   └── engine_test.cpp      # 33 maddelik uçtan uca FFmpeg DLL motor testi
└── build.ps1                # Tek komutla derleme betiği
```
