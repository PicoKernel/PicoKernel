/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2025 PicoKernel Contributors
 */

/**
 * @file time.h
 * @author datenbar
 * @date 25-04-2026
 * @brief Provides kernel interface for various timer functions.
 * @ingroup kernel
 *
 * @details
 * It depends on timer driver and offers timer functions to other parts of the
 * OS through the kernel. This keeps the time control centralized and in the
 * hands of the kernel. Every other module must inquire about time through the
 * kernel.
 *
 * Constraints:
 * - Query functions never block.
 * - Wait functions block the calling core until a deadline or an event, and
 *   may return early; callers must re-check in a loop.
 * - Relies on the hardware timer on RP2350. So resolution and accuracy are
 * hardware dependent.
 * - Time values may wrap around for uint32_t.
 *
 * Security:
 * - Must not be used for security-sensitive applications.
 * - Time values must not be used to make critical decisions without validation.
 */

#ifndef PICOKERNEL_KERNEL_TIME_H
#define PICOKERNEL_KERNEL_TIME_H

#include <stdbool.h>
#include <stdint.h>

/**
 * @brief Initializes the subsystem. Must be called before any other
 *        function in this header.
 *
 * @note Non-blocking. Does not sleep or wait for hardware.
 *
 * @warning Calling any other function before this results in
 *          undefined behavior.
 *
 * @return Nothing.
 */
void k_time_init(void);

/**
 * @brief Gives the uptime of kernel in milliseconds.
 *
 * @return uint32_t time elapsed since last boot
 *         Wraps around in ~49 days.
 *
 * @note uint32_t wraps around in ~49 days.
 */
uint32_t k_uptime_ms(void);

/**
 * @brief Gives the uptime of kernel in microseconds.
 *
 * @return uint64_t time elapsed since last boot.
 *
 */
uint64_t k_uptime_us(void);

/**
 * @brief Check if a duration has elapsed since a given timestamp
 *
 * @param[in] timestamp Start time (from k_uptime_ms())
 * @param[in] duration_ms Duration to check in milliseconds
 *
 * @return true if the duration has elapsed, false otherwise.
 *
 * @note
 * - Uses unsigned subtraction to handle timer overflow safely
 * - timestamp must originate from k_uptime_ms()
 * - Caller must ensure timestamp is not user controlled.
 */
bool k_time_elapsed(uint32_t timestamp, uint32_t duration_ms);

/**
 * @brief Blocks the calling core until a deadline passes or an event arrives.
 *
 * Kernel wrapper over the timer driver's deadline wait. The deadline is an
 * absolute time on the k_uptime_us() clock.
 *
 * @param[in] deadline_us Absolute deadline in microseconds since boot.
 *
 * @return true if the deadline was reached or had already passed;
 *         false if the wait ended early.
 *
 * @note
 * - May return early. Callers must re-check wake flags and deadlines after every return.
 * - Reuse the same absolute deadline across repeated waits, so early returns
 *   do not make the total wait drift.
 * - A deadline in the past returns true immediately.
 * - Best effort: may busy-wait if the driver cannot sleep (see @hw_timer.h).
 *
 * Context: thread context on core 0 only. Not callable from an ISR.
 */
bool k_timer_wait_until_us(uint64_t deadline_us);

/**
 * @brief Blocks the calling core for up to a relative timeout, or until an
 *        event arrives.
 *
 * Convenience wrapper over k_timer_wait_until_us(). The absolute deadline is
 * computed once, at call time, as k_uptime_us() + @p timeout_us.
 *
 * @param[in] timeout_us Maximum time to wait, in microseconds.
 *
 * @return true if the deadline was reached or had already passed;
 *         false if the wait ended early.
 *
 * @note
 * - Same early-return behaviour as k_timer_wait_until_us(). Calling this again
 *   in a retry loop restarts the timeout every time, so the total wait drifts.
 *   A loop must compute one absolute deadline and reuse it with
 *   k_timer_wait_until_us().
 * - A timeout of 0 gives a deadline that has already passed, so it returns
 *   true immediately.
 * - If now + timeout would overflow uint64_t, the deadline saturates at
 *   UINT64_MAX (effectively "no deadline") instead of wrapping into the past.
 * - The scheduler uses the absolute form, not this one.
 * - If now + timeout would exceed INT64_MAX (the SDK's end of time, about
 *   292,000 years), the deadline saturates at INT64_MAX (effectively "no
 *   deadline") instead of wrapping into the past.
 *
 * Context: thread context on core 0 only. Not callable from an ISR.
 */
bool k_timer_wait_for_us(uint64_t timeout_us);

/**
 * @brief Blocks the calling core until a processor event or interrupt arrives.
 *
 * Kernel wrapper over the timer driver's event wait, with no deadline. Returns
 * immediately if an event is already pending, so a wake-up raised just before
 * the call is not lost.
 *
 * @note
 * - Returns on any event, so callers must re-check their own state in a loop.
 * - Intended for the scheduler idle step when no task has a deadline.
 * - Deadlines above INT64_MAX are clamped by the driver (see @hw_timer.h).*
 * Context: thread context on core 0 only. Not callable from an ISR.
 */
void k_timer_wait_event(void);

#endif
