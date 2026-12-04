#ifndef HZ26_MCU_LED_H
#define HZ26_MCU_LED_H

#include <3ds/types.h>
#include <stdint.h>

void hz_led_init(void);
void hz_led_exit(void);
void hz_led_solid(uint8_t r, uint8_t g, uint8_t b);
void hz_led_off(void);

#endif // HZ26_MCU_LED_H
