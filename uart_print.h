/**
  ******************************************************************************
  * @file    uart_print.h
  * @brief   UART (DMA) formatted output: uart_print(&huart1, "%d %f", count, value);
  *          Same usage as printf, except the first argument is the UART handle
  *          and the bytes are shifted out by DMA.
  ******************************************************************************
  */

#ifndef __UART_PRINT_H
#define __UART_PRINT_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"
#include <stdint.h>

/*--------------------------- Tunables -----------------------------*/

/* Size of the DMA send buffer in bytes. Longer output is truncated
 * (the terminating '\0' is always reserved). */
#ifndef UART_PRINT_DMA_BUF_SIZE
#define UART_PRINT_DMA_BUF_SIZE     256U
#endif

/* Where the DMA buffer lives:
 *   0 = fixed address (default, matches the current scatter file)
 *   1 = plain static array (only valid once the whole .bss is placed in
 *       memory that DMA can reach, see the top of uart_print.c) */
#ifndef UART_PRINT_DMA_BUF_STATIC
#define UART_PRINT_DMA_BUF_STATIC   0
#endif

/* Base address for the fixed-address mode: last bytes of the RW_IRAM1 window
 * (SRAM1, right after DTCM). Picking the top keeps it out of the way of the
 * linker, which fills memory upwards from 0x20000000. */
#ifndef UART_PRINT_DMA_BUF_BASE
#define UART_PRINT_DMA_BUF_BASE     0x2002FF00UL
#endif

/* Longest time (ms) to wait for the previous frame to finish.
 * On timeout that frame is aborted instead of blocking forever. */
#ifndef UART_PRINT_TX_TIMEOUT_MS
#define UART_PRINT_TX_TIMEOUT_MS    1000U
#endif

/*--------------------------- Return codes -----------------------------*/

typedef enum
{
    UART_PRINT_OK = 0,          /*!< formatted and DMA transfer started      */
    UART_PRINT_ERR_PARAM,       /*!< null handle / pointer, zero length, no DMA */
    UART_PRINT_ERR_FORMAT,      /*!< vsnprintf produced nothing              */
    UART_PRINT_ERR_HAL,         /*!< HAL_UART_Transmit_DMA returned not OK   */
    UART_PRINT_ERR_TIMEOUT      /*!< previous frame was aborted, this one sent */
} uart_print_err_t;

/*--------------------------- API -----------------------------*/

/**
  * @brief  Format and send through DMA (printf-like, plus a UART handle).
  * @param  huart  UART handle, e.g. &huart1. Its TX DMA must be linked
  *                (CubeMX: USART1_TX on DMA2 Stream7, done in MspInit here).
  * @param  fmt    printf format string (%d / %f / %s / %x ...).
  * @retval UART_PRINT_OK on success, see uart_print_err_t otherwise.
  * @note   Not reentrant and not for ISR context: it waits for the previous
  *         frame to leave the wire before reusing the shared buffer.
  */
#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
uart_print_err_t uart_print(UART_HandleTypeDef *huart, const char *fmt, ...);

/**
  * @brief  Send a raw block through DMA without formatting.
  * @param  data  buffer address. It must be reachable by DMA (SRAM1/2/3);
  *               a stack or .bss buffer in DTCM cannot be used.
  * @param  len   byte count, 1 .. 65535.
  */
uart_print_err_t uart_print_buf(UART_HandleTypeDef *huart, const void *data, uint16_t len);

/**
  * @brief  Wait until the previous frame has been sent.
  * @param  timeout_ms  longest wait; the frame is aborted on timeout.
  */
uart_print_err_t uart_print_wait(UART_HandleTypeDef *huart, uint32_t timeout_ms);

/**
  * @brief  Check whether a transfer is still in progress.
  * @retval 1 = busy, 0 = idle
  */
int uart_print_busy(UART_HandleTypeDef *huart);

#ifdef __cplusplus
}
#endif

#endif /* __UART_PRINT_H */
