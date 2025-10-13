#include "stm32f4xx.h"
#include <stdint.h>
#include <stdio.h>

// ==== PIN DEFINITIONS ====
#define SENSOR_PIN 12      // PB12
#define PCF8574_ADDR 0x4E  // LCD I2C address

// ==== GLOBAL VARIABLES ====
volatile uint32_t msTicks = 0;
volatile uint32_t inactiveSeconds = 0;
volatile uint8_t goToSleep = 0;
volatile uint8_t stableCounter = 0;
#define STABLE_THRESHOLD 5

// ==== SYSTICK HANDLER ====
void SysTick_Handler(void) {
    msTicks++;

    if ((msTicks % 1000) == 0 && !goToSleep) {
        if (!(GPIOB->IDR & (1U << SENSOR_PIN))) {
            stableCounter++;
            if (stableCounter >= STABLE_THRESHOLD) inactiveSeconds = 0;
        } else {
            stableCounter = 0;
            inactiveSeconds++;
        }

        if (inactiveSeconds >= 60) goToSleep = 1;
    }
}

// ==== SIMPLE DELAY ====
void delay_ms(uint32_t ms) {
    uint32_t start = msTicks;
    while ((msTicks - start) < ms) __NOP();
}

// ==== I2C1 INIT (PB6=SCL, PB7=SDA, AF4, 100kHz) ====
void I2C1_Init(void) {
    RCC->AHB1ENR |= (1 << 1);  // GPIOB clock
    RCC->APB1ENR |= (1 << 21); // I2C1 clock
		GPIOB->MODER |= (1<<26);
		GPIOB->ODR |= (1<<13);
    // PB6=SCL, PB7=SDA AF4
    GPIOB->MODER &= ~((3 << 12) | (3 << 14));
    GPIOB->MODER |= ((2 << 12) | (2 << 14));
    GPIOB->OTYPER |= (1 << 6) | (1 << 7);
    GPIOB->OSPEEDR |= (3 << 12) | (3 << 14);
    GPIOB->PUPDR |= (1 << 12) | (1 << 14);
    GPIOB->AFR[0] |= (4 << 24) | (4 << 28);

    // Reset I2C
    I2C1->CR1 |= (1 << 15);
    I2C1->CR1 &= ~(1 << 15);

    I2C1->CR2 = 16;  // PCLK1 = 16MHz
    I2C1->CCR = 80;  // 100kHz
    I2C1->TRISE = 17;
    I2C1->CR1 |= (1 << 0); // Enable I2C
}

// ==== I2C1 WRITE BYTE ====
void I2C1_Write(uint8_t addr, uint8_t data) {
    while (I2C1->SR2 & (1 << 1));    // wait bus free
    I2C1->CR1 |= (1 << 8);           // START
    while (!(I2C1->SR1 & (1 << 0))); // wait SB
    I2C1->DR = addr;                  // send address
    while (!(I2C1->SR1 & (1 << 1))); // wait ADDR
    (void)I2C1->SR2;                  // clear ADDR
    while (!(I2C1->SR1 & (1 << 7))); // wait TXE
    I2C1->DR = data;                  // send data
    while (!(I2C1->SR1 & (1 << 2))); // wait BTF
    I2C1->CR1 |= (1 << 9);           // STOP
}

// ==== LCD FUNCTIONS ====
#define LCD_BACKLIGHT 0x08
#define LCD_ENABLE    0x04

void LCD_Pulse(uint8_t data) {
    I2C1_Write(PCF8574_ADDR, data | LCD_ENABLE | LCD_BACKLIGHT);
    delay_ms(1);
    I2C1_Write(PCF8574_ADDR, (data & ~LCD_ENABLE) | LCD_BACKLIGHT);
    delay_ms(1);
}

void LCD_SendNibble(uint8_t nibble, uint8_t mode) {
    uint8_t data = nibble | mode;
    I2C1_Write(PCF8574_ADDR, data | LCD_BACKLIGHT);
    LCD_Pulse(data);
}

void LCD_Send(uint8_t value, uint8_t mode) {
    LCD_SendNibble(value & 0xF0, mode);
    LCD_SendNibble((value << 4) & 0xF0, mode);
}

void LCD_Cmd(uint8_t cmd) {
    LCD_Send(cmd, 0x00);
}

void LCD_Data(uint8_t data) {
    LCD_Send(data, 0x01);
}

void LCD_Init(void) {
    delay_ms(50);
    LCD_Cmd(0x33);
    LCD_Cmd(0x32);
    LCD_Cmd(0x28); // 2-line 4-bit
    LCD_Cmd(0x0C); // display ON
    LCD_Cmd(0x06); // entry mode
    LCD_Cmd(0x01); // clear
    delay_ms(5);
}

void LCD_SetCursor(uint8_t row, uint8_t col) {
    uint8_t addr = (row == 0 ? 0x80 : 0xC0) + col;
    LCD_Cmd(addr);
}

void LCD_Print(char *str) {
    while (*str) LCD_Data(*str++);
}

// ==== MAIN ====
int main(void) {
    // Enable GPIOB for sensor
    RCC->AHB1ENR |= (1 << 1);
    GPIOB->MODER &= ~(3 << (SENSOR_PIN * 2));
    GPIOB->PUPDR &= ~(3 << (SENSOR_PIN * 2));
    GPIOB->PUPDR |= (1 << (SENSOR_PIN * 2)); // pull-up

    // SysTick @1ms
    SysTick_Config(16000000UL / 1000UL);

    // Init I2C + LCD
    I2C1_Init();
    LCD_Init();

    LCD_SetCursor(0, 0);
    LCD_Print("System Starting...");
    delay_ms(1000);

    while (1) {
        LCD_Cmd(0x01); // clear
        if (!goToSleep) {
            LCD_SetCursor(0, 0);
            LCD_Print("Status: ACTIVE");
        } else {
            LCD_SetCursor(0, 0);
            LCD_Print("SLEEP MODE");
            __WFI();      // wait for interrupt / sleep
            goToSleep = 0;
        }
        delay_ms(1000);
    }
}
