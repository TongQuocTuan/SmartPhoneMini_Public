# SMARTPHONEMINI

Copyright (c) 2026 Xuan.NHT. GPL-3.0 (xem `LICENSE`); phan mem ben thu ba: `THIRD_PARTY_NOTICES.txt`.

## Tieng Viet

He dieu hanh "dien thoai mini" cho ESP32-S3 (ESP-IDF + LVGL 9): man khoa, trung tam dieu khien,
man hinh chinh, Dong ho / Bao thuc, Lich, Ghi chu, Ve, May tinh, Thoi tiet, Tep, Don dep, Nhac,
cac tro choi co san, chay game Java J2ME (.jar tu the nho), Tro ly (xiaozhi), YouTube (can may chu tren PC).

**Bo mach:** ES3C28P (ESP32-S3 N16R8, man ILI9341 240x320, cam ung FT6336, codec ES8311, khe the nho).

**Build va nap** (ESP-IDF 5.4.x):

```
idf.py set-target esp32s3      # chi lan dau
idf.py build
idf.py -p COM6 flash monitor   # doi COM6 thanh cong cua ban
```

Game J2ME: chep file .jar vao the nho, mo app Tep va bam vao file de cai.

YouTube: tren may tinh (Windows) bam dup `YouTubeServer/START.bat` (tu cai Python, yt-dlp, ffmpeg),
giu cua so mo; dien thoai cung mang Wi-Fi se tu tim thay may tinh.
Thu vien J2ME (`components/nano_j2me`) la ban build san (.a) tu nano_j2me (MIT) da sua doi.

## English

A "mini phone" OS for the ESP32-S3 (ESP-IDF + LVGL 9): lock screen, control center, home screen,
clock/alarm, calendar, notes, sketch, calculator, weather, files, cleaner, music, built-in games,
a J2ME runner (.jar from the SD card), an assistant (xiaozhi) and YouTube (needs a PC server).

**Board:** ES3C28P (ESP32-S3 N16R8, ILI9341 240x320, FT6336 touch, ES8311 codec, SD slot).

**Build and flash** (ESP-IDF 5.4.x):

```
idf.py set-target esp32s3      # first time only
idf.py build
idf.py -p COM6 flash monitor   # use your serial port
```

J2ME games: copy a .jar to the SD card, open Files and tap it to install.

YouTube: on a Windows PC double-click `YouTubeServer/START.bat` (installs Python, yt-dlp, ffmpeg)
and keep it open; the phone finds the PC on the same Wi-Fi.
`components/nano_j2me` is a prebuilt (.a) modified build of nano_j2me (MIT).
