/*
 * tft.c - Driver LCD TFT SPI (ILI9341 / ST7735)
 *
 * SPI1 dikonfigurasi langsung lewat register (tidak butuh HAL SPI),
 * mode 0 (CPOL=0, CPHA=0), 8 bit, MSB dulu, NSS software.
 * Format piksel 16 bit RGB565.
 */
#include "tft.h"

#define CS_LOW()   (GPIOA->BSRR = GPIO_BSRR_BR4)
#define CS_HIGH()  (GPIOA->BSRR = GPIO_BSRR_BS4)
#define DC_CMD()   (GPIOB->BSRR = GPIO_BSRR_BR0)
#define DC_DATA()  (GPIOB->BSRR = GPIO_BSRR_BS0)
#define RST_LOW()  (GPIOB->BSRR = GPIO_BSRR_BR1)
#define RST_HIGH() (GPIOB->BSRR = GPIO_BSRR_BS1)

/* Font 5x7, ASCII ' '..'Z' (huruf kecil otomatis jadi huruf besar) */
#define FONT_FIRST ' '
#define FONT_LAST  'Z'
static const uint8_t tft_font[][5] = {
    {0x00,0x00,0x00,0x00,0x00}, /*   */ {0x00,0x00,0x5F,0x00,0x00}, /* ! */
    {0x00,0x07,0x00,0x07,0x00}, /* " */ {0x14,0x7F,0x14,0x7F,0x14}, /* # */
    {0x24,0x2A,0x7F,0x2A,0x12}, /* $ */ {0x23,0x13,0x08,0x64,0x62}, /* % */
    {0x36,0x49,0x55,0x22,0x50}, /* & */ {0x00,0x05,0x03,0x00,0x00}, /* ' */
    {0x00,0x1C,0x22,0x41,0x00}, /* ( */ {0x00,0x41,0x22,0x1C,0x00}, /* ) */
    {0x08,0x2A,0x1C,0x2A,0x08}, /* * */ {0x08,0x08,0x3E,0x08,0x08}, /* + */
    {0x00,0x50,0x30,0x00,0x00}, /* , */ {0x08,0x08,0x08,0x08,0x08}, /* - */
    {0x00,0x60,0x60,0x00,0x00}, /* . */ {0x20,0x10,0x08,0x04,0x02}, /* / */
    {0x3E,0x51,0x49,0x45,0x3E}, /* 0 */ {0x00,0x42,0x7F,0x40,0x00}, /* 1 */
    {0x42,0x61,0x51,0x49,0x46}, /* 2 */ {0x21,0x41,0x45,0x4B,0x31}, /* 3 */
    {0x18,0x14,0x12,0x7F,0x10}, /* 4 */ {0x27,0x45,0x45,0x45,0x39}, /* 5 */
    {0x3C,0x4A,0x49,0x49,0x30}, /* 6 */ {0x01,0x71,0x09,0x05,0x03}, /* 7 */
    {0x36,0x49,0x49,0x49,0x36}, /* 8 */ {0x06,0x49,0x49,0x29,0x1E}, /* 9 */
    {0x00,0x36,0x36,0x00,0x00}, /* : */ {0x00,0x56,0x36,0x00,0x00}, /* ; */
    {0x08,0x14,0x22,0x41,0x00}, /* < */ {0x14,0x14,0x14,0x14,0x14}, /* = */
    {0x00,0x41,0x22,0x14,0x08}, /* > */ {0x02,0x01,0x51,0x09,0x06}, /* ? */
    {0x32,0x49,0x79,0x41,0x3E}, /* @ */ {0x7E,0x11,0x11,0x11,0x7E}, /* A */
    {0x7F,0x49,0x49,0x49,0x36}, /* B */ {0x3E,0x41,0x41,0x41,0x22}, /* C */
    {0x7F,0x41,0x41,0x22,0x1C}, /* D */ {0x7F,0x49,0x49,0x49,0x41}, /* E */
    {0x7F,0x09,0x09,0x09,0x01}, /* F */ {0x3E,0x41,0x49,0x49,0x7A}, /* G */
    {0x7F,0x08,0x08,0x08,0x7F}, /* H */ {0x00,0x41,0x7F,0x41,0x00}, /* I */
    {0x20,0x40,0x41,0x3F,0x01}, /* J */ {0x7F,0x08,0x14,0x22,0x41}, /* K */
    {0x7F,0x40,0x40,0x40,0x40}, /* L */ {0x7F,0x02,0x0C,0x02,0x7F}, /* M */
    {0x7F,0x04,0x08,0x10,0x7F}, /* N */ {0x3E,0x41,0x41,0x41,0x3E}, /* O */
    {0x7F,0x09,0x09,0x09,0x06}, /* P */ {0x3E,0x41,0x51,0x21,0x5E}, /* Q */
    {0x7F,0x09,0x19,0x29,0x46}, /* R */ {0x46,0x49,0x49,0x49,0x31}, /* S */
    {0x01,0x01,0x7F,0x01,0x01}, /* T */ {0x3F,0x40,0x40,0x40,0x3F}, /* U */
    {0x1F,0x20,0x40,0x20,0x1F}, /* V */ {0x3F,0x40,0x38,0x40,0x3F}, /* W */
    {0x63,0x14,0x08,0x14,0x63}, /* X */ {0x07,0x08,0x70,0x08,0x07}, /* Y */
    {0x61,0x51,0x49,0x45,0x43}, /* Z */
};

