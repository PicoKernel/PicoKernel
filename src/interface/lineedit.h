/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2025 PicoKernel Contributors
 */

/**
 * @file lineedit.h
 * @author datenbar
 * @date 11-12-2026
 * @brief Byte-at-a-time line editor for the serial console.
 * @ingroup interface
 *
 * @details
 * Turns a stream of raw input bytes into complete, NUL-terminated lines.
 * The caller feeds one byte at a time. The editor handles backspace, kill line (Ctrl-U),
 * abort (Ctrl-C) and Enter, echoes the visible result through kprint, and reports when a line is ready.
 *
 * The edit buffer is separate from any input FIFO. A FIFO such as the console ring is the
 * transport. The edit buffer is the workspace where bytes are filtered and edited, so the finished
 * line is one contiguous string.
 *
 * Constraints:
 * - Single instance. All state lives in one static object.
 * - Call from one context only. Not safe to call from an ISR or from several contexts.
 * - ASCII only. Only bytes 0x20..0x7E are stored. Control bytes, NUL, Tab and bytes >= 0x80 are
 *   ignored without echo.
 * - Maximum line length is I_LINEEDIT_CAP - 1 bytes. Longer lines are never truncated.
 * - Non-blocking. Never waits for input or output.
 * - A lone ESC has no timeout. The next byte decides what it was.
 * - "\n\r" counts as two Enters. "\r\n" counts as one.
 *
 * Security:
 * - Does not wipe the buffer. Old line contents stay in memory after a line is consumed, killed or
 *   aborted. Do not use as is for secrets such as passwords.
 */

#ifndef PICOKERNEL_INTERFACES_LINEEDIT_H
#define PICOKERNEL_INTERFACES_LINEEDIT_H

#include <stddef.h>
#include <stdint.h>

/**
 * @brief Outcome of feeding one byte to the line editor.
 */
typedef enum {
    LINEEDIT_RESULT_PENDING = 0, /**< Line not finished. Keep feeding bytes. Always 0. */
    LINEEDIT_RESULT_LINE,        /**< Enter pressed. A complete line is ready. */
    LINEEDIT_RESULT_ABORT,       /**< Ctrl-C pressed. The line was discarded, "^C" was echoed. */
    LINEEDIT_RESULT_TOO_LONG,    /**< Enter pressed on an overflowed line. The line was discarded. */
} lineedit_result_t;

/**
 * @brief Reset the line editor to its initial state.
 *
 * @details
 * Empties the edit buffer, clears the overflow flag, returns the parser to normal state and
 * forgets any pending CR and the last result. Any half-received escape sequence is dropped.
 *
 * @note Call once before the first i_lineedit_feed(). Not safe while another
 *       context is feeding bytes.
 */
void i_lineedit_init(void);

/**
 * @brief Process one input byte.
 *
 * @details
 * Updates the edit buffer and echoes the visible effect through kprint. If the previous call
 * returned LINEEDIT_RESULT_LINE, the old line is discarded first, so a pointer from
 * i_lineedit_line() is valid only until this function is called again.
 *
 * Handled keys: printable ASCII (stored), Enter (CR or LF), Backspace (0x08 or 0x7F), Ctrl-U (kill
 * line), Ctrl-C (abort). Arrow keys and other escape sequences are swallowed. The LF of a CRLF pair
 * is swallowed. Everything else is ignored.
 *
 * When the buffer is full, extra bytes are dropped without echo and the bell is rung once.
 * Backspace does not clear the overflow state, Ctrl-U and Ctrl-C do.
 *
 * @param[in] byte Raw input byte.
 *
 * @return LINEEDIT_RESULT_PENDING if the line is still being edited.
 *         LINEEDIT_RESULT_LINE if Enter completed a line. Read it with i_lineedit_line().
 *         LINEEDIT_RESULT_ABORT if Ctrl-C discarded the line.
 *         LINEEDIT_RESULT_TOO_LONG if Enter ended an overflowed line. It was discarded.
 *
 * @note Requires prior i_lineedit_init(). Not ISR safe.
 *
 * @warning After a result other than PENDING the caller is responsible for printing the next
 *          prompt. The editor never prints one.
 */
lineedit_result_t i_lineedit_feed(uint8_t byte);

/**
 * @brief Get the completed line.
 *
 * @details
 * The returned string is NUL-terminated, holds only printable ASCII and has no line ending. It
 * lives in the editor's internal buffer and is invalidated by the next i_lineedit_feed(). Copy it
 * if it must outlive that call.
 *
 * @return Pointer to the line if the last i_lineedit_feed() returned LINEEDIT_RESULT_LINE.
 *         NULL otherwise, including after ABORT, TOO_LONG and after the next feed.
 *
 * @note The pointer is read-only.
 */
const char *i_lineedit_line(void);

/**
 * @brief Get the number of bytes currently in the edit buffer.
 *
 * @details
 * While editing, this is the length of the line typed so far. Right after LINEEDIT_RESULT_LINE it
 * is the length of the completed line, without the NUL. It is 0 after ABORT and TOO_LONG.
 *
 * @return Number of stored bytes, always less than I_LINEEDIT_CAP.
 */
size_t i_lineedit_len(void);

#endif
