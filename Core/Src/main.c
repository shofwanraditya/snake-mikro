/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Snake Game STM32F411CEU6 (LCD TFT SPI + 4 tombol + KEY + buzzer)
  ******************************************************************************
  * Fitur sesuai proposal Kelompok 8:
  *   - Menu: pilih level (Easy 200 ms, Normal 140 ms, Hard 90 ms per langkah)
  *     dan mode (Klasik = dinding mematikan, Tembus = keluar sisi muncul di seberang)
  *   - Makanan biasa +1 poin, makanan bonus tiap 5 makanan (+5 poin, berkedip, 5 detik)
  *   - Tombol KEY (PA0): mulai, pause/resume, kembali ke menu
  *   - Nada berbeda untuk makan, makan bonus, dan game over (PWM TIM1)
  *   - High score disimpan di Flash internal (sektor 7)
  *
  * Bagian dari CubeMX (HAL): clock 100 MHz HSE+PLL, SPI1 (TFT), GPIO dasar.
  * Bagian yang diatur langsung lewat register (di USER CODE, JANGAN diaktifkan
  * di CubeMX supaya tidak dobel):
  *   - TIM3      : tick 1 ms berbasis interrupt (PSC 99, ARR 999)
  *   - EXTI0     : tombol KEY PA0, falling edge
  *   - EXTI15_10 : tombol PB12-PB15, falling edge
  *   - TIM1_CH1  : PWM buzzer di PA8 (+ TIM1_CH2 di PA9 kalau BUZZER_DUAL_PIN 1)
  *   - Debounce  : Released -> Debouncing -> Pressed, t_stable 20 ms
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "tft.h"
#include <stdlib.h>
#include <stdio.h>
#include <stdbool.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
typedef enum { DIR_UP = 0, DIR_DOWN, DIR_LEFT, DIR_RIGHT } Direction_t;

/* State machine utama (Gambar 4.5 proposal) */
typedef enum { STATE_MENU = 0, STATE_PLAY, STATE_PAUSE, STATE_GAMEOVER } GameState_t;

typedef enum { LEVEL_EASY = 0, LEVEL_NORMAL, LEVEL_HARD } Level_t;
typedef enum { MODE_KLASIK = 0, MODE_TEMBUS } Mode_t;

/* State machine debounce tombol (subbab 4.4.1 proposal) */
typedef enum { BTN_RELEASED = 0, BTN_DEBOUNCING, BTN_PRESSED } BtnState_t;

typedef struct { int8_t x; int8_t y; } Point_t;

typedef struct { uint16_t freq_hz; uint16_t ms; } Note_t;
/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* Nomor tombol (urutan array debounce) */
#define BTN_UP          0     /* PB12 */
#define BTN_DOWN        1     /* PB13 */
#define BTN_LEFT        2     /* PB14 */
#define BTN_RIGHT       3     /* PB15 */
#define BTN_KEY         4     /* PA0, tombol KEY bawaan Black Pill */
#define NUM_BTN         5
#define EV(i)           (1U << (i))

#define DEBOUNCE_MS     20    /* t_stable */

/* Buzzer pasif: kaki + ke PA8 (TIM1_CH1).
 * BUZZER_DUAL_PIN 1 -> kaki - ke PA9 (TIM1_CH2, fase berlawanan, lebih keras)
 * BUZZER_DUAL_PIN 0 -> kaki - ke GND */
#define BUZZER_DUAL_PIN 1

/* Makanan bonus */
#define BONUS_EVERY        5      /* muncul setiap 5 makanan biasa */
#define BONUS_POINTS       5
#define BONUS_LIFETIME_MS  5000
#define BONUS_BLINK_MS     250

/* High score di Flash internal (sektor 7, 0x08060000, 128 KB terakhir) */
#define HIGHSCORE_FLASH    1
#define HS_FLASH_ADDR      0x08060000UL
#define HS_FLASH_SECTOR    FLASH_SECTOR_7
#define HS_MAGIC           0xA5A50000UL

/* Parameter Arena Permainan
 *   ILI9341 320x240            -> grid 32x22, sel 10 px, header skor 20 px
 *   ST7735  160x128 landscape  -> grid 32x22, sel 5 px,  header skor 18 px
 *   ST7735  128x160 portrait   -> grid 21x23, sel 6 px,  header skor 22 px
 *                                 (sisa 2 px di kanan ikut jadi dinding) */
#if TFT_WIDTH < TFT_HEIGHT
  #define GRID_COLS     21      /* sel 6 px: 21 x 6 = 126 px */
  #define GRID_ROWS     23      /* 23 x 6 = 138 px, header 22 px */
#else
  #define GRID_COLS     32
  #define GRID_ROWS     22
#endif
#define CELL_SIZE       (TFT_WIDTH / GRID_COLS)
#define ARENA_Y_OFFSET  (TFT_HEIGHT - GRID_ROWS * CELL_SIZE)
#define MAX_SNAKE_LEN   200

#if TFT_CONTROLLER == TFT_ILI9341
  #define TEXT_SCALE    2     /* huruf 12x16 px */
  #define TITLE_SCALE   4
  #define TEXT_Y        2
  #define TEXT_MARGIN   6
#else
  #define TEXT_SCALE    1     /* huruf 6x8 px */
  #define TITLE_SCALE   2
  #define TEXT_Y        ((ARENA_Y_OFFSET - 8) / 2)   /* teks 8 px di tengah header */
  #define TEXT_MARGIN   3
#endif

