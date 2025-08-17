//Where is the led connected?
//Port: A 
//Pin: 5
//
//Where is USART2 connected to ST-Link?
//PA2 (TX) and PA3 (RX), PA4 (CK), 
//they use AF07

#include <stdint.h>
#define MCU_INIT_SPEED      (16000000) // Controller nitial processor clock speed is 16MHz
#define PERIPH_BASE         (0x40000000UL)
#define AHB1PERIPH_OFFSET   (0x00020000UL)
#define AHB1PERIPH_BASE     (PERIPH_BASE + AHB1PERIPH_OFFSET)// 0x4000 0000 + 2 0000 = 0x4002 0000
#define GPIOA_OFFSET        (0x0000UL) //0x 0000 0000
#define GPIOA_BASE          (AHB1PERIPH_BASE + GPIOA_OFFSET) // 0x4002 0000
#define RCC_OFFSET          (0x3800UL)
#define RCC_BASE            (AHB1PERIPH_BASE + RCC_OFFSET)
#define AHB1EN_R_OFFSET     (0x30UL)
/*#define RCC_AHB1EN_R        (*(volatile uint32_t *) (RCC_BASE + AHB1EN_R_OFFSET))*/
#define MODE_R_OFFSET       (0x00UL)
/*#define GPIOA_MODE_R        (*(volatile uint32_t *) (GPIOA_BASE + MODE_R_OFFSET))*/
#define OD_R_OFFSET         (0x14UL)
/*#define GPIOA_OD_R           (*(volatile uint32_t *) (GPIOA_BASE + OD_R_OFFSET))*/
#define GPIOAEN             (1U<<0) // 0b 0000 0000 0000 0000 0000 0000 0000 0001
/*#define PIN5                (1U<<5)*/
#define PIN(x)              (1U<<x)
#define LED_PIN             (PIN(5))
#define SYSTICK_BASE        (0xE000E010)

static volatile uint32_t s_ticks; // volatile is important!!

struct gpio{
    volatile uint32_t MODER, OTYPER, OSPEEDR, PUPDR, IDR, ODR, BSRR, LCKR, AFR[2]; 
};

#define GPIOA ((struct gpio *) GPIOA_BASE)

struct rcc{
    volatile uint32_t CR, PLLCFGR, CFGR, CIR, AHB1RSTR, AHB2RSTR, reserved1[2],
    APB1RSTR, APB2RSTR, reserved2[2], AHB1ENR, AHB2ENR, reserved3[2], APB1ENR, APB2ENR, 
    reserved4[2], AHB1LPENR, AHB2LPENR, reserved5[2], APB1LPENR, APB2LPENR, reserved6[2],
    BDCR, CSR, reserved7[2], SSCGR, PLLI2SCFGR, reserved8[1], DCKCFGR;
};

#define RCC ((struct rcc *) RCC_BASE)

struct systick {
  volatile uint32_t CTRL, LOAD, VAL, CALIB;
};

#define SYSTICK ((struct systick *) SYSTICK_BASE)

struct uart {
  volatile uint32_t SR, DR, BRR, CR1, CR2, CR3, GTPR;
};

#define UART1 ((struct uart *) 0x40011000)  // Up to 100MHz
#define UART2 ((struct uart *) 0x40004400)  // Up to 50MHz
#define UART6 ((struct uart *) 0x40014000)  // Up to 100MHz

enum {GPIO_MODE_INPUT, GPIO_MODE_OUTPUT, GPIO_MODE_AF, GPIO_MODE_ANALOG};

static inline void gpio_set_mode(struct gpio *gpio, uint8_t pin, uint8_t mode) {
    // Some explanation on pin*2, basically two bits correspond to the mode,
    // of a particular pin so e.g. for pin 0, it's the first two bits, pin 1 
    // is configured by the second two bits
    gpio->MODER &= ~(3U << (pin * 2));        // Clear existing setting
    gpio->MODER |= (mode & 3) << (pin * 2);   // Set new mode
}