/* ---------------- SPI level rendah ---------------- */
static inline void spi_write(uint8_t b)
{
    while (!(SPI1->SR & SPI_SR_TXE)) { }
    *(volatile uint8_t *)&SPI1->DR = b;
}

static inline void spi_wait_idle(void)
{
    while (!(SPI1->SR & SPI_SR_TXE)) { }
    while (SPI1->SR & SPI_SR_BSY) { }
}

static void write_cmd(uint8_t c)
{
    spi_wait_idle();
    DC_CMD();
    spi_write(c);
    spi_wait_idle();
    DC_DATA();
}

static void set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    x0 += TFT_COL_OFFSET; x1 += TFT_COL_OFFSET;
    y0 += TFT_ROW_OFFSET; y1 += TFT_ROW_OFFSET;
    write_cmd(0x2A);                              /* column address set */
    spi_write(x0 >> 8); spi_write(x0 & 0xFF);
    spi_write(x1 >> 8); spi_write(x1 & 0xFF);
    write_cmd(0x2B);                              /* row address set */
    spi_write(y0 >> 8); spi_write(y0 & 0xFF);
    spi_write(y1 >> 8); spi_write(y1 & 0xFF);
    write_cmd(0x2C);                              /* memory write */
}

/* ---------------- Urutan inisialisasi ----------------
 * Format: perintah, jumlah argumen (bit 7 = ada delay), argumen..., [delay ms]
 */
#define DLY 0x80
#if TFT_CONTROLLER == TFT_ILI9341
static const uint8_t init_cmds[] = {
    0x01, DLY, 150,                                   /* software reset */
    0xEF, 3, 0x03, 0x80, 0x02,
    0xCF, 3, 0x00, 0xC1, 0x30,
    0xED, 4, 0x64, 0x03, 0x12, 0x81,
    0xE8, 3, 0x85, 0x00, 0x78,
    0xCB, 5, 0x39, 0x2C, 0x00, 0x34, 0x02,
    0xF7, 1, 0x20,
    0xEA, 2, 0x00, 0x00,
    0xC0, 1, 0x23,                                    /* power control 1 */
    0xC1, 1, 0x10,                                    /* power control 2 */
    0xC5, 2, 0x3E, 0x28,                              /* VCOM control 1 */
    0xC7, 1, 0x86,                                    /* VCOM control 2 */
    0x36, 1, TFT_MADCTL,                              /* orientasi */
    0x37, 1, 0x00,
    0x3A, 1, 0x55,                                    /* 16 bit/piksel */
    0xB1, 2, 0x00, 0x18,                              /* frame rate */
    0xB6, 3, 0x08, 0x82, 0x27,
    0xF2, 1, 0x00,
    0x26, 1, 0x01,                                    /* gamma curve */
    0xE0, 15, 0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1,
              0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00,
    0xE1, 15, 0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1,
              0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F,
    0x11, DLY, 150,                                   /* sleep out */
    0x29, DLY, 150,                                   /* display on */
    0x00
};
#else
static const uint8_t init_cmds[] = {
    0x01, DLY, 150,                                   /* software reset */
    0x11, DLY, 255,                                   /* sleep out */
    0xB1, 3, 0x01, 0x2C, 0x2D,                        /* frame rate */
    0xB2, 3, 0x01, 0x2C, 0x2D,
    0xB3, 6, 0x01, 0x2C, 0x2D, 0x01, 0x2C, 0x2D,
    0xB4, 1, 0x07,
    0xC0, 3, 0xA2, 0x02, 0x84,                        /* power control */
    0xC1, 1, 0xC5,
    0xC2, 2, 0x0A, 0x00,
    0xC3, 2, 0x8A, 0x2A,
    0xC4, 2, 0x8A, 0xEE,
    0xC5, 1, 0x0E,
    0x20, 0,                                          /* inversion off */
    0x36, 1, TFT_MADCTL,                              /* orientasi */
    0x3A, 1, 0x05,                                    /* 16 bit/piksel */
    0xE0, 16, 0x02, 0x1C, 0x07, 0x12, 0x37, 0x32, 0x29, 0x2D,
              0x29, 0x25, 0x2B, 0x39, 0x00, 0x01, 0x03, 0x10,
    0xE1, 16, 0x03, 0x1D, 0x07, 0x06, 0x2E, 0x2C, 0x29, 0x2D,
              0x2E, 0x2E, 0x37, 0x3F, 0x00, 0x00, 0x02, 0x10,
    0x13, DLY, 10,                                    /* normal display on */
    0x29, DLY, 100,                                   /* display on */
    0x00
};
#endif

