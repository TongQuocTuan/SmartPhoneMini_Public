# SMARTPHONEMINI

**Tiếng Việt** · [English](#english)

> [!NOTE]
> **Dự án đang ở giai đoạn thử nghiệm (mới phát triển khoảng 1 tuần), chưa phải sản phẩm thương mại.** Các tính năng như chơi game,
> xem video, bản đồ và trợ lý có thể còn giật lag hoặc chưa được như bạn kỳ vọng. Mình sẽ cập nhật dần,
> bạn hãy theo dõi các bản mới để có trải nghiệm hoàn thiện nhất. Cảm ơn các bạn đã ủng hộ!

Hệ điều hành "điện thoại mini" cho ESP32-S3 (ESP-IDF + LVGL 9), chạy trên mạch **ES3C28P**
(ESP32-S3 N16R8, màn ILI9341 240x320, cảm ứng FT6336, codec ES8311, khe thẻ nhớ).

**Nạp firmware ngay trên trình duyệt, không cần cài gì:** https://xuandz231.github.io/smartphonemini-flasher/

**Hướng dẫn sử dụng:** [docs/HUONG_DAN.md](docs/HUONG_DAN.md)

## Phiên bản hiện tại

| Bản | Phiên bản | Ghi chú |
|---|---|---|
| Rút gọn | 1.0.1 | Ổn định, mã nguồn mở (xem bảng bên dưới) |
| Đầy đủ | 1.0.1 | Bản đầu tiên, sẽ **cập nhật dần** |

Tình trạng của bản đầy đủ 1.0.1:

- **Bản đồ** dùng OpenStreetMap và **cần mạng**. Những khu đã xem được lưu vào thẻ nhớ nên xem lại được khi offline.
  Chưa có tải trước bản đồ cả vùng, và bộ nhớ đệm bản đồ chưa có giới hạn dung lượng.
- **Tìm địa điểm và chỉ đường** dùng máy chủ công cộng miễn phí (Nominatim, Valhalla), nên luôn cần mạng và
  có thể chậm khi máy chủ đông.
- **Gemini:** mỗi người tự lấy khoá API miễn phí rồi nhập qua *Cài đặt > Cấu hình qua web*.
- **YouTube / TikTok** cần máy chủ chạy trên máy tính, cùng mạng Wi-Fi (`YouTubeServer/START.bat` hoặc `TIKTOK.bat`).
- **Video** chỉ phát `.avi` (MJPEG, tối đa 320x240). Chưa có công cụ chuyển đổi kèm theo.

Sẽ cập nhật dần: giới hạn và dọn bộ nhớ đệm bản đồ, bản đồ offline cho cả vùng, công cụ chuyển video,
và các sửa lỗi khác. Bản mới sẽ xuất hiện trên trang nạp.

**Cần thẻ nhớ (microSD, FAT32)** để cài game Java `.jar`, nghe nhạc, xem ảnh và video, lưu bản đồ và ảnh chụp màn hình.
Không có thẻ thì máy vẫn chạy bình thường: giao diện, đồng hồ, lịch, máy tính, thời tiết, YouTube, trợ lý, game có sẵn.
Ghi chú và bản vẽ được lưu tạm vào bộ nhớ trong (dung lượng ít), khi cắm thẻ máy tự chuyển lên thẻ.
Chi tiết: [docs/HUONG_DAN.md](docs/HUONG_DAN.md).

## Công khai những gì

| Phần | Trạng thái | Giấy phép |
|---|---|---|
| Giao diện, hệ thống và các app của **bản rút gọn**: đồng hồ/báo thức, lịch, ghi chú, vẽ, máy tính, thời tiết, tệp, dọn dẹp, nhạc, game có sẵn, trợ lý giọng nói (xiaozhi), YouTube + máy chủ YouTube/TikTok trên PC | **Mã nguồn công khai** (repo này) | GPL-3.0 |
| Bộ chạy game Java J2ME (`components/nano_j2me`) | Chỉ có thư viện build sẵn (`.a`) | Xem mục Giấy phép |
| **Bản đầy đủ**: game 3D, Bản đồ, TikTok, Gemini, phát video từ thẻ nhớ, truyền file, sao lưu, gõ phím từ PC | **Không công khai mã nguồn**, chỉ phát hành firmware qua trang nạp | Bảo lưu mọi quyền |

Những phần không có trong repo này là tác giả chủ ý giữ lại và **sẽ không mở mã nguồn**.
Mong mọi người thông cảm và không yêu cầu thêm.

## Giấy phép

- **Mã nguồn trong repo:** GPL-3.0 (`LICENSE`). Bạn được dùng, sửa và chia sẻ. Nếu phát hành bản đã sửa
  (kể cả chỉ phát hành file firmware) thì phải công khai mã nguồn của bản đó theo GPL-3.0 và giữ tên tác giả.
- **`libnano_j2me.a`:** bản build đã sửa đổi từ [nano_j2me](https://github.com/lucinhu/nano_j2me)
  (MIT, © lucinhu). Được dùng và phân phối lại nguyên vẹn cùng dự án này; mã nguồn phần sửa đổi không công khai.
  Ngoại lệ GPL cho phép liên kết với thư viện này: `LICENSE-EXCEPTION.txt`.
- **Firmware bản đầy đủ:** miễn phí nạp để dùng cá nhân. Không được bán, đăng lại ở nơi khác,
  hay dịch ngược khi chưa được tác giả cho phép.
- **Thư viện bên thứ ba** giữ giấy phép riêng: `THIRD_PARTY_NOTICES.txt`.

## Build và nạp (ESP-IDF 5.4.x)

```
idf.py set-target esp32s3      # chỉ lần đầu
idf.py build
idf.py -p COM6 flash monitor   # đổi COM6 thành cổng của bạn
```

- **Game J2ME:** chép file `.jar` vào thẻ nhớ, mở app Tệp và bấm vào file để cài.
- **TikTok** *(app chỉ có ở bản đầy đủ)*: bấm đúp `YouTubeServer/TIKTOK.bat` thay cho `START.bat`, lần đầu đăng nhập TikTok trong cửa sổ trình duyệt mở ra.
- **YouTube:** trên máy tính Windows, bấm đúp `YouTubeServer/START.bat` (tự cài Python, yt-dlp, ffmpeg)
  và giữ cửa sổ mở. Điện thoại cùng mạng Wi-Fi sẽ tự tìm thấy máy tính.

Copyright (c) 2026 Xuan.NHT

---

## English

> [!NOTE]
> **This is an experimental hobby project (about one week of development so far), not a commercial product.** Games, video, maps and the assistant
> may stutter or fall short of your expectations. It is updated over time, so watch for new versions.
> Thank you for your support!

A "mini phone" OS for the ESP32-S3 (ESP-IDF + LVGL 9) on the **ES3C28P** board
(ESP32-S3 N16R8, ILI9341 240x320, FT6336 touch, ES8311 codec, SD slot).

**Flash it from your browser, nothing to install:** https://xuandz231.github.io/smartphonemini-flasher/

**User guide:** [docs/HUONG_DAN.md](docs/HUONG_DAN.md#user-guide-english-short)

### Current versions

| Edition | Version | Notes |
|---|---|---|
| Lite | 1.0.1 | Stable, open source (see the table below) |
| Full | 1.0.1 | First release, **updated over time** |

Full 1.0.1 status:

- **Maps** use OpenStreetMap and **need a connection**. Areas you have viewed are cached on the SD card and work offline.
  There is no whole-region download yet, and the tile cache has no size limit yet.
- **Search and directions** use free public servers (Nominatim, Valhalla), so they always need a connection and can be slow when busy.
- **Gemini:** bring your own free API key and enter it in *Settings > Web configuration*.
- **YouTube / TikTok** need the PC server on the same Wi-Fi (`YouTubeServer/START.bat` or `TIKTOK.bat`).
- **Video** plays `.avi` (MJPEG, up to 320x240) only. There is no bundled converter yet.

Planned: tile cache limit and cleanup, offline maps for a whole region, a video converter, and bug fixes.
New builds appear on the flasher page.

**An SD card (microSD, FAT32) is needed** to install `.jar` games, play music, photos and videos, and store maps and screenshots.
Without a card the phone still works: UI, clock, calendar, calculator, weather, YouTube, assistant, built-in games.
Notes and sketches are kept in internal storage (small) and move to the card automatically once one is inserted.

### What is open and what is not

| Part | Status | License |
|---|---|---|
| UI, system and the **Lite** apps: clock/alarm, calendar, notes, sketch, calculator, weather, files, cleaner, music, built-in games, voice assistant (xiaozhi), YouTube + YouTube/TikTok PC server | **Open source** (this repo) | GPL-3.0 |
| J2ME game runner (`components/nano_j2me`) | Prebuilt library (`.a`) only | See License |
| **Full** edition: 3D game, Maps, TikTok, Gemini, SD video player, file transfer, backup, PC keyboard | **Closed source**, firmware only via the flasher page | All rights reserved |

Anything not in this repo is kept private on purpose and **will not be open-sourced**. Please don't ask.

### License

- **Source in this repo:** GPL-3.0 (`LICENSE`). Use, modify and share it. If you distribute a modified
  version (even as firmware only), you must publish its source under GPL-3.0 and keep the author credit.
- **`libnano_j2me.a`:** a modified build of [nano_j2me](https://github.com/lucinhu/nano_j2me)
  (MIT, © lucinhu). You may use and redistribute it unmodified with this project; the source of the
  modifications is not published. GPL linking exception: `LICENSE-EXCEPTION.txt`.
- **Full edition firmware:** free to flash for personal use. Do not sell it, re-host it elsewhere or
  reverse-engineer it without the author's permission.
- **Third-party libraries** keep their own licenses: `THIRD_PARTY_NOTICES.txt`.

### Build and flash (ESP-IDF 5.4.x)

```
idf.py set-target esp32s3      # first time only
idf.py build
idf.py -p COM6 flash monitor   # use your serial port
```

- **J2ME games:** copy a `.jar` to the SD card, open Files and tap it to install.
- **TikTok** *(app in the Full edition only)*: double-click `YouTubeServer/TIKTOK.bat` instead of `START.bat` and log in to TikTok in the browser window it opens the first time.
- **YouTube:** on a Windows PC double-click `YouTubeServer/START.bat` (installs Python, yt-dlp, ffmpeg)
  and keep it open; the phone finds the PC on the same Wi-Fi.

Copyright (c) 2026 Xuan.NHT
