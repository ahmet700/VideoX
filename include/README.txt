VideoX Studio — Merkezi Çalışma ve Bağımlılık Klasörü (include)
================================================================

VideoX.exe başlatıldığında bu klasörü (include\) otomatik olarak:
  1. Windows DLL arama dizini (SetDllDirectoryW / AddDllDirectory) olarak kaydeder.
  2. Uygulama PATH ortam değişkeninin en başına ekler.
  3. FFmpeg paylaşımlı kütüphanelerini (avutil-*.dll, avcodec-*.dll, avformat-*.dll,
     avfilter-*.dll, avdevice-*.dll, swresample-*.dll, swscale-*.dll) ve
     ffmpeg.exe / ffprobe.exe yürütücülerini öncelikli olarak buradan yükler.
  4. Uygulama ayarlarını (videox_settings.ini) ve bundan sonra eklenecek tüm
     ek kütüphane, DLL, model, filtre veya yardımcı dosyaları bu klasörden okur.

Gerekli FFmpeg DLL Dosyaları (Paylaşımlı / Shared Sürüm):
  - avutil-*.dll
  - avcodec-*.dll
  - avformat-*.dll
  - avfilter-*.dll
  - avdevice-*.dll
  - swresample-*.dll
  - swscale-*.dll
  - ffmpeg.exe  (paylaşımlı / shared)
  - ffprobe.exe (paylaşımlı / shared)
