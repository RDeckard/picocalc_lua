// Adapted from RDeckard/graphite_picocalc_gc at f7f8207, src/platform/standby*.cpp.
// Copyright (c) 2026 Teck Yian Lim. MIT license, see standby.LICENSE.

#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/spi.h"
#include "hardware/structs/pads_bank0.h"
#include "hardware/structs/watchdog.h"
#include "hardware/sync.h"
#include "pico/multicore.h"
#include "pico/time.h"

#include "lcd.h"
#include "standby_io.h"

#if PICO_RP2040
#include "hardware/pio.h"
#include "hardware/pwm.h"
#include "hardware/structs/clocks.h"
#include "hardware/structs/scb.h"
#endif

static const uint PIN = 9;
static uint32_t saved_pad;
static bool bank_enabled;

static void on_pin(void) {
	if ((gpio_get_irq_event_mask(PIN) & GPIO_IRQ_EDGE_RISE) != 0) {
		gpio_acknowledge_irq(PIN, GPIO_IRQ_EDGE_RISE);
		__sev();
	}
}

static int64_t on_check(alarm_id_t alarm, void *data) {
	(void)alarm;
	(void)data;
	__sev();
	return 0;
}

static void wait_until_released(absolute_time_t deadline) {
	// A short press stays latched until the host acknowledges it. Both
	// callbacks signal an event even if they run just before the WFE.
	while (!gpio_get(PIN) && !time_reached(deadline)) {
		__wfe();
	}
}

#if PICO_RP2040
static bool can_gate_clocks(void) {
	if ((watchdog_hw->ctrl & WATCHDOG_CTRL_ENABLE_BITS) ||
		spi_is_busy(spi0) || spi_is_busy(spi1)) {
		return false;
	}
	for (uint ch = 0; ch < NUM_DMA_CHANNELS; ++ch) {
		if (dma_channel_is_busy(ch)) {
			return false;
		}
	}
	return true;
}

static void sleep_until_released(absolute_time_t deadline) {
	const uint32_t saved_ctrl = scb_hw->scr;
	const uint32_t saved0 = clocks_hw->sleep_en0;
	const uint32_t saved1 = clocks_hw->sleep_en1;
	// The timer is the independent wake path. Keep UART0 and
	// enabled state machines (notably the PSRAM interface) clocked.
	uint32_t mask = CLOCKS_SLEEP_EN0_CLK_SYS_IO_BITS | CLOCKS_SLEEP_EN0_CLK_SYS_PADS_BITS |
					CLOCKS_SLEEP_EN0_CLK_SYS_SIO_BITS | CLOCKS_SLEEP_EN0_CLK_SYS_RTC_BITS |
					CLOCKS_SLEEP_EN0_CLK_RTC_RTC_BITS;
	if (pio0->ctrl & PIO_CTRL_SM_ENABLE_BITS) {
		mask |= CLOCKS_SLEEP_EN0_CLK_SYS_PIO0_BITS;
	}
	if (pio1->ctrl & PIO_CTRL_SM_ENABLE_BITS) {
		mask |= CLOCKS_SLEEP_EN0_CLK_SYS_PIO1_BITS;
	}
	if (pwm_hw->en) {
		mask |= CLOCKS_SLEEP_EN0_CLK_SYS_PWM_BITS;
	}
	clocks_hw->sleep_en0 = mask;
	clocks_hw->sleep_en1 =
		CLOCKS_SLEEP_EN1_CLK_SYS_TIMER_BITS | CLOCKS_SLEEP_EN1_CLK_SYS_WATCHDOG_BITS |
		CLOCKS_SLEEP_EN1_CLK_SYS_UART0_BITS | CLOCKS_SLEEP_EN1_CLK_PERI_UART0_BITS;
	scb_hw->scr = saved_ctrl | M0PLUS_SCR_SLEEPDEEP_BITS;
	__dsb();
	wait_until_released(deadline);
	scb_hw->scr = saved_ctrl;
	clocks_hw->sleep_en0 = saved0;
	clocks_hw->sleep_en1 = saved1;
	__dsb();
}
#endif

uint32_t standby_ms(void) {
	return to_ms_since_boot(get_absolute_time());
}

void standby_panel(bool on) {
	if (on) lcd_on();
	else lcd_off();
}

void standby_delay_ms(uint32_t ms) {
	sleep_ms(ms);
}

bool standby_claim_pin(void) {
	const gpio_function_t function = gpio_get_function(PIN);
	if ((function != GPIO_FUNC_NULL && function != GPIO_FUNC_SIO) || gpio_get_dir(PIN) ||
		irq_get_exclusive_handler(IO_IRQ_BANK0)) {
		return false;
	}
	for (uint core = 0; core < NUM_CORES; ++core) {
		if (io_bank0_hw->irq_ctrl[core].inte[PIN / 8] & (0xfU << (4 * (PIN % 8)))) {
			return false;
		}
	}
	saved_pad = pads_bank0_hw->io[PIN];
	gpio_set_input_enabled(PIN, true);
	gpio_pull_up(PIN);
#if PICO_RP2350
	hw_clear_bits(&pads_bank0_hw->io[PIN], PADS_BANK0_GPIO0_ISO_BITS);
#endif
	busy_wait_us(50);
	bank_enabled = irq_is_enabled(IO_IRQ_BANK0);
	return true;
}

bool standby_pin_high(void) {
	return gpio_get(PIN);
}

void standby_release_pin(void) {
	pads_bank0_hw->io[PIN] = saved_pad;
}

void standby_wait_for_pin(void) {
	extern bool shutdown_enabled(void);
	const absolute_time_t deadline = make_timeout_time_ms(shutdown_enabled()?1000:30000);
	const alarm_id_t alarm = add_alarm_at(deadline, on_check, NULL, false);
	if (alarm <= 0) {
		sleep_ms(200);  // No safety timer available. Check the register instead.
		return;
	}
	gpio_add_raw_irq_handler(PIN, on_pin);
	gpio_set_irq_enabled(PIN, GPIO_IRQ_EDGE_RISE, true);
	irq_set_enabled(IO_IRQ_BANK0, true);
#if PICO_RP2040
	if (can_gate_clocks()) {
		sleep_until_released(deadline);
	} else
#endif
	{
		wait_until_released(deadline);
	}
	gpio_set_irq_enabled(PIN, GPIO_IRQ_EDGE_RISE, false);
	irq_set_enabled(IO_IRQ_BANK0, bank_enabled);
	gpio_remove_raw_irq_handler(PIN, on_pin);
	cancel_alarm(alarm);
}
