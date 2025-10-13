#include "stm32f401xc.h"
#include "stdint.h"
#include <string.h>

// --- Pin connections ---
// Servo (SG90) : PB6 - TIM4_CH1
// Button       : PA4
// UART2 TX     : PA2
// UART2 RX     : PA3

void delay_ms(uint32_t ms) {
    for(uint32_t i = 0; i < ms * 4000; i++); // Approx delay for 16MHz clock
}

// ---------- UART SETUP ----------
void UART2_init(void) {
    RCC->APB1ENR |= (1U << 17);          // Enable USART2 clock
    RCC->AHB1ENR |= (1U << 0);           // Enable GPIOA clock

    // PA2 (TX) and PA3 (RX) alternate function
    GPIOA->MODER &= ~((3U << 4) | (3U << 6));
    GPIOA->MODER |=  (2U << 4) | (2U << 6);
    GPIOA->AFR[0] |= (7U << 8) | (7U << 12); // AF7 for USART2

    USART2->BRR = 0x0683;                // 9600 baud @16MHz
    USART2->CR1 |= (1U << 2) | (1U << 3); // Enable RX, TX
    USART2->CR1 |= (1U << 13);           // Enable USART2
}

void UART2_sendChar(char c) {
    while(!(USART2->SR & (1U << 7)));    // Wait till TXE=1
    USART2->DR = c;
}

void UART2_sendString(char *str) {
    while(*str) UART2_sendChar(*str++);
}

char UART2_receive(void) {
    while(!(USART2->SR & (1U << 5)));    // Wait till RXNE=1
    return USART2->DR;
}

// ---------- SERVO SETUP (TIM4 PB6) ----------
#define SERVO_PIN 6

void Servo_init(void) {
    // Enable clocks
    RCC->APB1ENR |= RCC_APB1ENR_TIM4EN;
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN;

    // PB6 -> AF2 (TIM4_CH1)
    GPIOB->MODER &= ~(3 << (SERVO_PIN * 2));
    GPIOB->MODER |=  (2 << (SERVO_PIN * 2));     // Alternate function
    GPIOB->AFR[0]  |= (2 << (SERVO_PIN * 4));    // AF2 = TIM4_CH1
    GPIOB->OSPEEDR |= (3 << (SERVO_PIN * 2));    // High speed

    // Timer setup for 50Hz (20ms period)
    TIM4->PSC = 160 - 1;    // 16MHz / 160 = 100kHz
    TIM4->ARR = 2000 - 1;   // 2000 counts = 20ms
    TIM4->CCR1 = 150;       // Neutral
    TIM4->CCMR1 |= (6 << 4); // PWM mode 1
    TIM4->CCMR1 |= TIM_CCMR1_OC1PE;
    TIM4->CCER  |= TIM_CCER_CC1E;  // Enable output
    TIM4->CR1   |= TIM_CR1_ARPE;
    TIM4->EGR  |= TIM_EGR_UG;
    TIM4->CR1  |= TIM_CR1_CEN;     // Start timer
}

void Servo_Set_Angle(uint8_t angle) {
    uint16_t pulse = 50 + ((angle * 200) / 180); // 0°–180° -> 50–250 ticks
    TIM4->CCR1 = pulse;
}

void Servo_open(void) {
    Servo_Set_Angle(180);          // Fully open
    UART2_sendString("Door Opened\r\n");
}

void Servo_close(void) {
    Servo_Set_Angle(0);            // Fully closed
    UART2_sendString("Door Closed\r\n");
    delay_ms(500);
    UART2_sendString("Locker Occupied\r\n");
}

// ---------- BUTTON SETUP ----------
void Button_init(void) {
    RCC->AHB1ENR |= (1U << 0);          // Enable GPIOA clock
    GPIOA->MODER &= ~(3U << 8);         // PA4 input
}

// ---------- MAIN ----------
int main(void) {
    UART2_init();
    Servo_init();
    Button_init();
    UART2_sendString("UART Door Control Ready\r\n");
    Servo_close();

    while(1) {
        // --- UART input (open) ---
        if(USART2->SR & (1U << 5)) {
            char c = UART2_receive();
            if(c != '\0') Servo_open();
        }

        // --- Button press (close) ---
        if(GPIOA->IDR & (1U << 4)) {     // PA4
            delay_ms(200);               // Debounce
            Servo_close();
            while(GPIOA->IDR & (1U << 4)); // Wait for release
        }
    }
}
