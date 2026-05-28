// ============================================================
// TFT_eSPI User_Setup.h für HW-458 (ESP32-2432S028)
// MalyanLink Bridge – PURPLNOVA
// ILI9341 240x320, XPT2046 Touch
// ============================================================

#define USER_SETUP_INFO "HW-458 MalyanLink Bridge"

// --- Display Driver ---
#define ILI9341_DRIVER

// --- Display SPI Pins (HW-458) ---
#define TFT_MISO 12
#define TFT_MOSI 13
#define TFT_SCLK 14
#define TFT_CS   15
#define TFT_DC    2
#define TFT_RST  -1   // tied to ESP32 EN
#define TFT_BL   21   // Backlight
#define TFT_BACKLIGHT_ON HIGH

// --- Touch SPI Pins (XPT2046) ---
#define TOUCH_CS 33

// --- Display Resolution ---
#define TFT_WIDTH  240
#define TFT_HEIGHT 320

// --- SPI Frequency ---
#define SPI_FREQUENCY        40000000
#define SPI_READ_FREQUENCY   20000000
#define SPI_TOUCH_FREQUENCY   2500000

// --- Fonts ---
#define LOAD_GLCD
#define LOAD_FONT2
#define LOAD_FONT4
#define LOAD_FONT6
#define LOAD_FONT7
#define LOAD_FONT8
#define LOAD_GFXFF
#define SMOOTH_FONT
