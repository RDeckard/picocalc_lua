/* 
 * minimal pico-sdk lua example
 *
 * Copyright 2023 Jeremy Grosser <jeremy@synack.me>
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdio.h>

#include "pico/stdlib.h"
#include "pico/multicore.h"

#include "drivers/lcd.h"
#include "drivers/term.h"
#include "drivers/serial.h"
#include "drivers/keyboard.h"
#include "drivers/fs.h"
#include "drivers/sound.h"
#include "drivers/multicore.h"
#include "drivers/power.h"
#include "drivers/shutdown.h"
#ifdef PICOCALC_HAS_WIFI
#include "drivers/wifi.h"
#endif
#include "picolua-api/sys.h"

#include "corelua.h"

int main() {
	serial_init();
	lcd_init();
	keyboard_init();
	keyboard_lights_start();
	stdio_picocalc_init(); 
	fs_init();
	multicore_init();
	sound_init();

	multicore_launch_core1(lua_main);

	while (true) {
		power_poll();
		if (shutdown_pending()) continue;
		fs_poll();

#ifdef PICOCALC_HAS_WIFI
		// process wi-fi background tasks
		wifi_poll();
#endif

		#if PICO_RP2040
		//sleep_ms(10);
		#elif PICO_RP2350
		//busy_wait_ms(10);
		#endif
	}
}
