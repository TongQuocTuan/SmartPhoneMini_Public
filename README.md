# DOT OS

Firmware điện thoại mini phong cách **Nothing OS / Teenage Engineering Dot-Matrix** cho mạch **ES3C28P** (ESP32-S3 N16R8, màn hình ILI9341V 240×320, cảm ứng FT6336G, codec ES8311, LED WS2812, nút BOOT).

Phát triển trên nền mã nguồn mở GPL-3.0 [SMARTPHONEMINI](https://github.com/TongQuocTuan/SmartPhoneMini_Public) (© 2026 Xuan.NHT), được tinh gọn triệt để và tái thiết kế toàn bộ tầng giao diện sang hệ thống **Pixel Dot**.

## Điểm nổi bật

- **Ngôn ngữ thiết kế Dot-Matrix**: Nền lưới chấm vi mô RGB565 trong PSRAM, khung viền 1 px sắc nét, biểu tượng chấm tròn thuần thủ tục (`ui/dot_gfx.c`).
- **4 bảng màu đổi trực tiếp không cần khởi động lại**:
  - `Nothing Red` (mặc định — đen tuyền, trắng, nhấn đỏ `#D71921`)
  - `TE Orange` (than đậm, trắng ngà, nhấn cam `#FF5500`)
  - `Amber Terminal` (hổ phách đơn sắc)
  - `Paper Light` (giấy sáng tương phản cao)
- **Hệ thống font song ngữ Việt – Anh 2 tầng** (`tools/make_dot_fonts.py`):
  - `font_dot_16 / 24 / 48`: Font chấm tròn Ndot-style cho đồng hồ lớn, tiêu đề, thông số (hỗ trợ đủ dấu Tiếng Việt ghép chấm).
  - `font_vi_12 / 14 / 20`: Font kỹ thuật monospace (`LiberationMono`) căn dấu Tiếng Việt sắc nét cho nội dung và hội thoại AI.
- **Màn hình khóa & Màn hình chính dạng Widget**:
  - **Lockscreen**: Đồng hồ Dot 2 tầng cỡ lớn, thanh giây chấm, pill thời tiết dot, vuốt lên mở khóa.
  - **Home Trang 1**: Widget Đồng hồ + Widget Thời tiết + Widget Trợ lý XiaoZhi.
  - **Home Trang 2**: Lưới icon Pixel Dot + công tắc Đèn pin nhanh + Dot Dock 4 phím đáy màn.
- **Gói 4 ứng dụng lõi siêu gọn** (đã cắt bỏ J2ME, YouTube, Games, Music, Photos, Files, SPIFFS/SD → khởi động tức thì, dư rộng Flash/RAM):
  - **Trợ lý AI XiaoZhi**: Sân khấu ma trận chấm 15×7 phản ứng theo trạng thái (Ngủ / Nghe sóng âm / Suy nghĩ vòng xoay / Nói equalizer theo PCM thực), khung thoại terminal, PTT & Wakeword (`Hi ESP`, `Alexa`, `Jarvis`).
  - **Đồng hồ**: 4 tab (`Đồng hồ`, `Bấm giờ`, `Hẹn giờ`, `Báo thức`).
  - **Thời tiết**: Open-Meteo thời tiết hiện tại + dự báo 5 ngày bằng icon chấm tròn.
  - **Cài đặt**: Wi-Fi (kèm bộ gõ Tiếng Việt Telex), chọn 4 bảng màu sống, độ sáng, tự khóa, **chỉnh múi giờ (mặc định UTC+7) & đặt giờ thủ công**, âm lượng, ngôn ngữ Việt/Anh, **Thông tin hệ thống (RAM/PSRAM/Pin/Wi-Fi)** tích hợp.

## Build & Nạp (ESP-IDF 5.4.1)

```bash
# (Tùy chọn) Sinh lại bộ font Dot-Matrix & Mono Tiếng Việt
python3 tools/make_dot_fonts.py

# Biên dịch & nạp cho mạch ES3C28P
idf.py set-target esp32s3
idf.py build
idf.py -p COM6 flash monitor
```

## Giấy phép

Mã nguồn phát hành theo **GNU GPL-3.0** (`LICENSE`), kế thừa và giữ nguyên ghi nhận tác giả gốc **SMARTPHONEMINI — Copyright (c) 2026 Xuan.NHT**.
