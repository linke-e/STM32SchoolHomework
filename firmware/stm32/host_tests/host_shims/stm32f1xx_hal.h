/**
 * stm32f1xx_hal.h — HOST-BUILD SHIM ONLY (CR-T01-54-A-2).
 *
 * app_main.c (compiled into the harness translation unit so its static
 * egress call sites are behavioral-guardable) includes the target HAL
 * header but references no HAL symbols on the code paths the harness
 * exercises. This minimal shim satisfies that include on MSVC without
 * the target toolchain. NEVER add target register/ISR code behind it;
 * this file must stay host-only and is not part of the Keil build.
 */
#ifndef HOST_SHIM_STM32F1XX_HAL_H
#define HOST_SHIM_STM32F1XX_HAL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* declared for completeness only; unused by the harness paths */
uint32_t HAL_GetTick(void);

#ifdef __cplusplus
}
#endif

#endif /* HOST_SHIM_STM32F1XX_HAL_H */
