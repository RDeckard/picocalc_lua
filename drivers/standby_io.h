#pragma once

#include <stdbool.h>
#include <stdint.h>

// Negative on timeout, NACK or short transfer.
int standby_exchange(uint8_t reg, uint8_t arg);
uint32_t standby_ms(void);
void standby_delay_ms(uint32_t ms);
void standby_panel(bool on);
bool standby_claim_pin(void);
bool standby_pin_high(void);
void standby_wait_for_pin(void);
void standby_release_pin(void);
