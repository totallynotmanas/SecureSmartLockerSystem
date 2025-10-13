#include "stm32f4xx.h"
#include <stdint.h>
#include <stdio.h>

// ==== PIN DEFINITIONS ====
#define SENSOR_PIN 12      // PB12
#define PCF8574_ADDR 0x4E  // LCD I2C address

// Keypad rows (input with pull-up)
#define ROW0 0
#define ROW1 1
#define ROW2 4
#define ROW3 5

// Keypad cols (output)
#define COL0 6
#define COL1 7
#define COL2 8
#define COL3 11

// ==== GLOBAL VARIABLES ====
volatile uint32_t msTicks = 0;
volatile uint32_t inactiveSeconds = 0;
volatile uint8_t goToSleep = 0;
volatile uint8_t stableCounter = 0;
#define STABLE_THRESHOLD 5

#define MAX_LEN 8
char password[MAX_LEN];    // stored password
uint8_t passwordSet = 0;   // 0 = no password set yet
char entered[MAX_LEN];     // current entry buffer
uint8_t pos = 0;
uint8_t unlocked = 0;      // 1 when unlocked

void ClearEntry(void) {
    memset(entered, 0, sizeof(entered));
    pos = 0;
}

void Prompt_SetPassword(void) {
    LCD_Cmd(0x01);
    LCD_SetCursor(0,0);
    LCD_Print("Set Password:");
    LCD_SetCursor(1,0);
    ClearEntry();
}

void Prompt_EnterPassword(void) {
    LCD_Cmd(0x01);
    LCD_SetCursor(0,0);
    LCD_Print("Enter Password:");
    LCD_SetCursor(1,0);
    ClearEntry();
}

// Get password from keypad until '#' pressed. '*' clears entry.
void GetPasswordFromKeypad(char *out_buf) {
    ClearEntry();
    while (1) {
        char key = Keypad_GetKey();
        if (key) {
            if (key == '*') {
                ClearEntry();
                LCD_Cmd(0x01);
                delay_ms(250);
            } else if (key == '#') {
                entered[pos] = '\0';
                strcpy(out_buf, entered);
                delay_ms(200);
                return;
            } else if (pos < MAX_LEN-1 && key >= '0' && key <= '9') {
                entered[pos++] = key;
                LCD_Data('*');
            }
            delay_ms(200);
        }
    }
}

char keypad_map[4][4] = {
    {'1','2','3','A'},
    {'4','5','6','B'},
    {'7','8','9','C'},
    {'*','0','#','D'}
};

