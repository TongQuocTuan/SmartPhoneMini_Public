# Hướng dẫn sử dụng SMARTPHONEMINI

Áp dụng cho mạch **ES3C28P** (ESP32-S3 16 MB). Có hai bản:

- **Bản rút gọn:** mã nguồn mở, chính là repo này.
- **Bản đầy đủ:** chỉ phát hành firmware, có thêm Bản đồ, Gemini, TikTok, Video, game 3D và một số tính năng khác.

## 1. Nạp firmware

**Cách dễ nhất: nạp ngay trên trình duyệt, không cần cài gì.**

1. Mở https://xuandz231.github.io/smartphonemini-flasher/ bằng **Chrome hoặc Edge** trên máy tính.
2. Cắm mạch bằng cáp USB. Cáp phải truyền được dữ liệu, cáp chỉ sạc sẽ không được.
3. Chọn phiên bản, bấm **Kết nối và nạp**, chọn cổng của mạch rồi chờ đến khi báo **Xong**.

- **Không thấy cổng:** bấm "Không thấy cổng?" trên trang để xem driver cần cài.
- **Mạch không vào chế độ nạp:** giữ nút **BOOT**, bấm **RST**, thả **BOOT**, rồi nạp lại.
- **Lần đầu nạp** (hoặc máy lỗi): tích ô "Xoá sạch". **Khi cập nhật** thì bỏ tích để giữ Wi-Fi, cài đặt và dữ liệu.
- **Tự build từ mã nguồn:** xem `README.md`.

Lần khởi động đầu tiên, máy định dạng bộ nhớ trong khoảng 1-2 phút. Trong lúc đó đừng rút điện.

## 2. Thao tác cơ bản

- **Mở khoá:** vuốt lên ở màn khoá.
- **Trung tâm điều khiển:** kéo từ mép trên màn hình xuống. Vuốt lên để đóng.
- **Thoát app:** bấm nút **‹** ở góc trên trái để lùi một trang, hoặc bấm nút **BOOT** để đóng app và về màn hình chính.
- **Nút BOOT ở màn hình chính:** khoá máy và tắt màn hình. Khi báo thức đang reo, bấm BOOT để tắt chuông.
- **Wi-Fi, độ sáng, ngôn ngữ:** vào **Cài đặt**.

Mỗi lần chỉ chạy một app. Thoát app là máy giải phóng toàn bộ bộ nhớ của app đó.

## 3. Thẻ nhớ

**Nên có thẻ nhớ microSD, định dạng FAT32.** Thẻ cần cho: cài game Java `.jar`, nghe nhạc, xem ảnh và video,
lưu bản đồ đã tải, ảnh chụp màn hình.

**Không có thẻ** thì máy vẫn chạy bình thường: giao diện, đồng hồ, báo thức, lịch, máy tính, thời tiết,
YouTube, trợ lý, game có sẵn. Ghi chú và bản vẽ được lưu tạm vào bộ nhớ trong của máy, nhưng dung lượng ít.
Khi bạn cắm thẻ vào, máy **tự chuyển** chúng lên thẻ. Không có thẻ thì không cài được game Java,
vì không có chỗ chép file `.jar` vào.

Máy tự tạo các thư mục cần thiết, bạn **không phải chép sẵn gì cả**. Muốn dùng app nào thì chép nội dung
của bạn vào đúng thư mục:

| Thư mục | Dùng cho | Định dạng |
|---|---|---|
| `Music/` | Nhạc | `.mp3`, `.wav` |
| `Pictures/` | Ảnh | `.jpg`, `.png`, `.bmp` |
| `Video/` *(bản đầy đủ)* | Video | `.avi` (MJPEG, tối đa 320x240) |
| bất kỳ đâu | Game Java | `.jar` |

Máy tự tạo và tự quản lý các thư mục sau, **đừng xoá hay sửa tay**:

- `PhoneData/`: ghi chú, bản vẽ.
- `j2me/`: game Java đã cài và dữ liệu lưu game.
- `Screenshots/`: ảnh chụp màn hình.
- `Maps/` *(bản đầy đủ)*: bản đồ đã tải.

## 4. Game Java (J2ME)

1. Chép file `.jar` vào thẻ nhớ.
2. Mở app **Tệp**, tìm tới file `.jar` và bấm vào để cài.
3. Game hiện thành **biểu tượng trên màn hình chính**. Bấm vào biểu tượng để chơi.

Khi đang chơi:

- Nút **bàn phím** ở góc trên phải để chuyển giữa chế độ toàn màn hình và bàn phím ảo.
- Nút **X** để thoát game.

Dữ liệu lưu game nằm trên thẻ nhớ.

Không phải game nào cũng chạy được. Game càng nặng thì càng chậm, và một số game dùng tính năng chưa được hỗ trợ.

## 5. YouTube

Máy tính Windows làm việc tải và nén video, rồi gửi sang điện thoại qua Wi-Fi.