/* Warna permainan (RGB565) */
#define RGB565(r, g, b)  ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define C_FIELD_A    RGB565(10, 26, 18)     /* lantai arena, papan catur */
#define C_FIELD_B    RGB565(16, 36, 26)
#define C_MENU_BG    RGB565(8, 12, 22)
#define C_PANEL      RGB565(18, 26, 46)
#define C_HEADER     RGB565(16, 24, 52)
#define C_ACCENT     RGB565(90, 230, 100)   /* hijau terang */
#define C_TEXT_DIM   RGB565(140, 150, 175)
#define C_BODY       RGB565(46, 170, 70)
#define C_BODY_HI    RGB565(140, 235, 140)
#define C_HEAD       RGB565(90, 235, 100)
#define C_EYE        COLOR_WHITE
#define C_PUPIL      COLOR_BLACK
#define C_APPLE      RGB565(235, 45, 45)
#define C_APPLE_HI   RGB565(255, 180, 180)
#define C_STEM       RGB565(130, 80, 30)
#define C_LEAF       RGB565(70, 210, 70)
#define C_GOLD       RGB565(255, 200, 40)
#define C_GOLD_HI    RGB565(255, 250, 210)
#define C_BRICK      RGB565(160, 75, 50)    /* dinding mode Klasik */
#define C_MORTAR     RGB565(70, 32, 22)
#define C_PORTAL_BG  RGB565(12, 22, 44)     /* tepi mode Tembus */
#define C_PORTAL     RGB565(90, 190, 255)
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
SPI_HandleTypeDef hspi1;

/* USER CODE BEGIN PV */
static Point_t snake[MAX_SNAKE_LEN];
static uint16_t snake_len = 3;
static Direction_t current_dir = DIR_RIGHT;
static Direction_t next_dir = DIR_RIGHT;
static Point_t food;
static Point_t bonus;
static bool bonus_active = false;
static bool bonus_visible = false;
static uint32_t bonus_blink_tick = 0;
static uint16_t food_eaten = 0;

static uint16_t score = 0;
static uint16_t high_score = 0;
static bool hs_save_pending = false;
static bool new_record = false;

static Level_t level = LEVEL_NORMAL;
static Mode_t mode = MODE_KLASIK;
static uint8_t menu_cursor = 0;            /* 0 = baris LEVEL, 1 = baris MODE */

static const uint16_t step_period_ms[3] = { 200, 140, 90 };
static const char *const level_name[3] = { "EASY", "NORMAL", "HARD" };
static const char *const mode_name[2]  = { "KLASIK", "TEMBUS" };

/* Variabel yang dipakai bersama oleh ISR dan loop utama -> volatile */
static volatile GameState_t game_state = STATE_MENU;
static volatile uint32_t ms_tick = 0;
static volatile uint16_t step_ms = 0;
static volatile uint16_t step_period = 140;
static volatile uint8_t  flag_step = 0;
static volatile uint16_t bonus_ms_left = 0;
static volatile uint8_t  flag_bonus_expired = 0;
static volatile uint8_t  btn_events = 0;

/* Data debounce per tombol */
static GPIO_TypeDef *const btn_port[NUM_BTN] = { GPIOB, GPIOB, GPIOB, GPIOB, GPIOA };
static const uint16_t btn_pin[NUM_BTN]  = { GPIO_PIN_12, GPIO_PIN_13, GPIO_PIN_14, GPIO_PIN_15, GPIO_PIN_0 };
static const uint8_t  btn_line[NUM_BTN] = { 12, 13, 14, 15, 0 };
static volatile BtnState_t btn_state[NUM_BTN];
static volatile uint32_t   btn_t0[NUM_BTN];
static volatile uint8_t    btn_high_cnt[NUM_BTN];

/* Antrian nada buzzer (dimainkan oleh ISR TIM3, tidak memblokir permainan) */
#define SOUND_MAX_NOTES 8
static volatile Note_t  snd_queue[SOUND_MAX_NOTES];
static volatile uint8_t snd_count = 0;
static volatile uint8_t snd_index = 0;
static volatile uint16_t snd_ms_left = 0;

/* Nada (Hz, ms). Frekuensi 1-3 kHz paling nyaring di buzzer kelompok. */
static const Note_t SND_START[] = { {1450, 90}, {1900, 90}, {2200, 150} };
static const Note_t SND_EAT[]   = { {1900, 70}, {2200, 70}, {2800, 140} };
static const Note_t SND_BONUS[] = { {2200, 70}, {2800, 70}, {2200, 70}, {2800, 180} };
static const Note_t SND_OVER[]  = { {1900, 180}, {0, 25}, {1450, 180}, {0, 25}, {1050, 380} };
static const Note_t SND_CLICK[] = { {2200, 30} };
#define SND(a) (a), (uint8_t)(sizeof(a) / sizeof((a)[0]))
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_SPI1_Init(void);
/* USER CODE BEGIN PFP */
void TIM3_IRQHandler(void);
void EXTI0_IRQHandler(void);
void EXTI15_10_IRQHandler(void);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
/* ============================================================================
 *  BUZZER: PWM TIM1 (register)
 *  TIM1 di APB2, TIMCLK = 100 MHz, PSC = 99 -> counter 1 MHz
 *  f = 1 MHz / (ARR + 1), duty 50 % -> CCR = (ARR + 1) / 2
 * ==========================================================================*/
#define OC_FORCED_LOW   ((4U << TIM_CCMR1_OC1M_Pos) | TIM_CCMR1_OC1PE | \
                         (4U << TIM_CCMR1_OC2M_Pos) | TIM_CCMR1_OC2PE)
#define OC_PWM_TONE     ((6U << TIM_CCMR1_OC1M_Pos) | TIM_CCMR1_OC1PE | \
                         (7U << TIM_CCMR1_OC2M_Pos) | TIM_CCMR1_OC2PE)   /* CH1 PWM1, CH2 PWM2 */

