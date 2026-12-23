/* Builds ST's HCD driver (host mode) without changing OpenOSC's shared
 * stm32h7xx_hal_conf.h, which enables only PCD (device mode).
 * stm32h7xx_hal_hcd.c is unmodified from the STM32CubeH7 HAL v1.11.5, the same version
 * OpenOSC ships. License: LICENSES/STM32-HAL.txt (BSD-3-Clause). */
#include "stm32h7xx_hal.h"
#define HAL_HCD_MODULE_ENABLED
#include "stm32h7xx_hal_hcd.h"
#include "stm32h7xx_hal_hcd.c"
