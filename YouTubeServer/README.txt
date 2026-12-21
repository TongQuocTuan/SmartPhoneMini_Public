YouTubeServer - may tinh lam "nguon" cho app YouTube tren dien thoai ESP32-S3

1. Bam dup START.bat (lan dau co the mat vai phut de tu cai yt-dlp / ffmpeg).
2. Windows hoi tuong lua thi chon Allow (mang Private).
3. Dien thoai va may tinh cung mot mang Wi-Fi. Mo app YouTube tren dien thoai:
   app tu tim may tinh, khong can nhap IP.
4. Giu cua so START.bat mo trong luc xem.

May tinh lay video tu YouTube (yt-dlp), chuyen sang 320x180, 25 khung/giay
(MJPEG + tieng PCM) va gui sang dien thoai. Tua / video khac = may tinh chuyen lai
tu giay moi (1-2 giay).

Cong mang: 8765 (HTTP), 8766 (UDP, dien thoai tim may tinh).
Kiem tra: mo http://localhost:8765/ tren may tinh -> "YouTubeServer OK".

TikTok (app TikTok chi co o ban day du):
1. Bam dup TIKTOK.bat thay cho START.bat (chay 1 trong 2 file, TIKTOK.bat phuc vu ca YouTube).
   Lan dau tu cai them Playwright + trinh duyet Chromium (khoang 150 MB).
2. Lan dau: dang nhap TikTok trong cua so trinh duyet vua mo, sau do no tu thu nho.
   Thong tin dang nhap chi nam tren may tinh nay (thu muc tiktok_profile), khong gui di dau.
3. Giu cua so TIKTOK.bat mo khi luot TikTok tren dien thoai.
