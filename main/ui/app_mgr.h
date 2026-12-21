// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Quản lý app: mở/đóng app toàn màn, ngăn xếp trang con, cử chỉ vuốt từ mép trái để quay lại.
// Mọi hàm gọi trong ngữ cảnh LVGL (task LVGL hoặc đang giữ lvgl_port_lock).
#pragma once

#include "lvgl.h"

// Đặt cờ này lên object (vd. canvas) để vuốt từ mép trái bắt đầu trên nó KHÔNG là "back".
#define APP_MGR_NO_BACK_GESTURE LV_OBJ_FLAG_USER_1

#ifdef __cplusplus
extern "C" {
#endif

#define APP_MGR_MAX_PAGES   8      // độ sâu ngăn xếp trang tối đa (gồm trang gốc)

typedef struct {
    const char *name;                          // "Settings"
    const char *icon;                          // LV_SYMBOL_SETTINGS hoặc chuỗi
    lv_color_t  color;                         // màu ô icon
    void (*create)(lv_obj_t *content);         // dựng UI vào vùng nội dung (dưới thanh tiêu đề)
    void (*destroy)(void);                     // giải phóng timer/tài nguyên riêng; có thể NULL
    const void *icon_img;                      // nguồn ảnh LVGL (lv_image_dsc_t*) cho icon; NULL = dùng chữ `icon`
    void *user;                                // dữ liệu riêng của mục động (game đã cài); NULL với app có sẵn
} app_desc_t;

void app_mgr_open(const app_desc_t *app);      // tạo screen app: theme_create_screen + thanh tiêu đề (nút "‹" + tên) + content; animation trượt từ phải
bool app_mgr_is_open(void);                    // có app đang mở
void app_mgr_close(void);                      // gọi destroy, quay về home (trượt sang phải), xoá screen app
lv_obj_t *app_mgr_push_page(const char *title);// trang con trong app (vd. WiFi → mật khẩu), có nút "‹" quay lại trang trước; trả về content
void app_mgr_pop_page(void);
// Như push_page, kèm hàm dọn dẹp gọi khi trang bị pop HOẶC app bị đóng (trước khi xoá object).
lv_obj_t *app_mgr_push_page_ex(const char *title, void (*on_pop)(void));
// Trang toàn màn nền đen theo độ phân giải hiện tại (vd. đã xoay ngang 320x240), không tiêu đề,
// không hiệu ứng; trả về chính trang. Vuốt mép trái / BOOT vẫn thoát.
lv_obj_t *app_mgr_push_fullscreen(void (*on_pop)(void));
void app_mgr_back_page(void);                  // như vuốt back: pop trang trên cùng hoặc đóng app
// Vuốt từ mép trái (x bắt đầu < 20 px, LV_DIR_RIGHT) = back.

// Vùng nội dung: 240 x 256 px (y = 64..320), nền trong suốt, cuộn dọc nếu nội dung vượt.
// Ghi chú cho app: trang con và mọi object của nó bị xoá khi pop/đóng app — app chỉ cần tự
// xoá lv_timer / tài nguyên ngoài LVGL trong destroy().

#ifdef __cplusplus
}
#endif
