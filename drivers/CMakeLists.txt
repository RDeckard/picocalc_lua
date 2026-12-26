# Generated Cmake Pico project file

cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)

project(drivers
	VERSION 0.0.1
	DESCRIPTION "picocalc drivers for lcd, keyboard"
)

add_library(drivers INTERFACE)

pico_generate_pio_header(drivers ${CMAKE_CURRENT_LIST_DIR}/st7789_lcd.pio)

target_sources(drivers INTERFACE
	keyboard.c
	lcd.c
	term.c
	serial.c
	draw.c
	fs.c
	sound.c
	multicore.c
	power.c
	standby.c
	shutdown.c
	session.c
	volume.c
	internal.c
	littlefs/lfs.c
	littlefs/lfs_util.c
	standby_io.c
)

if(PICO_BOARD MATCHES "pimoroni_pico_plus2")
	target_sources(drivers INTERFACE psram_qspi.c)
	target_link_libraries(drivers INTERFACE hardware_sync)
endif()

target_link_libraries(drivers INTERFACE
	pico_stdlib
	hardware_spi
	hardware_pio
	hardware_i2c
	hardware_uart
	rp2040-psram
)

if(PICO_CYW43_SUPPORTED)
	target_sources(drivers INTERFACE
		wifi.c
		socket.c
		tls.c
	)
	target_link_libraries(drivers INTERFACE
		pico_cyw43_arch_lwip_threadsafe_background
	)
endif()

target_include_directories(drivers INTERFACE
	${CMAKE_CURRENT_LIST_DIR}
)
