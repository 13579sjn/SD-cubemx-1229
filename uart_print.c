/**
  ******************************************************************************
  * @file    uart_print.c
  * @brief   UART formatted output over DMA (HAL_UART_Transmit_DMA)
  ******************************************************************************
  *
  * Why the DMA buffer is pinned to a fixed address:
  *   On STM32F429 the DMA1/DMA2 masters cannot access DTCM
  *   (0x20000000-0x2001FFFF) nor CCM (0x10000000-0x1000FFFF); only
  *   SRAM1/SRAM2/SRAM3 can be DMA sources. This project's MDK scatter file is
  *
  *       RW_IRAM1 0x20000000 0x00030000 { .ANY (+RW +ZI) }
  *
  *   so the linker fills memory from 0x20000000 upwards and every ordinary
  *   global/static lands in DTCM (the current build uses only 0x200008D0
  *   bytes). Using such a buffer as a DMA source silently sends nothing.
  *   The send buffer is therefore pinned at 0x2002FF00, the last 256 bytes of
  *   the same RW_IRAM1 window: that is inside SRAM1 (0x20020000-0x2003BFFF),
  *   and being at the far end of the window it only collides if the linker
  *   ever needs to fill almost all of the 192 KiB.
  *
  *   If you later change RW_IRAM1 to start at 0x20020000 (whole .bss in
  *   SRAM1), set UART_PRINT_DMA_BUF_STATIC to 1 in uart_print.h and a plain
  *   static array is used instead.
  *
  * Single buffer, wait for the previous frame:
  *   The DMA stream runs in NORMAL mode, so the buffer must not be rewritten
  *   until the frame has actually left the wire. Each call waits for the
  *   previous frame first (the TC interrupt puts gState back to READY). The
  *   wait is bounded: on timeout the stale frame is aborted, never a hang.
  ******************************************************************************
  */

#include "uart_print.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/*--------------------------- Send buffer ---------------------------*/

#if (UART_PRINT_DMA_BUF_STATIC == 0)

#if (UART_PRINT_DMA_BUF_BASE < 0x20020000UL) || \
    ((UART_PRINT_DMA_BUF_BASE + UART_PRINT_DMA_BUF_SIZE) > 0x20030000UL)
#error "UART_PRINT_DMA_BUF_BASE must lie inside this project's SRAM1 window 0x20020000-0x20030000 (DTCM/CCM are not DMA capable)"
#endif

#define UART_PRINT_TX_BUF   ((uint8_t *)(uintptr_t)UART_PRINT_DMA_BUF_BASE)

#else  /* UART_PRINT_DMA_BUF_STATIC != 0 */

static uint8_t s_tx_buf[UART_PRINT_DMA_BUF_SIZE];
#define UART_PRINT_TX_BUF   (s_tx_buf)

#endif

/*--------------------------- Helpers ---------------------------*/

int uart_print_busy(UART_HandleTypeDef *huart)
{
    if (huart == NULL)
    {
        return 0;
    }

    /* TX side only: a DMA reception in flight is not our business here */
    if ((huart->gState == HAL_UART_STATE_BUSY_TX) ||
        (huart->gState == HAL_UART_STATE_BUSY_TX_RX))
    {
        return 1;
    }

    if ((huart->hdmatx != NULL) && (huart->hdmatx->State != HAL_DMA_STATE_READY))
    {
        return 1;
    }

    return 0;
}

/*--------------------------- API ---------------------------*/

uart_print_err_t uart_print_wait(UART_HandleTypeDef *huart, uint32_t timeout_ms)
{
    uint32_t t0;

    if (huart == NULL)
    {
        return UART_PRINT_ERR_PARAM;
    }

    t0 = HAL_GetTick();

    while (uart_print_busy(huart) != 0)
    {
        if ((uint32_t)(HAL_GetTick() - t0) >= timeout_ms)
        {
            /* The previous frame is stuck: give the TX path back to the caller.
             * Only touch the state machine when we are really the TX owner,
             * otherwise a concurrent reception would be thrown away. */
            if (huart->gState == HAL_UART_STATE_BUSY_TX)
            {
                (void)HAL_UART_AbortTransmit(huart);
            }
            return UART_PRINT_ERR_TIMEOUT;
        }
    }

    return UART_PRINT_OK;
}

uart_print_err_t uart_print_buf(UART_HandleTypeDef *huart, const void *data, uint16_t len)
{
    uart_print_err_t err;

    if ((huart == NULL) || (huart->hdmatx == NULL) || (data == NULL) || (len == 0U))
    {
        return UART_PRINT_ERR_PARAM;
    }

    err = uart_print_wait(huart, UART_PRINT_TX_TIMEOUT_MS);
    if (err == UART_PRINT_ERR_PARAM)
    {
        return err;
    }

    if (HAL_UART_Transmit_DMA(huart, (const uint8_t *)data, len) != HAL_OK)
    {
        return UART_PRINT_ERR_HAL;
    }

    return err;  /* OK, or TIMEOUT for the aborted previous frame (this one is sent) */
}

uart_print_err_t uart_print(UART_HandleTypeDef *huart, const char *fmt, ...)
{
    va_list ap;
    uart_print_err_t err;
    int n;

    if ((huart == NULL) || (huart->hdmatx == NULL) || (fmt == NULL))
    {
        return UART_PRINT_ERR_PARAM;
    }

    /* Never touch the shared buffer while the previous frame is on the wire */
    err = uart_print_wait(huart, UART_PRINT_TX_TIMEOUT_MS);
    if (err == UART_PRINT_ERR_PARAM)
    {
        return err;
    }

    va_start(ap, fmt);
    n = vsnprintf((char *)UART_PRINT_TX_BUF, UART_PRINT_DMA_BUF_SIZE, fmt, ap);
    va_end(ap);

    if (n <= 0)
    {
        return UART_PRINT_ERR_FORMAT;
    }

    /* vsnprintf returns the full length it wanted; on truncation the useful
     * part is UART_PRINT_DMA_BUF_SIZE - 1 characters ('\0' included in size) */
    if ((uint32_t)n >= UART_PRINT_DMA_BUF_SIZE)
    {
        n = (int)UART_PRINT_DMA_BUF_SIZE - 1;
    }

    if (HAL_UART_Transmit_DMA(huart, UART_PRINT_TX_BUF, (uint16_t)n) != HAL_OK)
    {
        return UART_PRINT_ERR_HAL;
    }

    return err;  /* OK, or TIMEOUT for the aborted previous frame (this one is sent) */
}
