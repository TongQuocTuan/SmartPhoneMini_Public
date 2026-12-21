// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Sơ đồ chân bo ES3C28P (ESP32-S3, ILI9341V 2.8" + FT6336G)
#pragma once

// LCD ILI9341V qua SPI2
#define BOARD_LCD_SPI_HOST      SPI2_HOST
#define BOARD_LCD_CS            10
#define BOARD_LCD_DC            46
#define BOARD_LCD_SCK           12
#define BOARD_LCD_MOSI          11
#define BOARD_LCD_MISO          13
#define BOARD_LCD_RST           (-1)    // không nối riêng (chung CHIP_PU)
#define BOARD_LCD_BL            45      // mức cao = bật
#define BOARD_LCD_H_RES         240
#define BOARD_LCD_V_RES         320
#define BOARD_LCD_PIXEL_CLK_HZ  (80 * 1000 * 1000)   // 16.4 ms/khung. Truoc day (62a9f78) tung thay cham/vet mau la -> neu lai thay thi ha ve 40 MHz
#define BOARD_LVGL_BUF_LINES    40      // số dòng mỗi buffer LVGL (240x40 px); 80 không đủ RAM DMA nội cho 2 buffer
#define BOARD_LCD_BGR           1       // 1 = thứ tự màu BGR
#define BOARD_LCD_INVERT        1       // IPS ILI9341V panel usually needs inversion; set 0 if colors look inverted
#define BOARD_LCD_MIRROR_X      1       // 1 = lật gương trái-phải (bo ES3C28P hiển thị ngược nếu = 0)
#define BOARD_LCD_MIRROR_Y      0       // 1 = lật gương trên-dưới

// Cảm ứng FT6336G qua I2C
#define BOARD_I2C_PORT          I2C_NUM_0
#define BOARD_I2C_SDA           16
#define BOARD_I2C_SCL           15
#define BOARD_I2C_FREQ_HZ       400000
#define BOARD_TOUCH_RST         18
#define BOARD_TOUCH_INT         17
#define BOARD_TOUCH_ADDR        0x38

// Am thanh: ES8311 (I2C 0x18 tren bus chung) + I2S + ampli loa
#define BOARD_I2S_MCLK          4
#define BOARD_I2S_BCLK          5
#define BOARD_I2S_WS            7       // LRCK
#define BOARD_I2S_DOUT          8       // ESP32 -> codec
#define BOARD_I2S_DIN           6       // codec -> ESP32 (chua dung)
#define BOARD_AMP_EN            1       // muc THAP = bat ampli, cao = tat
#define BOARD_CODEC_ADDR        0x18

// Ngoại vi nhỏ
#define BOARD_RGB_LED           42      // WS2812
#define BOARD_BOOT_BTN          0       // nhấn = mức thấp
#define BOARD_BAT_ADC_GPIO      9       // ADC1_CH8
#define BOARD_BAT_ADC_UNIT      ADC_UNIT_1
#define BOARD_BAT_ADC_CHAN      ADC_CHANNEL_8
#define BOARD_BAT_DIVIDER       2       // TODO: kiểm tra mạch chia áp thực tế

// GPS NMEA qua UART1 (sys/gps.c): TX module -> GPIO14, RX module -> GPIO21, nguon 3.3V + GND
#define BOARD_GPS_UART          UART_NUM_1
#define BOARD_GPS_RX            14      // ESP32 nhan (noi chan TX cua module)
#define BOARD_GPS_TX            21      // ESP32 gui (noi chan RX cua module, thuong khong dung)
#define BOARD_GPS_BAUD          9600

// Lưu ý: không dùng GPIO26–37 (flash/PSRAM octal)