static void TIM1_PWM_Init(void) {
    RCC->APB2ENR |= RCC_APB2ENR_TIM1EN;
    (void)RCC->APB2ENR;

    /* PA8 -> AF1 (TIM1_CH1) */
    GPIOA->MODER  = (GPIOA->MODER & ~(3U << (8 * 2))) | (2U << (8 * 2));
    GPIOA->AFR[1] = (GPIOA->AFR[1] & ~(0xFU << 0)) | (1U << 0);
#if BUZZER_DUAL_PIN
    /* PA9 -> AF1 (TIM1_CH2), fase kebalikan PA8 */
    GPIOA->MODER  = (GPIOA->MODER & ~(3U << (9 * 2))) | (2U << (9 * 2));
    GPIOA->AFR[1] = (GPIOA->AFR[1] & ~(0xFU << 4)) | (1U << 4);
#endif

    TIM1->CR1   = 0;
    TIM1->PSC   = 99;
    TIM1->ARR   = 999;
    TIM1->CCR1  = 500;
    TIM1->CCR2  = 500;
    TIM1->CCMR1 = OC_FORCED_LOW;              /* diam */
#if BUZZER_DUAL_PIN
    TIM1->CCER  = TIM_CCER_CC1E | TIM_CCER_CC2E;
#else
    TIM1->CCER  = TIM_CCER_CC1E;
#endif
    TIM1->BDTR  = TIM_BDTR_MOE;               /* TIM1 timer advanced: wajib MOE */
    TIM1->EGR   = TIM_EGR_UG;
    TIM1->CR1   = TIM_CR1_ARPE | TIM_CR1_CEN;
}

static void Buzzer_Off(void) {
    TIM1->CCMR1 = OC_FORCED_LOW;
}

static void Buzzer_On(uint16_t freq_hz) {
    if (freq_hz == 0) { Buzzer_Off(); return; }
    uint32_t arr = 1000000UL / freq_hz - 1U;
    TIM1->ARR  = arr;
    TIM1->CCR1 = (arr + 1U) / 2U;
    TIM1->CCR2 = (arr + 1U) / 2U;
    TIM1->EGR  = TIM_EGR_UG;                  /* muat ARR/CCR baru sekarang */
    TIM1->CCMR1 = OC_PWM_TONE;
}

/* Mulai memainkan urutan nada; durasi diatur ISR TIM3 */
static void Sound_Play(const Note_t *notes, uint8_t n) {
    if (n == 0) return;
    if (n > SOUND_MAX_NOTES) n = SOUND_MAX_NOTES;
    __disable_irq();
    for (uint8_t i = 0; i < n; i++) {
        snd_queue[i].freq_hz = notes[i].freq_hz;
        snd_queue[i].ms      = notes[i].ms;
    }
    snd_count   = n;
    snd_index   = 0;
    snd_ms_left = notes[0].ms;
    Buzzer_On(notes[0].freq_hz);
    __enable_irq();
}

static bool Sound_Busy(void) {
    return snd_count != 0;
}

/* Dipanggil ISR TIM3 setiap 1 ms */
static void Sound_Tick(void) {
    if (snd_count == 0) return;
    if (snd_ms_left > 0) snd_ms_left--;
    if (snd_ms_left == 0) {
        snd_index++;
        if (snd_index >= snd_count) {
            snd_count = 0;
            Buzzer_Off();
        } else {
            snd_ms_left = snd_queue[snd_index].ms;
            Buzzer_On(snd_queue[snd_index].freq_hz);
        }
    }
}

/* ============================================================================
 *  TOMBOL: EXTI falling edge + debounce (register)
 *  Released --(falling edge, EXTI)--> Debouncing
 *  Debouncing --(level 0 stabil 20 ms)--> Pressed   (event disimpan)
 *  Debouncing --(level kembali 1)-------> Released  (dianggap pantulan)
 *  Pressed --(level 1 stabil 20 ms)-----> Released  (jalur EXTI dibuka lagi)
 * ==========================================================================*/
static void Btn_Init(void) {
    /* PA0 (KEY) input pull-up; PB12-PB15 sudah input pull-up dari CubeMX */
    GPIOA->MODER &= ~(3U << (0 * 2));
    GPIOA->PUPDR  = (GPIOA->PUPDR & ~(3U << (0 * 2))) | (1U << (0 * 2));

    RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    (void)RCC->APB2ENR;
    SYSCFG->EXTICR[0] &= ~SYSCFG_EXTICR1_EXTI0;                       /* EXTI0  <- PA0 */
    SYSCFG->EXTICR[3]  = (SYSCFG->EXTICR[3] & ~0xFFFFU) | 0x1111U;   /* EXTI12..15 <- PB */

    const uint32_t mask = (1U << 0) | (0xFU << 12);
    EXTI->RTSR &= ~mask;
    EXTI->FTSR |= mask;          /* falling edge (tombol aktif low) */
    EXTI->PR    = mask;          /* bersihkan flag lama */
    EXTI->IMR  |= mask;

    for (uint8_t i = 0; i < NUM_BTN; i++) btn_state[i] = BTN_RELEASED;

    NVIC_SetPriority(EXTI0_IRQn, 1);
    NVIC_SetPriority(EXTI15_10_IRQn, 1);
    NVIC_EnableIRQ(EXTI0_IRQn);
    NVIC_EnableIRQ(EXTI15_10_IRQn);
}

/* Dipanggil dari ISR EXTI: catat waktu, tutup sementara jalur EXTI */
static void Btn_EdgeISR(uint8_t i) {
    if (btn_state[i] == BTN_RELEASED) {
        btn_state[i] = BTN_DEBOUNCING;
        btn_t0[i] = ms_tick;
        EXTI->IMR &= ~(1U << btn_line[i]);
    }
}

static void Btn_Release(uint8_t i) {
    uint32_t bit = 1U << btn_line[i];
    btn_state[i] = BTN_RELEASED;
    EXTI->PR   = bit;
    EXTI->IMR |= bit;
}

