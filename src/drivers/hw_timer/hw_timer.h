/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2025 PicoKernel Contributors
 */

/**
 * @file hw_timer.h
 * @author datenbar
 * @date 27-05-2026
 * @brief Provides abstraction layer over the pico-sdk hardware timer API.
 * @ingroup drivers
 *
 * @details
 * Provides abstraction layer over the pico-sdk API functions for the timer
 * present on the chip. This driver depends on the pico-sdk and provides easy
 * API functions to other subsystems.
 *
 * Constraints:
 * - Query functions (now_ms, now_us) never block.
 * - Wait functions block the calling core until a deadline or an event, and
 *   may return early, callers must re-check in a loop.
 * - Relies on the hardware timer on RP2350. So resolution and accuracy are
 * hardware dependent.
 *
 * Security:
 * - Must not be used for security-sensitive applications.
 * - Time values must not be used to make critical decisions without validation.
 *
 */

#ifndef PICOKERNEL_DRIVERS_HW_TIMER_H
#define PICOKERNEL_DRIVERS_HW_TIMER_H

#include <stdint.h>
#include <stdbool.h>

/**
 * @brief Initializes the subsystem. Must be called before any other
 *        function in this header.
 *
 * @warning Calling any other function before this may result in
 *          undefined behavior.
 *
 * @return Nothing.
 */
void d_timer_init(void);

/**
 * @brief Gives the time elapsed in ms since boot from hardware timer.
 *
 * @return uint32_t time elapsed from timer in miliseconds.
 */
uint32_t d_timer_now_ms(void);

/**
 * @brief Gives the time elapsed in us since boot from hardware timer.
 *
 * @return uint64_t time elapsed from timer in microseconds.
 */
uint64_t d_timer_now_us(void);

/**
 * @brief Blocks the calling core until a deadline passes or an event arrives.
 *
 * Sleeps with WFE until the absolute time @p deadline_us is reached, or until
 * any processor event (for example __sev() from an ISR) ends the sleep early.
 * The deadline uses the same clock as d_timer_now_us().
 *
 * @param[in] deadline_us Absolute deadline in microseconds since boot.
 *
 * @return true if the deadline was reached or had already passed false if the wait ended early.
 *
 * @note
 * - May return early at any time, because processor events are a shared
 *   resource. The caller must re-check its own wake flag and deadline and
 *   call again if needed.
 * - A deadline in the past returns true immediately.
 * - Best effort: if the SDK default alarm pool is disabled or full, this
 *   returns immediately without sleeping, turning the caller's loop into a
 *   busy wait.
 * - Deadlines above INT64_MAX (the SDK's end of time) are clamped to INT64_MAX,
 *   because the SDK compares timestamps as signed 64-bit values.
 *
 * Context: thread context on core 0 only. Not callable from an ISR.
 */
bool d_timer_wait_until_us(uint64_t deadline_us);

/**
 * @brief Blocks the calling core until a processor event or interrupt arrives.
 *
 * Sleeps with WFE and has no deadline. Returns immediately if an event is
 * already pending, so an event raised just before the call is not lost.
 *
 * @note
 * - Returns on any event or interrupt, not only the one the caller waits for.
 *   Always call it in a loop that re-checks the caller's own state.
 * - With no deadline, the core stays asleep until some ISR or the other core
 *   raises an event (for example via __sev()).
 *
 * Context: thread context on core 0 only. Not callable from an ISR.
 */
void d_timer_wait_event(void);

#endif
