#pragma once
#include <stdbool.h>
#include "littlefs/lfs.h"
extern lfs_t internal_fs;
bool internal_begin(void);
bool internal_ready(void);
uint32_t pc_crc(uint32_t seed, const void *buf, size_t len);