/* Dipanggil ISR TIM3 setiap 1 ms */
static void Btn_Tick(void) {
    for (uint8_t i = 0; i < NUM_BTN; i++) {
        bool high = (btn_port[i]->IDR & btn_pin[i]) != 0U;
        switch (btn_state[i]) {
        case BTN_DEBOUNCING:
            if (high) {
                Btn_Release(i);                              /* pantulan / gangguan */
            } else if ((ms_tick - btn_t0[i]) >= DEBOUNCE_MS) {
                btn_state[i] = BTN_PRESSED;
                btn_high_cnt[i] = 0;
                btn_events |= EV(i);                         /* satu tekanan = satu event */
            }
            break;
        case BTN_PRESSED:
            if (high) {
                if (++btn_high_cnt[i] >= DEBOUNCE_MS) Btn_Release(i);
            } else {
                btn_high_cnt[i] = 0;
            }
            break;
        default:
            break;
        }
    }
}

static uint8_t Btn_TakeEvents(void) {
    __disable_irq();
    uint8_t e = btn_events;
    btn_events = 0;
    __enable_irq();
    return e;
}

/* ============================================================================
 *  TIM3: tick 1 ms (register)
 *  TIMCLK = 2 x PCLK1 = 100 MHz, PSC = 99 -> 1 MHz, ARR = 999 -> 1 ms
 * ==========================================================================*/
static void TIM3_Tick_Init(void) {
    RCC->APB1ENR |= RCC_APB1ENR_TIM3EN;
    (void)RCC->APB1ENR;
    TIM3->CR1  = 0;
    TIM3->PSC  = 99;
    TIM3->ARR  = 999;
    TIM3->EGR  = TIM_EGR_UG;
    TIM3->SR   = 0;
    TIM3->DIER = TIM_DIER_UIE;
    NVIC_SetPriority(TIM3_IRQn, 2);
    NVIC_EnableIRQ(TIM3_IRQn);
    TIM3->CR1  = TIM_CR1_CEN;
}

/* ===== ISR: dibuat singkat, hanya menandai flag (pekerjaan berat di loop utama) ===== */
void TIM3_IRQHandler(void) {
    if (TIM3->SR & TIM_SR_UIF) {
        TIM3->SR = ~TIM_SR_UIF;
        ms_tick++;
        Btn_Tick();
        Sound_Tick();
        if (game_state == STATE_PLAY) {
            if (++step_ms >= step_period) {
                step_ms = 0;
                flag_step = 1;
            }
            if (bonus_ms_left > 0) {
                if (--bonus_ms_left == 0) flag_bonus_expired = 1;
            }
        }
    }
}

void EXTI0_IRQHandler(void) {
    if (EXTI->PR & (1U << 0)) {
        EXTI->PR = 1U << 0;
        Btn_EdgeISR(BTN_KEY);
    }
}

void EXTI15_10_IRQHandler(void) {
    for (uint8_t i = BTN_UP; i <= BTN_RIGHT; i++) {
        uint32_t bit = 1U << btn_line[i];
        if (EXTI->PR & bit) {
            EXTI->PR = bit;
            Btn_EdgeISR(i);
        }
    }
}

/* ============================================================================
 *  HIGH SCORE DI FLASH (opsional, FR-11)
 * ==========================================================================*/
#if HIGHSCORE_FLASH
static void HighScore_Load(void) {
    uint32_t w = *(volatile uint32_t *)HS_FLASH_ADDR;
    if ((w & 0xFFFF0000UL) == HS_MAGIC) high_score = (uint16_t)(w & 0xFFFFU);
}

static void HighScore_Save(void) {
    FLASH_EraseInitTypeDef e = {0};
    uint32_t err = 0;
    e.TypeErase    = FLASH_TYPEERASE_SECTORS;
    e.Sector       = HS_FLASH_SECTOR;
    e.NbSectors    = 1;
    e.VoltageRange = FLASH_VOLTAGE_RANGE_3;
    HAL_FLASH_Unlock();
    if (HAL_FLASHEx_Erase(&e, &err) == HAL_OK) {
        HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, HS_FLASH_ADDR, HS_MAGIC | high_score);
    }
    HAL_FLASH_Lock();
}
#endif

/* ============================================================================
 *  GAMBAR DI TFT
 *  Semua sprite digambar dari beberapa FillRect (tanpa framebuffer).
 * ==========================================================================*/
#define S CELL_SIZE

static int16_t Cell_X(Point_t p) { return p.x * S; }
static int16_t Cell_Y(Point_t p) { return ARENA_Y_OFFSET + p.y * S; }

/* Kotak dengan sudut terpotong 1 piksel (kesan membulat) */
static void Spr_Rounded(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) {
    TFT_FillRect(x + 1, y, w - 2, h, c);
    TFT_FillRect(x, y + 1, 1, h - 2, c);
    TFT_FillRect(x + w - 1, y + 1, 1, h - 2, c);
}

/* Lantai arena bermotif papan catur gelap */
static void Draw_Field(Point_t p) {
    uint16_t c = ((p.x + p.y) & 1) ? C_FIELD_A : C_FIELD_B;
    TFT_FillRect(Cell_X(p), Cell_Y(p), S, S, c);
}

static void Spr_Body(int16_t x, int16_t y) {
    int16_t hl = (S / 3 > 0) ? S / 3 : 1;
    Spr_Rounded(x, y, S, S, C_BODY);
    TFT_FillRect(x + 1, y + 1, hl, hl, C_BODY_HI);          /* kilau kecil */
}