// ==== SYSTICK HANDLER ====
void SysTick_Handler(void) {
    msTicks++;
    if ((msTicks % 1000) == 0) {
        // only count inactivity if locked
        if (!unlocked) {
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
}

// ==== SIMPLE DELAY ====
void delay_ms(uint32_t ms) {
    uint32_t start = msTicks;
    while ((msTicks - start) < ms) __NOP();
}

// ==== UART2 INIT ====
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

// ==== I2C1 INIT (PB6=SCL, PB7=SDA, AF4, 100kHz) ====
void I2C1_Init(void) {
    RCC->AHB1ENR |= (1 << 1);  // GPIOB clock
    RCC->APB1ENR |= (1 << 21); // I2C1 clock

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

void LCD_Cmd(uint8_t cmd) { LCD_Send(cmd, 0x00); }
void LCD_Data(uint8_t data) { LCD_Send(data, 0x01); }

void LCD_Init(void) {
    delay_ms(50);
    LCD_Cmd(0x33);
    LCD_Cmd(0x32);
    LCD_Cmd(0x28);
    LCD_Cmd(0x0C);
    LCD_Cmd(0x06);
    LCD_Cmd(0x01);
    delay_ms(5);
}

void LCD_SetCursor(uint8_t row, uint8_t col) {
    uint8_t addr = (row == 0 ? 0x80 : 0xC0) + col;
    LCD_Cmd(addr);
}

void LCD_Print(char *str) {
    while (*str) LCD_Data(*str++);
}

// ==== KEYPAD FUNCTIONS ====
void Keypad_Init(void) {
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;

    // Rows input with pull-up
    GPIOA->MODER &= ~((3<< (ROW0*2)) | (3<< (ROW1*2)) | (3<< (ROW2*2)) | (3<< (ROW3*2)));
    GPIOA->PUPDR &= ~((3<< (ROW0*2)) | (3<< (ROW1*2)) | (3<< (ROW2*2)) | (3<< (ROW3*2)));
    GPIOA->PUPDR |=  ((1<< (ROW0*2)) | (1<< (ROW1*2)) | (1<< (ROW2*2)) | (1<< (ROW3*2)));

    // Columns output
    GPIOA->MODER &= ~((3<< (COL0*2)) | (3<< (COL1*2)) | (3<< (COL2*2)) | (3<< (COL3*2)));
    GPIOA->MODER |=  ((1<< (COL0*2)) | (1<< (COL1*2)) | (1<< (COL2*2)) | (1<< (COL3*2)));
}

char Keypad_GetKey(void) {
    for (int col=0; col<4; col++) {
        // Set all columns high
        GPIOA->ODR |= (1<<COL0)|(1<<COL1)|(1<<COL2)|(1<<COL3);
        // Pull current column low
        switch(col) {
            case 0: GPIOA->ODR &= ~(1<<COL0); break;
            case 1: GPIOA->ODR &= ~(1<<COL1); break;
            case 2: GPIOA->ODR &= ~(1<<COL2); break;
            case 3: GPIOA->ODR &= ~(1<<COL3); break;
        }

        // Scan rows
        if (!(GPIOA->IDR & (1<<ROW0))) return keypad_map[0][col];
        if (!(GPIOA->IDR & (1<<ROW1))) return keypad_map[1][col];
        if (!(GPIOA->IDR & (1<<ROW2))) return keypad_map[2][col];
        if (!(GPIOA->IDR & (1<<ROW3))) return keypad_map[3][col];
    }
    return 0; // no key pressed
}

// EXTI interrupt for PB12
void EXTI15_10_IRQHandler(void) {
    if (EXTI->PR & (1 << 12)) {   // check pending
        EXTI->PR |= (1 << 12);    // clear pending
        goToSleep = 0;            // wake up
        inactiveSeconds = 0;
    }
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

    // Init peripherals
    UART2_init();
    I2C1_Init();
    LCD_Init();
    Keypad_Init();

    LCD_SetCursor(0, 0);
    LCD_Print("System Starting...");
    delay_ms(1000);

    // On startup, force password set if not yet set
    if (!passwordSet) {
        Prompt_SetPassword();
        GetPasswordFromKeypad(password);
        passwordSet = 1;
        LCD_Cmd(0x01);
        LCD_SetCursor(0,0);
        LCD_Print("Saved");
        delay_ms(800);
    }

    while (1) {
        if (!goToSleep) {
            if (!unlocked) {
                Prompt_EnterPassword();
                GetPasswordFromKeypad(entered);

                if (passwordSet && strcmp(entered, password) == 0) {
                    UART2_sendChar('O');   // correct password
                    unlocked = 1;
                    LCD_Cmd(0x01);
                    LCD_SetCursor(0,0);
                    LCD_Print("Access Granted");
                    delay_ms(1000);
                } else {
                    ClearEntry(); // wrong password does nothing
                }
            } else {
                // unlocked state
                LCD_Cmd(0x01);
                LCD_SetCursor(0,0);
                LCD_Print("UNLOCKED");
                LCD_SetCursor(1,0);
                LCD_Print("D=Reset  *=Clear");

                char key = Keypad_GetKey();
                if (key) {
                    if (key == 'D') {
                        // reset password (requires current)
                        LCD_Cmd(0x01);
                        LCD_SetCursor(0,0);
                        LCD_Print("Enter Current:");
                        LCD_SetCursor(1,0);
                        GetPasswordFromKeypad(entered);
                        if (strcmp(entered, password) == 0) {
                            LCD_Cmd(0x01);
                            LCD_SetCursor(0,0);
                            LCD_Print("New Password:");
                            LCD_SetCursor(1,0);
                            GetPasswordFromKeypad(password); // overwrite
                            LCD_Cmd(0x01);
                            LCD_SetCursor(0,0);
                            LCD_Print("Pass Changed");
                            delay_ms(1000);
                        } else {
                            LCD_Cmd(0x01);
                            LCD_SetCursor(0,0);
                            LCD_Print("Wrong Current");
                            delay_ms(1000);
                        }
                    } else if (key == 'C') {
                        UART2_sendChar('C');   // close locker
                        unlocked = 0;          // go back to locked state
                        LCD_Cmd(0x01);
                        LCD_SetCursor(0,0);
                        LCD_Print("LOCKED");
                        delay_ms(800);
                    } else if (key == 'A') {
                        UART2_sendChar('T');   // request temp/humidity

                        // receive response string from locker
                        char buf[16];
                        int i = 0;
                        while (i < 15) {
                            while (!(USART2->SR & (1<<5)));  // wait RXNE
                            char c = USART2->DR;
                            if (c == '\n' || c == '\r') break; // end of response
                            buf[i++] = c;
                        }
                        buf[i] = '\0';

                        // display on LCD
                        LCD_Cmd(0x01);
                        LCD_SetCursor(0,0);
                        LCD_Print(buf);

                        delay_ms(1000);
                    }

                    delay_ms(200);
                }
            }
        } else {
            if (goToSleep) {
                LCD_Cmd(0x01);
                LCD_SetCursor(0,0);
                LCD_Print("SLEEP MODE");
                while(goToSleep) __WFI();  // wait until EXTI wakes
                unlocked = 0; // require password after sleep
            }
        }

        delay_ms(100);
}
}

