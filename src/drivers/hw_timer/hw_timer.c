/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2025 PicoKernel Contributors
 */

/**
 * @file hw_timer.c
 * @author datenbar
 * @date 27-05-2026
 * @brief Implementation of hardware timer driver.
 * @ingroup drivers
 *
 * @details
 * Provides a thin abstraction over the pico-sdk API. It uses the pico-sdk's
 * provided APIs for the hardware timer on the PCB.
 *
 * Known limitations:
 * - Depends entirely on pico-sdk
 * - Wait functions depend on the SDK default alarm pool and degrade to a busy wait if it is unavailable
 *
 * @todo [Driver] [Test] Measure idle wake rate on hardware and confirm the default alarm pool really sleeps.
 * @todo [Driver] [Test] Record which hardware alarms are claimed (default pool, cyw43, stdio_usb).
 * @todo [Driver] [Enhancement] Alarm callbacks through the SDK alarm pool.
 */

#include "hw_timer.h"
#include <pico/time.h>
#include <pico/types.h>
#include <hardware/sync.h>
#include <stdint.h>

void d_timer_init(void)
{
}

/**
 * @brief Returns system uptime in milliseconds. Direct wrapper over pico-sdk's timer API.
 */
uint32_t d_timer_now_ms(void)
{
    return to_ms_since_boot(get_absolute_time());
}

/**
 * @brief Returns system uptime in microseconds. Direct wrapper over pico-sdk's timer API.
 */
uint64_t d_timer_now_us(void)
{
    return to_us_since_boot(get_absolute_time());
}

/**
 * @brief Waits until the absolute deadline or an event. Wraps best_effort_wfe_or_timeout().
 */
bool d_timer_wait_until_us(uint64_t deadline_us)
{
    if (deadline_us > (uint64_t)INT64_MAX) {
        deadline_us = (uint64_t)INT64_MAX;
    }

    return best_effort_wfe_or_timeout(from_us_since_boot(deadline_us));
}

/**
 * @brief Waits for an event or interrupt with no deadline. Wraps __wfe().
 */
void d_timer_wait_event(void)
{
    __wfe();
}