static void Spr_Head(int16_t x, int16_t y, Direction_t d) {
    int16_t e = (S >= 6) ? 2 : 1;                             /* ukuran mata */
    int16_t ex1, ey1, ex2, ey2;
    Spr_Rounded(x, y, S, S, C_HEAD);
    switch (d) {
        case DIR_RIGHT: ex1 = ex2 = x + S - 1 - e; ey1 = y + 1; ey2 = y + S - 1 - e; break;
        case DIR_LEFT:  ex1 = ex2 = x + 1;         ey1 = y + 1; ey2 = y + S - 1 - e; break;
        case DIR_UP:    ey1 = ey2 = y + 1;         ex1 = x + 1; ex2 = x + S - 1 - e; break;
        default:        ey1 = ey2 = y + S - 1 - e; ex1 = x + 1; ex2 = x + S - 1 - e; break;
    }
    if (e == 1) {
        TFT_FillRect(ex1, ey1, 1, 1, C_PUPIL);
        TFT_FillRect(ex2, ey2, 1, 1, C_PUPIL);
    } else {
        int16_t px = (d == DIR_RIGHT) ? 1 : 0, py = (d == DIR_DOWN) ? 1 : 0;
        TFT_FillRect(ex1, ey1, e, e, C_EYE);
        TFT_FillRect(ex2, ey2, e, e, C_EYE);
        TFT_FillRect(ex1 + px, ey1 + py, 1, 1, C_PUPIL);
        TFT_FillRect(ex2 + px, ey2 + py, 1, 1, C_PUPIL);
    }
}

/* Apel merah dengan tangkai dan daun */
static void Spr_Apple(int16_t x, int16_t y, int16_t s) {
    int16_t top = (s / 4 > 0) ? s / 4 : 1;
    Spr_Rounded(x, y + top, s, s - top, C_APPLE);
    TFT_FillRect(x + s / 2 - 1, y, 1, top, C_STEM);
    if (s >= 6) TFT_FillRect(x + s / 2, y, 2, 1, C_LEAF);
    TFT_FillRect(x + 1, y + top + 1, 1, 1, C_APPLE_HI);
}

/* Permata emas untuk makanan bonus */
static void Spr_Gem(int16_t x, int16_t y, int16_t s) {
    for (int16_t i = 0; i < s; i++) {
        int16_t half = ((i < s - 1 - i) ? i : (s - 1 - i)) + 1;
        int16_t w = half * 2;
        if (w > s) w = s;
        TFT_FillRect(x + (s - w) / 2, y + i, w, 1, C_GOLD);
    }
    TFT_FillRect(x + s / 2 - 1, y + 1, 1, 1, C_GOLD_HI);
}

static void Draw_BodyCell(Point_t p)               { Draw_Field(p); Spr_Body(Cell_X(p), Cell_Y(p)); }
static void Draw_HeadCell(Point_t p, Direction_t d) { Draw_Field(p); Spr_Head(Cell_X(p), Cell_Y(p), d); }
static void Draw_AppleCell(Point_t p)              { Draw_Field(p); Spr_Apple(Cell_X(p), Cell_Y(p), S); }
static void Draw_GemCell(Point_t p)                { Draw_Field(p); Spr_Gem(Cell_X(p), Cell_Y(p), S); }

/* Dinding: bata (Klasik) atau titik portal biru (Tembus) */
static void Draw_WallCell(int8_t cx, int8_t cy) {
    int16_t x = cx * S, y = ARENA_Y_OFFSET + cy * S;
    if (mode == MODE_KLASIK) {
        TFT_FillRect(x, y, S, S, C_BRICK);
        TFT_FillRect(x, y + S - 1, S, 1, C_MORTAR);
        TFT_FillRect(x + ((cy & 1) ? S / 2 : 0), y, 1, S - 1, C_MORTAR);
    } else {
        TFT_FillRect(x, y, S, S, C_PORTAL_BG);
        if ((cx + cy) & 1) TFT_FillRect(x + S / 2 - 1, y + S / 2 - 1, 2, 2, C_PORTAL);
    }
}

static void Draw_Walls(void) {
    for (int8_t x = 0; x < GRID_COLS; x++) {
        Draw_WallCell(x, 0);
        Draw_WallCell(x, GRID_ROWS - 1);
    }
    for (int8_t y = 1; y < GRID_ROWS - 1; y++) {
        Draw_WallCell(0, y);
        Draw_WallCell(GRID_COLS - 1, y);
    }
    /* sisa piksel di kanan layar */
    if (GRID_COLS * S < TFT_WIDTH)
        TFT_FillRect(GRID_COLS * S, ARENA_Y_OFFSET, TFT_WIDTH - GRID_COLS * S,
                     TFT_HEIGHT - ARENA_Y_OFFSET, (mode == MODE_KLASIK) ? C_MORTAR : C_PORTAL_BG);
}

static void Draw_Header(void) {
    char buf[16];
    int16_t h = ARENA_Y_OFFSET;
    int16_t icon = 8 * TEXT_SCALE - 2;
    TFT_FillRect(0, 0, TFT_WIDTH, h - 1, C_HEADER);
    TFT_FillRect(0, h - 1, TFT_WIDTH, 1, C_ACCENT);

    Spr_Apple(TEXT_MARGIN, TEXT_Y, icon);
    snprintf(buf, sizeof(buf), "%u", score);
    TFT_DrawString(TEXT_MARGIN + icon + 3, TEXT_Y, buf, COLOR_WHITE, C_HEADER, TEXT_SCALE);

    TFT_DrawStringCenter(TEXT_Y, level_name[level], C_TEXT_DIM, C_HEADER, TEXT_SCALE);

    snprintf(buf, sizeof(buf), "HI %u", high_score);
    TFT_DrawString(TFT_WIDTH - TEXT_MARGIN - TFT_StringWidth(buf, TEXT_SCALE), TEXT_Y,
                   buf, C_GOLD, C_HEADER, TEXT_SCALE);
}