/* ---------------- API ---------------- */
void TFT_Init(void)
{
    /* Clock GPIOA, GPIOB, SPI1 */
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN;
    RCC->APB2ENR |= RCC_APB2ENR_SPI1EN;

    /* PA5 (SCK), PA7 (MOSI): alternate function AF5, kecepatan tinggi */
    GPIOA->MODER   = (GPIOA->MODER & ~((3U << 10) | (3U << 14))) | (2U << 10) | (2U << 14);
    GPIOA->OSPEEDR |= (3U << 10) | (3U << 14);
    GPIOA->AFR[0]  = (GPIOA->AFR[0] & ~((0xFU << 20) | (0xFU << 28))) | (5U << 20) | (5U << 28);

    /* PA4 (CS), PB0 (DC), PB1 (RST): output push-pull */
    GPIOA->MODER = (GPIOA->MODER & ~(3U << 8)) | (1U << 8);
    GPIOB->MODER = (GPIOB->MODER & ~((3U << 0) | (3U << 2))) | (1U << 0) | (1U << 2);
    GPIOA->OSPEEDR |= (3U << 8);
    GPIOB->OSPEEDR |= (3U << 0) | (3U << 2);
    CS_HIGH(); DC_DATA(); RST_HIGH();

    /* SPI1: master, NSS software, mode 0, 8 bit, MSB dulu */
    SPI1->CR1 = 0;
    SPI1->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | (TFT_SPI_BR << SPI_CR1_BR_Pos);
    SPI1->CR2 = 0;
    SPI1->CR1 |= SPI_CR1_SPE;

    /* Reset hardware */
    HAL_Delay(5);
    RST_LOW();  HAL_Delay(20);
    RST_HIGH(); HAL_Delay(150);

    /* Kirim urutan inisialisasi */
    CS_LOW();
    const uint8_t *p = init_cmds;
    while (*p) {
        uint8_t cmd = *p++;
        uint8_t n = *p++;
        uint8_t has_delay = n & DLY;
        n &= ~DLY;
        write_cmd(cmd);
        while (n--) spi_write(*p++);
        if (has_delay) {
            uint8_t ms = *p++;
            spi_wait_idle();
            HAL_Delay(ms == 255 ? 500 : ms);
        }
    }
    spi_wait_idle();
    CS_HIGH();
}

void TFT_FillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color)
{
    /* potong ke batas layar */
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > TFT_WIDTH)  w = TFT_WIDTH - x;
    if (y + h > TFT_HEIGHT) h = TFT_HEIGHT - y;
    if (w <= 0 || h <= 0) return;

    CS_LOW();
    set_window(x, y, x + w - 1, y + h - 1);
    uint8_t hi = color >> 8, lo = color & 0xFF;
    uint32_t n = (uint32_t)w * h;
    while (n--) { spi_write(hi); spi_write(lo); }
    spi_wait_idle();
    CS_HIGH();
}

void TFT_FillScreen(uint16_t color)
{
    TFT_FillRect(0, 0, TFT_WIDTH, TFT_HEIGHT, color);
}

void TFT_DrawChar(int16_t x, int16_t y, char c, uint16_t fg, uint16_t bg, uint8_t scale)
{
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c < FONT_FIRST || c > FONT_LAST) c = '?';
    const uint8_t *g = tft_font[c - FONT_FIRST];
    int16_t w = 6 * scale, h = 8 * scale;          /* 5x7 + 1 piksel jarak */
    if (x < 0 || y < 0 || x + w > TFT_WIDTH || y + h > TFT_HEIGHT) return;

    CS_LOW();
    set_window(x, y, x + w - 1, y + h - 1);
    for (int16_t row = 0; row < h; row++) {
        uint8_t gy = row / scale;
        for (int16_t col = 0; col < w; col++) {
            uint8_t gx = col / scale;
            uint16_t px = (gx < 5 && gy < 7 && (g[gx] & (1U << gy))) ? fg : bg;
            spi_write(px >> 8);
            spi_write(px & 0xFF);
        }
    }
    spi_wait_idle();
    CS_HIGH();
}

void TFT_DrawString(int16_t x, int16_t y, const char *s, uint16_t fg, uint16_t bg, uint8_t scale)
{
    while (*s) {
        TFT_DrawChar(x, y, *s++, fg, bg, scale);
        x += 6 * scale;
    }
}

int16_t TFT_StringWidth(const char *s, uint8_t scale)
{
    int16_t n = 0;
    while (s[n]) n++;
    return n * 6 * scale;
}

void TFT_DrawStringCenter(int16_t y, const char *s, uint16_t fg, uint16_t bg, uint8_t scale)
{
    TFT_DrawString((TFT_WIDTH - TFT_StringWidth(s, scale)) / 2, y, s, fg, bg, scale);
}
