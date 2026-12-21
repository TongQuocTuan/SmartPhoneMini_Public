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