/* Gambar seluruh arena (saat mulai main dan setelah pause) */
static void Draw_Arena(void) {
    Draw_Header();
    for (int8_t y = 1; y < GRID_ROWS - 1; y++)
        for (int8_t x = 1; x < GRID_COLS - 1; x++) {
            Point_t p = { x, y };
            Draw_Field(p);
        }
    Draw_Walls();
    Draw_AppleCell(food);
    if (bonus_active && bonus_visible) Draw_GemCell(bonus);
    for (uint16_t i = 1; i < snake_len; i++) Draw_BodyCell(snake[i]);
    Draw_HeadCell(snake[0], current_dir);
}

/* Panel pesan di tengah arena: bingkai warna + isi gelap */
static int16_t Draw_MessageBox(int16_t bh, uint16_t border) {
    int16_t bw = (TFT_WIDTH < TFT_HEIGHT) ? (TFT_WIDTH - 4) : (TFT_WIDTH * 3 / 4);
    int16_t bx = (TFT_WIDTH - bw) / 2;
    int16_t by = ARENA_Y_OFFSET + (TFT_HEIGHT - ARENA_Y_OFFSET - bh) / 2;
    Spr_Rounded(bx, by, bw, bh, border);
    Spr_Rounded(bx + 2, by + 2, bw - 4, bh - 4, C_PANEL);
    return by;
}

static void Draw_Pause(void) {
    int16_t bh = TFT_HEIGHT * 3 / 10;
    int16_t by = Draw_MessageBox(bh, C_GOLD);
    TFT_DrawStringCenter(by + bh * 20 / 100, "PAUSE", C_GOLD, C_PANEL, TITLE_SCALE);
    TFT_DrawStringCenter(by + bh * 66 / 100, "KEY: LANJUT", COLOR_WHITE, C_PANEL, TEXT_SCALE);
}

static void Draw_GameOver(void) {
    char buf[24];
    int16_t bh = TFT_HEIGHT * 55 / 100;
    int16_t bw = (TFT_WIDTH < TFT_HEIGHT) ? (TFT_WIDTH - 4) : (TFT_WIDTH * 3 / 4);
    Draw_Header();
    int16_t by = Draw_MessageBox(bh, C_APPLE);
    TFT_DrawStringCenter(by + bh * 8 / 100, "GAME OVER", C_APPLE, C_PANEL, TITLE_SCALE);
    TFT_FillRect((TFT_WIDTH - bw) / 2 + 10, by + bh * 28 / 100, bw - 20, 1, C_TEXT_DIM);
    TFT_DrawStringCenter(by + bh * 34 / 100, "SKOR", C_TEXT_DIM, C_PANEL, TEXT_SCALE);
    snprintf(buf, sizeof(buf), "%u", score);
    TFT_DrawStringCenter(by + bh * 45 / 100, buf, COLOR_WHITE, C_PANEL, TITLE_SCALE);
    if (new_record) {
        TFT_DrawStringCenter(by + bh * 68 / 100, "REKOR BARU!", C_GOLD, C_PANEL, TEXT_SCALE);
    } else {
        snprintf(buf, sizeof(buf), "HI %u", high_score);
        TFT_DrawStringCenter(by + bh * 68 / 100, buf, C_GOLD, C_PANEL, TEXT_SCALE);
    }
    TFT_DrawStringCenter(by + bh * 83 / 100, "KEY: KE MENU", C_ACCENT, C_PANEL, TEXT_SCALE);
}

/* ----- Menu ----- */
#if (TFT_WIDTH < TFT_HEIGHT) && (TFT_CONTROLLER == TFT_ST7735)
  #define MENU_TITLE_SCALE  3
#else
  #define MENU_TITLE_SCALE  TITLE_SCALE
#endif
#define MENU_ROW_Y(r)   ((r) == 0 ? (TFT_HEIGHT * 47 / 100) : (TFT_HEIGHT * 61 / 100))

static void Draw_MenuRow(uint8_t row) {
    char buf[16];
    int16_t y = MENU_ROW_Y(row);
    int16_t h = 8 * TEXT_SCALE + 8;
    bool sel = (menu_cursor == row);
    uint16_t fill = sel ? C_PANEL : C_MENU_BG;
    Spr_Rounded(4, y - 4, TFT_WIDTH - 8, h, sel ? C_ACCENT : C_PANEL);
    Spr_Rounded(5, y - 3, TFT_WIDTH - 10, h - 2, fill);
    TFT_DrawString(10, y, row == 0 ? "LEVEL" : "MODE", sel ? COLOR_WHITE : C_TEXT_DIM, fill, TEXT_SCALE);
    snprintf(buf, sizeof(buf), "<%s>", row == 0 ? level_name[level] : mode_name[mode]);
    TFT_DrawString(TFT_WIDTH - 10 - TFT_StringWidth(buf, TEXT_SCALE), y, buf,
                   sel ? C_GOLD : C_TEXT_DIM, fill, TEXT_SCALE);
}

static void Draw_Menu(void) {
    char buf[16];
    TFT_FillScreen(C_MENU_BG);

    /* hiasan: ular kecil mengejar apel */
    int16_t n = 8, x0 = (TFT_WIDTH - (n + 2) * S) / 2, y0 = TFT_HEIGHT * 5 / 100;
    for (int16_t i = 0; i < n - 1; i++) Spr_Body(x0 + i * S, y0);
    Spr_Head(x0 + (n - 1) * S, y0, DIR_RIGHT);
    Spr_Apple(x0 + (n + 1) * S, y0, S);

    TFT_DrawStringCenter(TFT_HEIGHT * 14 / 100, "SNAKE", C_ACCENT, C_MENU_BG, MENU_TITLE_SCALE);
    snprintf(buf, sizeof(buf), "HI %u", high_score);
    TFT_DrawStringCenter(TFT_HEIGHT * 34 / 100, buf, C_GOLD, C_MENU_BG, TEXT_SCALE);

    Draw_MenuRow(0);
    Draw_MenuRow(1);

    TFT_DrawStringCenter(TFT_HEIGHT * 77 / 100, "ATAS/BAWAH: PILIH", C_TEXT_DIM, C_MENU_BG, TEXT_SCALE);
    TFT_DrawStringCenter(TFT_HEIGHT * 84 / 100, "KIRI/KANAN: UBAH", C_TEXT_DIM, C_MENU_BG, TEXT_SCALE);
    TFT_DrawStringCenter(TFT_HEIGHT * 92 / 100, "KEY: MULAI", C_ACCENT, C_MENU_BG, TEXT_SCALE);
}

