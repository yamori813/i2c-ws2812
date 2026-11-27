#include <stdint.h>

#define LED_COUNT 7
#define BUF_SIZE  (LED_COUNT * 3)
#define I2C_ADDR  0x40

// レジスタ定義（抜粋・CMSISD利用時はLPC8xx.hに置換可）
#define SYSCON_BASE   0x40048000
#define SWM_BASE      0x4000C000
#define I2C_BASE      0x40050000
#define GPIO_BASE     0xA0000000
#define NVIC_ISER     (*(volatile uint32_t *)0xE000E100)
#define NVIC_ICPR     (*(volatile uint32_t *)0xE000E180)

#define FLASHCFG      (*(volatile uint32_t *)(0x40040010))

#define SYSPLLCLKSEL  (*(volatile uint32_t *)(SYSCON_BASE + 0x040))
#define SYSPLLCLKUEN  (*(volatile uint32_t *)(SYSCON_BASE + 0x044))
#define PDRUNCFG      (*(volatile uint32_t *)(SYSCON_BASE + 0x238))
#define SYSAHBCLKCTRL (*(volatile uint32_t *)(SYSCON_BASE + 0x080))
#define PRESETCTRL    (*(volatile uint32_t *)(SYSCON_BASE + 0x004))
#define SYSPLLCTRL    (*(volatile uint32_t *)(SYSCON_BASE + 0x008))
#define SYSPLLSTAT    (*(volatile uint32_t *)(SYSCON_BASE + 0x00C))
#define MAINCLKSEL    (*(volatile uint32_t *)(SYSCON_BASE + 0x070))
#define MAINCLKUEN    (*(volatile uint32_t *)(SYSCON_BASE + 0x074))
#define SYSAHBCLKDIV  (*(volatile uint32_t *)(SYSCON_BASE + 0x078))

#define PINASSIGN7    (*(volatile uint32_t *)(SWM_BASE + 0x01C))
#define PINASSIGN8    (*(volatile uint32_t *)(SWM_BASE + 0x020))

#define I2C_CFG       (*(volatile uint32_t *)(I2C_BASE + 0x000))
#define I2C_STAT      (*(volatile uint32_t *)(I2C_BASE + 0x004))
#define I2C_INTENSET  (*(volatile uint32_t *)(I2C_BASE + 0x008))
#define I2C_MSTCTL    (*(volatile uint32_t *)(I2C_BASE + 0x020))
#define I2C_SLVCTL    (*(volatile uint32_t *)(I2C_BASE + 0x040))
#define I2C_SLVDAT    (*(volatile uint32_t *)(I2C_BASE + 0x044))
#define I2C_SLVADR0   (*(volatile uint32_t *)(I2C_BASE + 0x048))

#define GPIO_DIR0     (*(volatile uint32_t *)(GPIO_BASE + 0x2000))
#define GPIO_SET0     (*(volatile uint32_t *)(GPIO_BASE + 0x2200))
#define GPIO_CLR0     (*(volatile uint32_t *)(GPIO_BASE + 0x2280))
#define GPIO_NOT0     (*(volatile uint32_t *)(GPIO_BASE + 0x2300))

volatile uint8_t led_buf[BUF_SIZE]; // GRB順
volatile uint8_t rx_idx = 0;
volatile uint8_t update_req = 0;

// 30MHz クロック初期化 (IRC 12MHz -> PLL M=5, P=2 -> 60MHz -> div2 = 30MHz)
static void clock_init_30mhz(void) {
    FLASHCFG = (FLASHCFG  & ~0x03) | 0x01;
    SYSPLLCLKSEL = 0;
    SYSPLLCLKUEN = 0;
    SYSPLLCLKUEN = 1;
    SYSPLLCTRL = (4 << 0) | (1 << 5); // MSEL=4 (M=5), PSEL=1 (P=2)
    PDRUNCFG &= ~(1 << 7);
    while (!(SYSPLLSTAT & 1));
    MAINCLKSEL = 3; // PLL output
    MAINCLKUEN = 0;
    MAINCLKUEN = 1;
    SYSAHBCLKDIV = 1; // 60MHz / 2 = 30MHz
}

