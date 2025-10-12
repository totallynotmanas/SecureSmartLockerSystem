#include "stm32f4xx.h"

#define LED_PIN     13
#define SENSOR_PIN  12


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

void UART2_init(void) {
    RCC->APB1ENR |= RCC_APB1ENR_USART2EN; // enable USART2 clock
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;  // enable GPIOA clock

    // PA2=TX, PA3=RX alternate function
    GPIOA->MODER &= ~((3U<<4) | (3U<<6));
    GPIOA->MODER |=  ((2U<<4) | (2U<<6));
    GPIOA->AFR[0] &= ~((0xF<<8) | (0xF<<12));
    GPIOA->AFR[0] |=  ((7<<8) | (7<<12));

    USART2->BRR = 0x0683; // 9600 baud @16MHz
    USART2->CR1 |= (1<<2) | (1<<3); // enable RX, TX
    USART2->CR1 |= (1<<13);          // enable USART
}

void UART2_sendChar(char c) {
    while(!(USART2->SR & (1<<7)));
    USART2->DR = c;
}

void UART2_sendString(char *str) {
    while(*str) UART2_sendChar(*str++);
}

char UART2_receive(void) {
    while(!(USART2->SR & (1<<5)));
    return USART2->DR & 0xFF;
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