/* ============================================================================
 *  LOGIKA PERMAINAN
 * ==========================================================================*/
static bool Point_Eq(Point_t a, Point_t b) {
    return a.x == b.x && a.y == b.y;
}

/* Cari sel kosong acak di dalam dinding (tidak di ular / makanan / bonus) */
static Point_t Random_FreeCell(void) {
    Point_t p = { 1, 1 };
    for (uint16_t attempt = 0; attempt < 500; attempt++) {
        p.x = (int8_t)((rand() % (GRID_COLS - 2)) + 1);
        p.y = (int8_t)((rand() % (GRID_ROWS - 2)) + 1);
        bool ok = !Point_Eq(p, food) && !(bonus_active && Point_Eq(p, bonus));
        for (uint16_t i = 0; ok && i < snake_len; i++) {
            if (Point_Eq(p, snake[i])) ok = false;
        }
        if (ok) break;
    }
    return p;
}

static void Snake_ResetGame(void) {
    srand(ms_tick ^ SysTick->VAL);
    snake_len = 3;
    snake[0].x = 10; snake[0].y = GRID_ROWS / 2;
    snake[1].x = 9;  snake[1].y = GRID_ROWS / 2;
    snake[2].x = 8;  snake[2].y = GRID_ROWS / 2;
    current_dir = DIR_RIGHT;
    next_dir = DIR_RIGHT;
    score = 0;
    food_eaten = 0;
    bonus_active = false;
    food.x = -1; food.y = -1;
    food = Random_FreeCell();

    __disable_irq();
    bonus_ms_left = 0;
    flag_bonus_expired = 0;
    step_period = step_period_ms[level];
    step_ms = 0;
    flag_step = 0;
    __enable_irq();
}

/* Arah dari tombol; arah berbalik 180 derajat ditolak */
static void Handle_Direction(uint8_t ev) {
    if ((ev & EV(BTN_UP))    && current_dir != DIR_DOWN)  next_dir = DIR_UP;
    if ((ev & EV(BTN_DOWN))  && current_dir != DIR_UP)    next_dir = DIR_DOWN;
    if ((ev & EV(BTN_LEFT))  && current_dir != DIR_RIGHT) next_dir = DIR_LEFT;
    if ((ev & EV(BTN_RIGHT)) && current_dir != DIR_LEFT)  next_dir = DIR_RIGHT;
}

static void Spawn_Bonus(void) {
    bonus = Random_FreeCell();
    bonus_active = true;
    bonus_visible = true;
    bonus_blink_tick = ms_tick;
    __disable_irq();
    bonus_ms_left = BONUS_LIFETIME_MS;
    flag_bonus_expired = 0;
    __enable_irq();
    Draw_GemCell(bonus);
}

static void Remove_Bonus(void) {
    bonus_active = false;
    __disable_irq();
    bonus_ms_left = 0;
    flag_bonus_expired = 0;
    __enable_irq();
}

/* Satu langkah ular (dipanggil saat flag_step dari TIM3) */
static void Snake_Step(void) {
    current_dir = next_dir;
    Point_t nh = snake[0];
    switch (current_dir) {
        case DIR_UP:    nh.y--; break;
        case DIR_DOWN:  nh.y++; break;
        case DIR_LEFT:  nh.x--; break;
        case DIR_RIGHT: nh.x++; break;
    }

    bool hit = false;
    if (mode == MODE_TEMBUS) {
        /* keluar dari satu sisi, muncul di sisi seberang */
        if (nh.x < 1) nh.x = GRID_COLS - 2; else if (nh.x > GRID_COLS - 2) nh.x = 1;
        if (nh.y < 1) nh.y = GRID_ROWS - 2; else if (nh.y > GRID_ROWS - 2) nh.y = 1;
    } else {
        hit = (nh.x < 1 || nh.x > GRID_COLS - 2 || nh.y < 1 || nh.y > GRID_ROWS - 2);
    }

    bool ate_food  = Point_Eq(nh, food);
    bool ate_bonus = bonus_active && Point_Eq(nh, bonus);
    bool grow = (ate_food || ate_bonus) && (snake_len < MAX_SNAKE_LEN);

    /* tabrakan badan sendiri (kalau tidak tumbuh, ekor ikut bergeser) */
    uint16_t check_len = grow ? snake_len : (uint16_t)(snake_len - 1);
    for (uint16_t i = 0; i < check_len && !hit; i++) {
        if (Point_Eq(snake[i], nh)) hit = true;
    }

    if (hit) {
        new_record = (score > high_score);
        if (new_record) {
            high_score = score;
            hs_save_pending = true;
        }
        game_state = STATE_GAMEOVER;
        Remove_Bonus();
        Draw_GameOver();
        Sound_Play(SND(SND_OVER));
        return;
    }

    Point_t old_tail = snake[snake_len - 1];
    if (grow) snake_len++;
    for (int16_t i = snake_len - 1; i > 0; i--) snake[i] = snake[i - 1];
    snake[0] = nh;

    /* gambar perubahan saja (tanpa framebuffer) */
    if (!grow) Draw_Field(old_tail);
    Draw_BodyCell(snake[1]);
    Draw_HeadCell(snake[0], current_dir);

    if (ate_food) {
        score += 1;
        food_eaten++;
        food = Random_FreeCell();
        Draw_AppleCell(food);
        if ((food_eaten % BONUS_EVERY) == 0 && !bonus_active) Spawn_Bonus();
        Draw_Header();
        Sound_Play(SND(SND_EAT));
    } else if (ate_bonus) {
        score += BONUS_POINTS;
        Remove_Bonus();
        Draw_Header();
        Sound_Play(SND(SND_BONUS));
    }
}

