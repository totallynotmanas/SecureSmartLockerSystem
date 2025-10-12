#include "stm32f4xx.h"

#define LED_PIN     13
#define SENSOR_PIN  12
#define LCD_RS_PIN   0     // PB0
#define LCD_EN_PIN   1     // PB1

// data pins: A0,A1,A4,A5,A6,A7,A10,A11
#define LCD_DATA_PINS_MASK ((1<<0)|(1<<1)|(1<<4)|(1<<5)|(1<<6)|(1<<7)|(1<<10)|(1<<11))



volatile uint32_t msTicks = 0;
volatile uint32_t inactiveSeconds = 0;
volatile uint8_t goToSleep = 0;

#define STABLE_THRESHOLD 5
volatile uint8_t stableCounter = 0;

void SysTick_Handler(void) {
    msTicks++;

    // every 1 second
    if ((msTicks % 1000) == 0 && !goToSleep) {
        // Active-low sensor ? LOW = active, HIGH = idle
        if (!(GPIOB->IDR & (1U << SENSOR_PIN))) {  // sensor active
            stableCounter++;
            if (stableCounter >= STABLE_THRESHOLD) {
                inactiveSeconds = 0;   // reset idle timer
            }
        } else {  // sensor idle
            stableCounter = 0;
            inactiveSeconds++;         // count idle time
        }

        // After 60 seconds idle ? sleep
        if (inactiveSeconds >= 60) {
            goToSleep = 1;
        }
    }
}

static void delay_ms(uint32_t ms) {
    uint32_t start = msTicks;
    while ((msTicks - start) < ms) { __NOP(); }
}

void EXTI15_10_IRQHandler(void) {
    if (EXTI->PR & (1U << SENSOR_PIN)) {
        EXTI->PR |= (1U << SENSOR_PIN);
        goToSleep = 0; // wake up
        GPIOC->ODR &= ~(1U << LED_PIN); // LED ON (active-low)
    }
}

static void EXTI_Config(void) {
    RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    SYSCFG->EXTICR[3] &= ~(0xF << 0);
    SYSCFG->EXTICR[3] |= (0x1 << 0); // EXTI12 -> PB12

    EXTI->IMR  |= (1U << SENSOR_PIN);
    EXTI->RTSR |= (1U << SENSOR_PIN); // Rising edge = wake-up
    NVIC_EnableIRQ(EXTI15_10_IRQn);
}

static void enter_sleep_blocking(void) {
    GPIOC->ODR |= (1U << LED_PIN);  // LED OFF before sleep
    SysTick->CTRL &= ~SysTick_CTRL_TICKINT_Msk; // stop SysTick to save power

    SCB->SCR |= SCB_SCR_SLEEPDEEP_Msk; // deep sleep (STOP)

    while (goToSleep) {
        __WFI(); // wait for EXTI to wake
    }

    // Woke up here
    SCB->SCR &= ~SCB_SCR_SLEEPDEEP_Msk;
    SysTick->CTRL |= SysTick_CTRL_TICKINT_Msk;

    inactiveSeconds = 0;
    stableCounter = 0;

    GPIOC->ODR &= ~(1U << LED_PIN); // LED ON again
}

static inline void lcd_enable_pulse(void) {
    GPIOB->BSRR = (1 << LCD_EN_PIN);          // EN = 1
    delay_ms(1);                              // enable pulse width ≥ 450ns → 1ms is safe
    GPIOB->BSRR = (1 << (LCD_EN_PIN + 16));   // EN = 0
}

// send command or data
static void lcd_send(uint8_t val, uint8_t is_data) {
    if (is_data)
        GPIOB->BSRR = (1 << LCD_RS_PIN);      // RS=1
    else
        GPIOB->BSRR = (1 << (LCD_RS_PIN + 16)); // RS=0

    // clear data bits
    GPIOA->ODR &= ~LCD_DATA_PINS_MASK;

    // map bits to A0,A1,A4,A5,A6,A7,A10,A11
    GPIOA->ODR |= ((val & 0x03) << 0) |       // D0–D1 → A0–A1
                  ((val & 0x3C) << 2) |       // D2–D5 → A4–A7
                  ((val & 0xC0) << 4);        // D6–D7 → A10–A11

    lcd_enable_pulse();
    delay_ms(2);  // command settling time
}

static inline void lcd_command(uint8_t cmd) { lcd_send(cmd, 0); }
static inline void lcd_data(uint8_t data)    { lcd_send(data, 1); }

void lcd_clear(void) {
    lcd_command(0x01);  // clear display
    delay_ms(2);        // execution time ~1.64ms
}

void lcd_set_cursor(uint8_t row, uint8_t col) {
    uint8_t addr = (row == 0 ? 0x00 : 0x40) + col;
    lcd_command(0x80 | addr);
}

void lcd_print(const char *str) {
    while (*str) lcd_data(*str++);
}

void lcd_init(void) {
    // enable GPIOA and GPIOB clocks
    RCC->AHB1ENR |= (RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN);

    // configure A0,A1,A4,A5,A6,A7,A10,A11 as outputs
    GPIOA->MODER |= (1<<(0*2)) | (1<<(1*2)) | (1<<(4*2)) | (1<<(5*2)) |
                    (1<<(6*2)) | (1<<(7*2)) | (1<<(10*2)) | (1<<(11*2));

    // configure PB0, PB1 as outputs
    GPIOB->MODER |= (1<<(LCD_RS_PIN*2)) | (1<<(LCD_EN_PIN*2));

    delay_ms(20);       // >15ms after VCC rises to 4.5V

    // initialization sequence (8-bit mode)
    lcd_command(0x38);  // function set: 8-bit, 2 lines, 5x8 font
    delay_ms(5);
    lcd_command(0x38);
    delay_ms(1);
    lcd_command(0x38);

    lcd_command(0x0C);  // display ON, cursor OFF, blink OFF
    lcd_clear();
    lcd_command(0x06);  // entry mode: increment, no shift
}

int main(void) {
    // Enable GPIO clocks
    RCC->AHB1ENR |= (1U << 1) | (1U << 2);

    // PB12 input with pull-up (for active-low sensor)
    GPIOB->MODER &= ~(3U << (SENSOR_PIN * 2));
    GPIOB->PUPDR &= ~(3U << (SENSOR_PIN * 2));
    GPIOB->PUPDR |=  (1U << (SENSOR_PIN * 2)); // pull-up

    // PC13 output (active-low LED)
    GPIOC->MODER &= ~(3U << (LED_PIN * 2));
    GPIOC->MODER |=  (1U << (LED_PIN * 2));
    GPIOC->ODR &= ~(1U << LED_PIN); // LED ON at startup

    // SysTick @ 1ms for 16 MHz clock
    SysTick_Config(16000000UL / 1000UL);

    // Setup EXTI for PB12
    EXTI_Config();

    lcd_init();
    lcd_print("Hello World!\n");
    lcd_set_cursor(1, 0);
    lcd_print("stm32f4 rocks");


    while (1) {
        if (!goToSleep) {
            if (inactiveSeconds < 50) {
                GPIOC->ODR ^= (1U << LED_PIN);  // normal blink
                delay_ms(500);
            } else {
                GPIOC->ODR ^= (1U << LED_PIN);  // faster blink (last 10s)
                delay_ms(125);
            }
        } else {
            enter_sleep_blocking();
        }
    }
}