#define BIT(x) (1UL << (x))
#define CTRL_ENABLE (BIT(0))
#define CTRL_TICKINIT (BIT(1))
#define CTRL_CLKSOURCE (BIT(2))
#define APB2ENR_SYSCFG (BIT(14))

static inline void systick_init(uint32_t ticks) {
    if ((ticks - 1) > 0xffffff) return;  // Systick timer is 24 bit
    SYSTICK->LOAD = ticks - 1;
    SYSTICK->VAL = 0;
    SYSTICK->CTRL = CTRL_ENABLE | CTRL_TICKINIT | CTRL_CLKSOURCE;  // Enable systick (bit 0), enable SysTick exception status (bit 1), use processor clock (bit 2)
    /*RCC->APB2ENR |= APB2ENR_SYSCFG;                                // Enable SYSCFG*/
}

// t: expiration time, prd: period, now: current time. Return true if expired
uint8_t timer_expired(uint32_t *t, uint32_t prd, uint32_t now) {
    if (now + prd < *t) *t = 0;                     // Time wrapped? Reset timer
    if (*t == 0) *t = now + prd;                    // Firt poll? Set expiration
    if (*t > now) return 0;                         // Not expired yet, return
    *t = (now - *t) > prd ? now + prd : *t + prd;   // Next expiration time
    return 1;                                       // Expired, return true
}

static inline void gpio_set_af(uint16_t pin, uint8_t af_num, struct gpio * gpio) {
    int n = PIN(pin);                      // Pin number
    gpio->AFR[n >> 3] &= ~(15UL << ((n & 7) * 4));
    gpio->AFR[n >> 3] |= ((uint32_t) af_num) << ((n & 7) * 4);
}

//TODO: the github tutorial has great use of structures and macros,but uses magic numbers, try to combine these two, before going to the systick part
int main(void)
{
    // 1. Enable clock access to GPIOA
    RCC->AHB1ENR |= GPIOAEN;

    // 2. Set PA5 as output pin
    /*GPIOA_MODE_R |= (1U<<10); //Set bit 10 to 1*/
    /*GPIOA_MODE_R &=~ (1U<<11); //Set bit 11 to 0*/
    gpio_set_mode(GPIOA, 5, GPIO_MODE_OUTPUT);
    systick_init(MCU_INIT_SPEED / 1000); // 1ms is 16000 ticks at 16MHz, with this, counter value is reset every 1ms
    uint32_t period = 250;               // "period" x "time of counter value reset" (0ms as perabove) will be the period
    uint32_t timer = 0; 

    while(1)
    {
        if(timer_expired(&timer, period, s_ticks)) {
        // 3.Set PA5 to reverse of its value
            /*GPIOA_OD_R ^= LED_PIN;*/
            GPIOA->ODR ^= LED_PIN;
        }
    }
  return 0;
}

// SysTick interrupt handler
// It should increment s_ticks every time the counter value reaches 0
void SysTick_Handler(void) {
  s_ticks++;
}

// Startup code
__attribute__((naked, noreturn)) void _reset(void) {
  // memset .bss to zero, and copy .data section to RAM region
  extern long _sbss, _ebss, _sdata, _edata, _sidata;
  for (long *dst = &_sbss; dst < &_ebss; dst++) *dst = 0;
  for (long *dst = &_sdata, *src = &_sidata; dst < &_edata;) *dst++ = *src++;

  main();             // Call main()
  for (;;) (void) 0;  // Infinite loop in the case if main() returns
}

extern void _estack(void);  // Defined in link.ld

// 16 standard and 86 STM32-specific handlers
__attribute__((section(".vectors"))) void (*const tab[16 + 86])(void) = {
    _estack, _reset, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, SysTick_Handler}; // The Vector table is now filled with 0s, where handlers are not used