// WS2812 1バイト送信 (30MHz = 33.3ns/cycle)
// T0H: ~0.4us (12cycles), T1H: ~0.8us (24cycles), Total: ~1.25us (38cycles)
static inline void ws2812_send_byte(uint8_t b) {
    for (int i = 7; i >= 0; i--) {
        if (b & (1 << i)) {
            GPIO_SET0 = (1 << 1); // PIO0_1 HIGH
            __asm volatile (
                "nop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\n"
                "nop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\n"
            );
            GPIO_CLR0 = (1 << 1); // PIO0_1 LOW
            __asm volatile (
                "nop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\n"
                "nop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\n"
            );
        } else {
            GPIO_SET0 = (1 << 1); // PIO0_1 HIGH
            __asm volatile (
                "nop\n"
            );
            GPIO_CLR0 = (1 << 1); // PIO0_1 LOW
            __asm volatile (
                "nop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\n"
                "nop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\n"
            );
        }
    }
}

static void ws2812_show(void) {
    __asm volatile ("cpsid i"); // 割り込み禁止
    for (int i = 0; i < BUF_SIZE; i++) {
        ws2812_send_byte(led_buf[i]);
    }
    __asm volatile ("cpsie i"); // 割り込み許可
    // リセット期間 (>50us)
    for (volatile int d = 0; d < 400; d++) __asm volatile ("nop");
}

void I2C_IRQHandler(void) {
    uint32_t stat = I2C_STAT;

    // スレーブペンディング割り込み (bit 8)
    if (stat & (1 << 8)) {
        uint32_t state = (stat >> 9) & 0x3;
        if (state == 0) { // アドレス受信
            rx_idx = 0;
            I2C_SLVCTL = (1 << 0); // SLVCONTINUE
        } else if (state == 1) { // データ受信
            I2C_SLVCTL = (1 << 0); // SLVCONTINUE
            uint8_t data = (uint8_t)I2C_SLVDAT;
            if (rx_idx < BUF_SIZE) {
                led_buf[rx_idx++] = data;
            }
            I2C_SLVCTL = (1 << 0); // SLVCONTINUE
            if (rx_idx == BUF_SIZE) {
               update_req = 1;
               rx_idx = 99;
            }
        } else {
            I2C_SLVCTL = (1 << 0);
        }
    }

/*
    // スレーブ選択解除 (STOP検出: bit 11)
    if (stat & (1 << 11)) {
        I2C_STAT = (1 << 11); // フラグクリア
        if (rx_idx > 0) {
            update_req = 1;
        }
    }
*/
}

int main(void) {
    clock_init_30mhz();

    // クロック有効化: SWM(bit7), GPIO(bit6), I2C(bit5)
    SYSAHBCLKCTRL |= (1 << 7) | (1 << 6) | (1 << 5);
    PRESETCTRL &= ~(1 << 6); // I2Cリセット
    PRESETCTRL |=  (1 << 6);

    // SWM設定: PIO0_0(8) = I2C_SDA, PIO0_4(2) = I2C_SCL
    PINASSIGN7 = (PINASSIGN7 & 0x00FFFFFF) | (0 << 24); // I2C_SDA -> PIO0_0
    PINASSIGN8 = (PINASSIGN8 & 0xFFFFFF00) | (4 << 0);  // I2C_SCL -> PIO0_4

    // PIO0_1(5) を出力に設定 (WS2812)
    GPIO_DIR0 |= (1 << 1);
    GPIO_CLR0 = (1 << 1);
//    GPIO_SET0 = (1 << 1);

    // I2Cスレーブ初期化
    I2C_SLVADR0 = (I2C_ADDR << 1); // bit0=0 で有効化
    I2C_CFG = (1 << 1);            // SLVEN
    I2C_INTENSET = (1 << 8); // SLVPENDING | SLVDESEL
    NVIC_ISER = (1 << 8);          // IRQ8 (I2C) 有効化

    while (1) {
        if (update_req == 1) {
//GPIO_NOT0 = (1 << 1);
            update_req = 0;
            ws2812_show();
        }
    }
}

