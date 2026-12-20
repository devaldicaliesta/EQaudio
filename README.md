# EQaudio

Equalizer untuk seluruh suara Windows, diatur lewat dial seperti tuner hi-fi lama. Bekerja di mesin suara Windows (APO), sama seperti Equalizer APO, jadi Spotify, YouTube, game, dan film ikut berubah tanpa kabel audio virtual.

[Unduh versi terbaru](https://github.com/devaldicaliesta/EQaudio/releases/latest) untuk Windows 10 (1809 ke atas) dan Windows 11, 64-bit. [Read this in English](#english).

![Jendela EQaudio dengan preset Mewah](docs/eqaudio-dark.png)

## Cara pakai

1. Unduh `EQaudio-1.1.0-setup.exe` lalu pasang.
2. Buka EQaudio, pilih perangkat suara, klik **Pasang di ...**. Windows meminta izin dan suara berhenti beberapa detik. Tidak perlu restart.
3. Pilih preset, atau geser Megah, Hangat, Vokal, Detail, dan Udara.

Setiap perangkat menyimpan pengaturannya sendiri, jadi speaker, IEM, dan headphone Bluetooth bisa berbeda.

### Kalau Windows memblokir

Versi ini belum punya tanda tangan digital berbayar, jadi Windows belum mengenalnya.

- **SmartScreen** ("Windows protected your PC"): klik *More info*, lalu *Run anyway*.
- **Smart App Control** aktif: EQaudio tidak bisa jalan, dan tidak ada pengecualian per aplikasi. Cek di *Windows Security > App & browser control > Smart App Control*. Mematikannya menurunkan perlindungan seluruh laptop, jadi pertimbangkan dulu. Equalizer APO tetap bisa dipakai.

Installer dibuat terbuka oleh GitHub Actions dari kode di repo ini. Cocokkan dengan `SHA256SUMS.txt`, atau jalankan `gh attestation verify EQaudio-1.1.0-setup.exe --repo devaldicaliesta/EQaudio`.

## Yang bisa dilakukan

- Lima pengatur rasa dengan nama sehari-hari, masing-masing tepat di bawah daerah frekuensinya
- Titik presisi: klik dua kali pada dial, seret, putar roda mouse untuk lebar
- Koreksi headphone dari ribuan hasil ukur [AutoEq](https://github.com/jaakkopasanen/AutoEq)
- **Dengar tanpa EQ** dengan kenyaringan yang disamakan, supaya telinga menilai warna suara dan bukan volume
- Impor file Equalizer APO dan AutoEq, atau ambil langsung pengaturan Equalizer APO yang terpasang
- Spektrum langsung, undo dan redo, preset sendiri, tema gelap dan terang, bahasa Indonesia dan Inggris

## Preset

| Preset | Cocok untuk | Karakter |
| --- | --- | --- |
| Mewah | Sehari-hari | Bass penuh, treble berkilau, bagian tajam sedikit diredam |
| Mewah lembut | Mendengar lama | Seperti Mewah, lebih halus di telinga |
| Hangat | Lagu santai | Bass tengah tebal, treble lembut |
| Vokal jernih | Penyanyi, podcast musik | Suara orang maju ke depan |
| Bass dalam | Lagu yang bertumpu pada bass | Sub-bass +6 dB, vokal tidak ikut tebal |
| Lapang | Headphone dan IEM | Udara lebih terbuka, kanal kiri dan kanan sedikit berbaur |
| Pop, Rock, EDM dan hip-hop, Akustik dan jazz | Jenis musiknya | Pop menonjolkan bass dan vokal, Rock menonjolkan gitar, EDM menonjolkan sub-bass dan hentakan, Akustik menonjolkan badan alat musik dan petikan |
| Film, Game, Podcast, Malam hari | Kegiatannya | Dialog jelas, langkah kaki terdengar, suara bersih dari dengung, bass ditahan |
| Speaker laptop | Speaker kecil | Bass yang tidak sanggup dikeluarkan speaker dipotong, sisanya diperjelas |

Kurvanya dirancang dan diperiksa dengan perhitungan, jadi anggap titik awal. Hasil di telinga tergantung headphone. Untuk hasil terbaik, pilih preset dulu, lalu **Cari headphone saya** supaya kekurangan headphone ikut dikoreksi.

Semua preset juga tersedia sebagai file di folder [presets](presets) untuk Equalizer APO: buka Configuration Editor, tambahkan *Include configuration file*, lalu pilih filenya. Crossfeed, limiter, dan treble presisi hanya ada di EQaudio.

## Dibanding Equalizer APO

| | EQaudio | Equalizer APO |
| --- | --- | --- |
| Treble tinggi | Bisa mengikuti bentuk filter analog sampai 20 kHz | Filter digital biasa, menyempit di dekat 20 kHz |
| Cegah suara pecah | Volume awal otomatis dan limiter 1,5 ms | Preamp diatur sendiri |
| Pasang ke perangkat | Tanpa restart Windows | Umumnya perlu restart |
| Plugin VST, convolution, skrip | Tidak ada | Ada |
| Mikrofon | Tidak | Ya |
| Umur proyek | Baru | Matang, dipakai bertahun-tahun |

Untuk +6 dB di 12 kHz (Q 0,7 pada 48 kHz), filter analog memberi +5,10 dB di 16 kHz. Filter digital biasa memberi +3,61 dB, treble presisi EQaudio +4,73 dB.

Equalizer APO tetap pilihan tepat kalau butuh VST atau convolution. Keduanya bisa terpasang bersamaan, tetapi hanya satu yang aktif di tiap perangkat.

## Perlu diketahui

- EQ tidak menyentuh aplikasi yang memakai WASAPI Exclusive atau ASIO, karena aplikasi itu tidak memakai mesin suara Windows.
- Agar Windows mau memuat efek tanpa sertifikat Microsoft, installer menyetel `DisableProtectedAudioDG`, sama seperti Equalizer APO. Nilai lama dikembalikan saat dilepas.
- Setelan perangkat dicadangkan sebelum diubah dan dikembalikan saat EQ dilepas atau aplikasi dihapus.
- EQaudio tidak mengirim data. Internet dipakai hanya saat mencari headphone atau memeriksa versi baru.

## Menghapus

Buka *Settings > Apps > Installed apps > EQaudio > Uninstall*. Preset tetap disimpan kecuali kamu memilih menghapusnya.

<a id="english"></a>

## English

EQaudio is a system-wide equalizer for Windows 10 (1809 or later) and Windows 11, 64-bit. It runs inside the Windows audio engine as an Audio Processing Object, the same technology as Equalizer APO, so every app that plays through Windows is affected.

1. Download the setup from [Releases](https://github.com/devaldicaliesta/EQaudio/releases/latest) and install it.
2. Open EQaudio, choose a sound device and press **Install on ...**. Sound stops for a few seconds. No restart is needed.
3. Pick a preset or move the five tone sliders. Double-click the dial for precise points.

![EQaudio in the light theme with the Clear vocals preset](docs/eqaudio-light.png)

The app follows the Windows language and can be switched under *Import and more*.

**If Windows blocks it:** this build is not code signed yet. With SmartScreen, choose *More info*, then *Run anyway*. If Smart App Control is on, EQaudio cannot run and Windows offers no exception for a single app. Turning Smart App Control off lowers protection for the whole PC, so weigh that first.

**Limits:** no VST plugins, convolution, scripting or microphone processing. WASAPI Exclusive and ASIO apps bypass the equalizer. The installer sets `DisableProtectedAudioDG`, as Equalizer APO does, and restores the old value on removal.

## Membangun sendiri / Building

Visual Studio 2022 (C++), CMake 3.24+, Inno Setup 6, Node 22+.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
$env:ENGINE_TESTS = "$pwd\build\Release\engine_tests.exe"; node --test tests/ui/model.test.mjs
& "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe" installer\eqaudio.iss
```

| Folder | Isi / Contents |
| --- | --- |
| `engine` | Filter, limiter, crossfeed, parser (portable C++20) |
| `apo` | Audio Processing Object loaded by Windows |
| `shared`, `ctl` | Installing the effect on a device and restoring it |
| `app` | Window, WebView2 host, spectrum |
| `ui` | Interface (HTML, CSS, JavaScript, no framework) |
| `tests` | Engine, interface, real sound through Windows, installer |

Setiap perubahan diuji dengan suara sungguhan di Windows Server 2022: nada dimainkan lewat kartu suara virtual, direkam, lalu dibandingkan dengan kurva yang dihitung.

## Lisensi / License

[MIT](LICENSE), ImDev. Font [Saira](https://github.com/Omnibus-Type/Saira) memakai SIL Open Font License. Data headphone dari proyek [AutoEq](https://github.com/jaakkopasanen/AutoEq) (MIT). EQaudio ditulis dari awal dan tidak memuat kode Equalizer APO.