/* Makanan bonus berkedip dan hilang setelah 5 detik */
static void Bonus_Update(void) {
    if (!bonus_active) return;
    if (flag_bonus_expired) {
        Remove_Bonus();
        Draw_Field(bonus);
        return;
    }
    if ((ms_tick - bonus_blink_tick) >= BONUS_BLINK_MS) {
        bonus_blink_tick = ms_tick;
        bonus_visible = !bonus_visible;
        if (bonus_visible) Draw_GemCell(bonus);
        else               Draw_Field(bonus);
    }
}

static void Start_Game(void) {
    Snake_ResetGame();
    Draw_Arena();
    game_state = STATE_PLAY;
    Sound_Play(SND(SND_START));
}

static void Menu_Update(uint8_t ev) {
    if (ev & EV(BTN_KEY)) {
        Start_Game();
        return;
    }
    if (ev & (EV(BTN_UP) | EV(BTN_DOWN))) {
        menu_cursor ^= 1U;
        Draw_MenuRow(0);
        Draw_MenuRow(1);
        Sound_Play(SND(SND_CLICK));
    }
    if (ev & (EV(BTN_LEFT) | EV(BTN_RIGHT))) {
        bool right = (ev & EV(BTN_RIGHT)) != 0U;
        if (menu_cursor == 0) {
            level = (Level_t)(right ? (level + 1) % 3 : (level + 2) % 3);
        } else {
            mode = (mode == MODE_KLASIK) ? MODE_TEMBUS : MODE_KLASIK;
        }
        Draw_MenuRow(menu_cursor);
        Sound_Play(SND(SND_CLICK));
    }
}

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_SPI1_Init();
  /* USER CODE BEGIN 2 */
  TFT_Init();
  TIM1_PWM_Init();       /* buzzer PWM di PA8 (dan PA9) */
  Btn_Init();            /* PA0 + PB12-PB15, EXTI falling edge */
#if HIGHSCORE_FLASH
  HighScore_Load();
#endif
  TIM3_Tick_Init();      /* tick 1 ms, mulai berjalan */
  Draw_Menu();
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    uint8_t ev = Btn_TakeEvents();

    switch (game_state) {
    case STATE_MENU:
        Menu_Update(ev);
        break;

    case STATE_PLAY:
        if (ev & EV(BTN_KEY)) {                 /* KEY: pause */
            game_state = STATE_PAUSE;
            Draw_Pause();
            Sound_Play(SND(SND_CLICK));
            break;
        }
        Handle_Direction(ev);
        if (flag_step) {
            flag_step = 0;
            Snake_Step();
        }
        if (game_state == STATE_PLAY) Bonus_Update();
        break;

    case STATE_PAUSE:
        if (ev & EV(BTN_KEY)) {                 /* KEY: lanjut */
            __disable_irq();
            step_ms = 0;
            flag_step = 0;
            __enable_irq();
            Draw_Arena();
            game_state = STATE_PLAY;
            Sound_Play(SND(SND_CLICK));
        }
        break;

    case STATE_GAMEOVER:
#if HIGHSCORE_FLASH
        /* simpan high score setelah nada game over selesai (erase flash ~1 detik) */
        if (hs_save_pending && !Sound_Busy()) {
            hs_save_pending = false;
            HighScore_Save();
        }
#endif
        if (ev & EV(BTN_KEY)) {                 /* KEY: kembali ke menu */
            game_state = STATE_MENU;
            Draw_Menu();
        }
        break;
    }
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 25;
  RCC_OscInitStruct.PLL.PLLN = 200;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 4;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_3) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief SPI1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_SPI1_Init(void)
{

  /* USER CODE BEGIN SPI1_Init 0 */

  /* USER CODE END SPI1_Init 0 */

  /* USER CODE BEGIN SPI1_Init 1 */

  /* USER CODE END SPI1_Init 1 */
  /* SPI1 parameter configuration*/
  hspi1.Instance = SPI1;
  hspi1.Init.Mode = SPI_MODE_MASTER;
  hspi1.Init.Direction = SPI_DIRECTION_2LINES;
  hspi1.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi1.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi1.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi1.Init.NSS = SPI_NSS_SOFT;
  hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_4;
  hspi1.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi1.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi1.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi1.Init.CRCPolynomial = 10;
  if (HAL_SPI_Init(&hspi1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SPI1_Init 2 */

  /* USER CODE END SPI1_Init 2 */

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4|GPIO_PIN_8, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0|GPIO_PIN_1, GPIO_PIN_RESET);

  /*Configure GPIO pins : PA4 (TFT_CS) PA8 (BUZZER) */
  GPIO_InitStruct.Pin = GPIO_PIN_4|GPIO_PIN_8;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pins : PB0 (TFT_DC) PB1 (TFT_RST) */
  GPIO_InitStruct.Pin = GPIO_PIN_0|GPIO_PIN_1;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pins : PB12 PB13 PB14 PB15 (tombol) */
  GPIO_InitStruct.Pin = GPIO_PIN_12|GPIO_PIN_13|GPIO_PIN_14|GPIO_PIN_15;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}

#ifdef  USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