1. Trên máy tính, bấm đúp `YouTubeServer/START.bat`. Lần đầu nó tự cài Python, yt-dlp và ffmpeg.
2. **Giữ cửa sổ đó mở.** Máy tính và điện thoại phải dùng **cùng một mạng Wi-Fi**.
3. Mở app **YouTube** trên điện thoại. Máy tự tìm thấy máy tính.

## 6. Trợ lý giọng nói (Xiaozhi)

1. Kết nối Wi-Fi, rồi mở app **Trợ lý**.
2. Lần đầu, màn hình hiện **mã kích hoạt 6 số**.
3. Vào https://xiaozhi.me, đăng nhập, **thêm thiết bị** và nhập mã đó. Ở đây bạn đặt được tên, giọng nói và ngôn ngữ cho trợ lý.
4. **Giữ nút tròn** trên màn hình trong lúc nói, nói xong thì thả tay. Trong lúc app đang mở, bạn cũng có thể gọi bằng từ khoá **"Hi ESP"** hoặc **"Alexa"**.

Trợ lý chỉ nghe khi app đang mở. Thoát app là micro tắt hẳn.

## 7. Tính năng riêng của bản đầy đủ

### Cấu hình qua web: khoá Gemini, vị trí bản đồ

1. Vào **Cài đặt > Cấu hình qua web** và bật công tắc.
2. Màn hình hiện một địa chỉ dạng `http://192.168.x.x:8080` và **mã PIN 6 số**.
3. Mở địa chỉ đó trên điện thoại hoặc máy tính **cùng mạng Wi-Fi**, rồi nhập mã PIN.
4. Điền các mục cần thiết rồi bấm **Lưu**:
   - **Khoá API Gemini:** lấy miễn phí tại https://aistudio.google.com (mục "Get API key"). Trang không bao giờ hiển thị lại khoá đầy đủ.
   - **Vị trí mặc định của Bản đồ:** dùng khi chưa có GPS. Bạn có thể dán nguyên dạng `21.0285, 105.8542` copy từ Google Maps.
5. Dùng xong thì **tắt công tắc**. Khởi động lại máy cũng tự tắt.

### Bản đồ

Máy tải bản đồ OpenStreetMap qua Wi-Fi và lưu vào `Maps/` trên thẻ. Những khu đã xem rồi vẫn xem lại được khi không có mạng.

Bản đồ © những người đóng góp OpenStreetMap.

### TikTok

1. Trên máy tính, bấm đúp `YouTubeServer/TIKTOK.bat` thay cho `START.bat`. Chỉ chạy một trong hai file; `TIKTOK.bat` phục vụ cả YouTube.
2. Lần đầu, file này tự cài thêm trình duyệt Chromium (khoảng 150 MB) rồi mở trang TikTok. Hãy **đăng nhập TikTok** trong cửa sổ đó.
   Thông tin đăng nhập chỉ nằm trên máy tính của bạn (thư mục `tiktok_profile`), không gửi đi đâu cả.
3. Giữ cửa sổ mở, rồi mở app **TikTok** trên điện thoại (cùng mạng Wi-Fi).

## 8. Lỗi thường gặp

- **Màn hình đen sau khi nạp:** bấm **RST** trên mạch. Nếu vẫn đen, nạp lại và tích ô "Xoá sạch".
- **Không kết nối được Wi-Fi:** ESP32 chỉ dùng được Wi-Fi **2.4 GHz**, không dùng được 5 GHz.
- **Không đọc được thẻ nhớ:** định dạng lại thẻ sang FAT32 (thẻ 64 GB trở lên thường đang ở exFAT).
- **Máy chậm sau thời gian dài:** mở app **Dọn dẹp** và bấm nút tròn.

---

# User guide (English, short)

1. **Flash:** open https://xuandz231.github.io/smartphonemini-flasher/ in Chrome or Edge, plug in the board, pick a version and press the button.
2. **SD card (FAT32):** needed for `.jar` games, music, photos, video, maps and screenshots. Without one the phone still works; notes and sketches stay in internal storage and move to the card when you insert one. Nothing to pre-install.
   - Put music in `Music/`, pictures in `Pictures/`, and `.avi` MJPEG ≤320x240 videos in `Video/` (Full edition).
   - Copy `.jar` games anywhere and install them from the Files app.
3. **YouTube / TikTok:** run `YouTubeServer/START.bat` (or `TIKTOK.bat` for TikTok, Full edition) on a Windows PC on the same Wi-Fi.
4. **Assistant:** open it, enter the 6-digit code at xiaozhi.me. Hold the round button to talk, or say "Hi ESP" or "Alexa" while the app is open.
5. **Full edition, Settings > Web configuration:** open the shown address, enter the PIN, then set your Gemini API key and the map's default location.
6. **Wi-Fi:** 2.4 GHz only.
