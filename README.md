# Permainan Snake STM32F411

Tugas Besar Mikroprosesor dan Antarmuka, Kelompok 8, S-1 Teknik Komputer, Universitas Telkom (2026/2027).

Permainan Snake yang berjalan di **Black Pill STM32F411CEU6** dengan layar **LCD TFT ST7735 1.8" (SPI)**. Ada empat tombol arah, tombol KEY bawaan papan, dan buzzer pasif sebagai efek suara.

![Tampilan permainan](docs/preview_tampilan.png)

## Fitur

- **Menu**: pilih level (Easy 200 ms, Normal 140 ms, Hard 90 ms per langkah) dan mode permainan.
- **Mode Klasik**: menabrak dinding berarti kalah.
- **Mode Tembus**: ular yang keluar dari satu sisi muncul di sisi seberang.
- **Makanan biasa** bernilai +1 poin dan muncul acak di sel kosong.
- **Makanan bonus** muncul setiap 5 makanan, bernilai +5 poin, berkedip, dan hilang setelah 5 detik.
- **Tombol KEY (PA0)** untuk mulai, pause/lanjut, dan kembali ke menu.
- **Nada berbeda** untuk mulai, makan, makan bonus, dan game over.
- **High score** disimpan di Flash internal, jadi tidak hilang saat board dimatikan.
- **Arah berbalik 180°** ditolak, supaya ular tidak langsung menabrak dirinya sendiri.

## Perangkat keras

| Komponen | Keterangan |
| --- | --- |
| Black Pill STM32F411CEU6 | Cortex-M4 100 MHz, kristal HSE 25 MHz |
| LCD TFT ST7735 1.8" | 128 × 160, SPI, modul PCB merah, non-touch |
| Push button × 4 | Tombol arah, aktif LOW dengan pull-up internal |
| Tombol KEY | Sudah ada di Black Pill (PA0) |
| Buzzer pasif | Disambung langsung ke pin, tanpa transistor |
| ST-Link V2 | Untuk flash program sekaligus catu daya 3,3 V |

### Pemetaan pin

| Pin STM32 | Terhubung ke | Fungsi |
| --- | --- | --- |
| PA5 | TFT SCK | SPI1 SCK |
| PA7 | TFT SDA | SPI1 MOSI |
| PA4 | TFT CS | Output |
| PB0 | TFT A0/DC | Output |
| PB1 | TFT RESET | Output |
| 3V3 | TFT VCC dan LED | Catu daya dan backlight |
| PB12 | Tombol atas | Input pull-up, EXTI12 |
| PB13 | Tombol bawah | Input pull-up, EXTI13 |
| PB14 | Tombol kiri | Input pull-up, EXTI14 |
| PB15 | Tombol kanan | Input pull-up, EXTI15 |
| PA0 | Tombol KEY (bawaan) | Input pull-up, EXTI0 |
| PA8 | Buzzer kaki + | TIM1_CH1 (PWM) |
| PA9 | Buzzer kaki − | TIM1_CH2 (PWM fase berlawanan) |

SDO/MISO di modul TFT tidak disambung. Semua GND disatukan.

### Skematik

![Skematik](docs/skematik.png)

File KiCad ada di [`hardware/kicad`](hardware/kicad).

## Cara kerja singkat

Konfigurasi dasar (clock 100 MHz, SPI1, GPIO) dibuat lewat STM32CubeMX. Bagian yang menjadi inti materi kuliah ditulis langsung lewat register di dalam blok `USER CODE`:

- **TIM3** menghasilkan tick 1 ms berbasis interrupt (PSC 99, ARR 999). Tick ini dipakai untuk langkah ular, debounce, timer bonus, dan durasi nada.
- **EXTI0 dan EXTI15_10** menangkap penekanan tombol pada falling edge.
- **Debounce** memakai state machine Released → Debouncing → Pressed dengan t_stable 20 ms. Jalur EXTI ditutup sementara selama debouncing supaya pantulan tidak memicu interrupt berulang.
- **TIM1** membangkitkan PWM untuk buzzer, dengan f = 1 MHz / (ARR + 1) dan duty 50 %.
- **Tampilan** digambar per bagian yang berubah saja (tanpa framebuffer), lewat driver SPI berbasis register di `tft.c`.

State machine permainan: `MENU → PLAY ⇄ PAUSE`, `PLAY → GAME_OVER → MENU`.

## Struktur kode

```
Core/
├── Src/
│   ├── main.c   # logika game, timer, interrupt, debounce, buzzer, tampilan
│   └── tft.c    # driver LCD TFT ST7735 / ILI9341 lewat SPI1 (register)
└── Inc/
    └── tft.h    # pilihan modul, orientasi, warna, dan API gambar
docs/            # gambar skematik dan tampilan
hardware/kicad/  # project skematik KiCad
```

## Build dan flash

1. Buat project baru di STM32CubeIDE untuk STM32F411CEUx, lalu atur di CubeMX:
   - **RCC**: HSE Crystal. Clock: HSE 25 MHz → PLL (M = 25, N = 200, P = 2) → SYSCLK 100 MHz, APB1 /2, APB2 /1.
   - **SYS**: Debug Serial Wire.
   - **SPI1**: Transmit Only Master, prescaler 4.
   - **GPIO output**: PA4, PA8, PB0, PB1.
   - **GPIO input pull-up**: PB12, PB13, PB14, PB15.
   - **Jangan aktifkan TIM1, TIM3, atau EXTI di CubeMX**, karena semuanya sudah diatur di kode. Kalau diaktifkan, handler interrupt-nya akan dobel.
2. Generate code, lalu ganti `Core/Src/main.c` dan tambahkan `tft.c` serta `tft.h` dari repo ini.
3. Sambungkan ST-Link V2 ke header SWD (3V3, GND, SWDIO, SWCLK), lalu klik **Run**. Build saja (Ctrl+B) tidak menulis program ke board.

## Pengaturan di kode

| Define | File | Fungsi |
| --- | --- | --- |
| `TFT_CONTROLLER` | `tft.h` | `TFT_ST7735` atau `TFT_ILI9341` |
| `TFT_PORTRAIT` | `tft.h` | `1` portrait 128×160, `0` landscape 160×128 |
| `TFT_MADCTL` | `tft.h` | Arah layar. Kalau gambar terbalik di portrait, ganti `0xC8` jadi `0x08` |
| `BUZZER_DUAL_PIN` | `main.c` | `1` kalau kaki − buzzer ke PA9 (lebih keras), `0` kalau ke GND |
| `HIGHSCORE_FLASH` | `main.c` | `1` menyimpan high score di Flash sektor 7 |

## Kontrol

| Tombol | Menu | Bermain | Pause / Game over |
| --- | --- | --- | --- |
| Atas / bawah | Pilih baris | Belok | – |
| Kiri / kanan | Ganti nilai | Belok | – |
| KEY (PA0) | Mulai | Pause | Lanjut / kembali ke menu |

## Anggota kelompok

- Muhammad Shofwan Raditya (101032400091)
- Deo Prima Listiono (101032400015)
- Raditputra Aryasina (101032400247)
- Diaul Nazriel Akbar (101032430030)

Dosen: Medina D. Nastiti, S.Kom., M.Kom.
