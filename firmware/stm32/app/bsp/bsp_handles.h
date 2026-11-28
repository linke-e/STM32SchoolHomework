/**
 * bsp_handles.h — extern declarations of the CubeMX-generated peripheral
 * handles (they are defined in Core/Src/main.c; with CoupleFile disabled
 * CubeMX does not emit externs into main.h).
 */
#ifndef BSP_HANDLES_H
#define BSP_HANDLES_H

#include "main.h"

extern UART_HandleTypeDef huart1;
extern UART_HandleTypeDef huart2;
extern I2C_HandleTypeDef  hi2c1;
extern TIM_HandleTypeDef  htim4;

#endif /* BSP_HANDLES_H */
