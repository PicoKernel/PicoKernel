/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2025 PicoKernel Contributors
 */

/**
 * @file lineedit.c
 * @author datenbar
 * @date 11-12-2026
 * @brief Implementation of the byte-at-a-time console line editor.
 * @ingroup interface
 *
 * @details
 * A small state machine that turns raw input bytes into lines.
 *
 * Design notes:
 * - One static struct (i__le) holds all state: buffer, length, parser state, CSI length, overflow
 *   flag, CR flag and last result. There is no handle. Refactor to a handle only if a second input
 *   source appears.
 * - Layering: i_lineedit_feed() does the bookkeeping, the handlers (on_normal, on_esc, on_ss3,
 *   on_csi) interpret a byte for the current state, and the actions (insert, backspace, kill,
 *   enter, abort) change the buffer and echo.
 * - Only bytes 0x20..0x7E are stored. Everything else is ignored without echo.
 * - When it overflows, extra bytes are dropped, the bell rings once, and Enter on
 *   an overflowed line returns TOO_LONG and discards it. Backspace keeps the overflow flag, kill and
 *   abort clear it.
 * - Echo is best effort. Every action updates state first, then echoes, and ignores the error.
 * - A completed line is cleared lazily on the next feed, so line() and len() stay valid until then.
 * - Parser states: NORMAL (each byte is a keystroke), ESC (just saw 0x1B), SS3 (ESC O x, swallow
 *   one more byte), CSI (ESC [ ..., swallow parameters and intermediates until a final byte, length
 *   capped by I__LINEEDIT_CSI_MAX).
 * - Control bytes inside an escape sequence abandon it and are reprocessed as normal keys, so
 *   Ctrl-C and Enter still work inside a broken sequence.
 *
 * Known limitations:
 * - Single instance only.
 * - A lone ESC has no timeout.
 * - No history, cursor movement or Tab completion.
 * - Echo errors are ignored.
 * - ASCII only, no UTF-8.
 * - "\n\r" counts as two Enters.
 * - When the CSI length cap is hit the rest of the sequence is treated as literal text.
 * - clear() only terminates the string. Old bytes stay in memory.
 *
 * @todo [Interface][Enhancement] Cursor movement, history and Tab completion (v1.1).
 * @todo [Interface][Enhancement] Wipe the buffer on clear if used for secrets.
 * @todo [Interface] Align with the kernel-wide error enum once it exists.
 */

#include "lineedit.h"
#include <kernel/print/kprint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** @brief Edit buffer size in bytes, including the NUL. Maximum line length is one less. */
#ifndef I_LINEEDIT_CAP
#define I_LINEEDIT_CAP 256U
#endif

/** @brief Maximum parameter and intermediate bytes accepted in one CSI sequence before the parser gives up. */
#define I__LINEEDIT_CSI_MAX 16U

_Static_assert(I_LINEEDIT_CAP >= 2, "Line Capacity needs to be at least 2 to accommodate null char");

/* Control keys handled in normal state. */
#define I__KEY_CTRL_C (0x03)
#define I__KEY_BS     (0x08)
#define I__KEY_CTRL_U (0x15)
#define I__KEY_ESC    (0x1B)
#define I__KEY_DEL    (0x7F)

/* Printable ASCII range, the only bytes ever stored. */
#define I__PRINT_MIN (0x20)
#define I__PRINT_MAX (0x7E)

/* CSI byte classes (ECMA-48). Intermediates (0x20..0x2F) and parameters (0x30..0x3F) are contiguous,
 * so on_csi tests them as one range, INTER_MIN..PARAM_MAX. */
#define I__CSI_PARAM_MIN (0x30)
#define I__CSI_PARAM_MAX (0x3F)
#define I__CSI_INTER_MIN (0x20)
#define I__CSI_INTER_MAX (0x2F)
#define I__CSI_FINAL_MIN (0x40)
#define I__CSI_FINAL_MAX (0x7E)

/* Strings echoed to the terminal. */
static const char i__seq_crlf[] = "\r\n";
static const char i__seq_erase[] = "\b \b";
static const char i__seq_ctrl_c[] = "^C\r\n";
static const char i__seq_bell[] = "\a";

/**
 * @brief Length of a string literal without its NUL.
 * @param s A string literal or a char array, pointers don't work.
 */
#define I__SEQ_LEN(s) (sizeof(s) - 1u)

/**
 * @brief Echo a whole string literal through i__lineedit_echo().
 * @param s A string literal or a char array, not a pointer.
 */
#define I__ECHO_SEQ(s) i__lineedit_echo((s), I__SEQ_LEN(s))

/** @brief Input parser state. */
typedef enum {
    LINEEDIT__STATE_NORMAL = 0, /**< Each byte is a keystroke. */
    LINEEDIT__STATE_ESC,        /**< Just saw ESC, the next byte decides what it is. */
    LINEEDIT__STATE_SS3,        /**< Inside ESC O x, swallow one more byte. */
    LINEEDIT__STATE_CSI,        /**< Inside ESC [ ..., swallow until a final byte. */
} lineedit__state_t;

/** @brief The one and only editor instance. */
static struct {
    char buf[I_LINEEDIT_CAP]; /**< Edit buffer, always NUL-terminated at buf[len]. */
    size_t len;               /**< Bytes stored, always less than I_LINEEDIT_CAP. */
    lineedit__state_t state;  /**< Parser state. */
    uint8_t csi_len;          /**< Parameter and intermediate bytes seen in the current CSI. */
    bool overflowed;          /**< A byte was dropped on this line. Enter returns TOO_LONG. */
    bool last_was_cr;         /**< The previous byte was CR, so a following LF is swallowed. */
    lineedit_result_t last;   /**< Result of the previous feed. LINE means clear on next feed. */
} i__le;

/**
 * @brief Send bytes to the terminal through kprint.
 *
 * @details
 * Thin wrapper around k_print_write(). Echo is best effort,
 * so a failing or missing sink must never change the editing state.
 *
 * @param[in] s Bytes to echo. Must not be NULL when @p n is non-zero.
 * @param[in] n Number of bytes to send.
 */
static void i__lineedit_echo(const char *s, size_t n)
{
    (void)k_print_write(s, n);
}

/**
 * @brief Empty the edit buffer for the next line.
 *
 * @details
 * Sets @c len to 0, writes the NUL terminator at @c buf[0], clears the overflow flag and resets
 * the CSI counter. Leaves @c state, @c last_was_cr and @c last alone, those belong to
 * i_lineedit_init() and i_lineedit_feed(). Does not echo.
 *
 * Called by i_lineedit_init(), by i_lineedit_feed() when the previous result was LINE, and by
 * enter (TOO_LONG), kill and abort.
 *
 * @warning Only the first byte is overwritten. Old line contents stay in memory.
 */
static void i__lineedit_clear(void)
{
    i__le.len = 0;
    i__le.buf[0] = '\0';
    i__le.overflowed = false;
    i__le.csi_len = 0;
}

/**
 * @brief Check whether a byte may be stored in the edit buffer.
 *
 * @details
 * Storable bytes are I__PRINT_MIN..I__PRINT_MAX: space through tilde. Everything else is rejected.
 *
 * @param[in] b Byte to test.
 *
 * @return true if @p b is in 0x20..0x7E. False otherwise.
 */
static bool i__lineedit_is_printable(uint8_t b)
{
    return (bool)((b >= I__PRINT_MIN) && (b <= I__PRINT_MAX));
}

/**
 * @brief Append one printable byte to the line and echo it.
 *
 * @details
 * If there is room (len < I_LINEEDIT_CAP - 1) the byte is stored, the buffer is re-terminated and
 * the byte is echoed. Otherwise the byte is dropped without echo. On the first drop of a line the
 * overflow flag is set and the bell is rung once as feedback. Later drops are silent. Nothing is
 * ever truncated into a shorter line, an overflowed line is rejected as a whole by enter.
 *
 * @param[in] b Byte to store. The caller must have checked i__lineedit_is_printable(). This
 *              function does not re-check it.
 *
 * @warning Passing a non-printable byte stores it and breaks the buffer invariant.
 */
static void i__lineedit_insert(uint8_t b)
{
    if (i__le.len < (I_LINEEDIT_CAP - 1U)) {
        char c = (char)b;

        i__le.buf[i__le.len] = c;
        i__le.len++;
        i__le.buf[i__le.len] = '\0';
        i__lineedit_echo(&c, 1U);
    } else if (!i__le.overflowed) {
        i__le.overflowed = true;
        I__ECHO_SEQ(i__seq_bell);
    }
}

/**
 * @brief Finish the current line.
 *
 * @details
 * Always echoes CRLF first, so the cursor moves to a fresh line. If the line overflowed, the buffer
 * is cleared and TOO_LONG is returned. Otherwise the buffer is left intact so the caller can read
 * it with i_lineedit_line(). It is cleared lazily by the next i_lineedit_feed().
 *
 * @return LINEEDIT_RESULT_LINE if the line is complete.
 *         LINEEDIT_RESULT_TOO_LONG if bytes were dropped. The line is discarded.
 */
static lineedit_result_t i__lineedit_enter(void)
{
    I__ECHO_SEQ(i__seq_crlf);
    if (i__le.overflowed) {
        i__lineedit_clear();
        return LINEEDIT_RESULT_TOO_LONG;
    }
    return LINEEDIT_RESULT_LINE;
}

/**
 * @brief Remove the last stored byte and erase it on the terminal.
 *
 * @details
 * If the line is not empty, drops the last byte, re-terminates the buffer and echoes "\b \b"
 * (back, blank, back). On an empty line nothing happens and nothing is echoed, so the cursor can
 * never be moved back into the prompt. Does not clear the overflow flag, bytes that were dropped
 * are gone, so a line that overflowed stays rejected even after backspacing. Only kill and abort
 * clear it.
 */
static void i__lineedit_backspace(void)
{
    if (i__le.len > 0) {
        i__le.len--;
        i__le.buf[i__le.len] = '\0';
        I__ECHO_SEQ(i__seq_erase);
    }
}

/**
 * @brief Discard the whole line and wipe it from the terminal (Ctrl-U).
 *
 * @details
 * Echoes one "\b \b" per stored byte, then clears the buffer. Dropped overflow bytes were never
 * echoed, so the number of erases equals @c len. Clearing also resets the overflow flag. The
 * cursor stays on the same line and the caller sees no result, the user simply keeps typing.
 */
static void i__lineedit_kill(void)
{
    size_t l = i__le.len;
    while (l > 0) {
        I__ECHO_SEQ(i__seq_erase);
        l--;
    }
    i__lineedit_clear();
}

/**
 * @brief Discard the line and move to a fresh one (Ctrl-C).
 *
 * @details
 * Echoes "^C" followed by CRLF, clears the buffer (including the overflow flag) and reports ABORT
 * so the shell can print a new prompt. The old text stays visible on screen, unlike kill.
 *
 * @return LINEEDIT_RESULT_ABORT
 */
static lineedit_result_t i__lineedit_abort(void)
{
    I__ECHO_SEQ(i__seq_ctrl_c);
    i__lineedit_clear();
    return LINEEDIT_RESULT_ABORT;
}

/**
 * @brief Interpret one byte in NORMAL state.
 *
 * @details
 * Printable bytes go to insert. This test comes before the switch, so the switch needs no case
 * ranges. Control bytes map as follows:
 * - CR (0x0D), LF (0x0A): enter.
 * - BS (0x08), DEL (0x7F): backspace.
 * - Ctrl-U (0x15): kill.
 * - Ctrl-C (0x03): abort.
 * - ESC (0x1B): state becomes ESC.
 * - Anything else (NUL, Tab, other controls, >= 0x80): ignored, no echo.
 *
 * Also the re-entry point for the other handlers when they abandon a sequence and hand a byte back.
 *
 * @param[in] b Byte to interpret.
 *
 * @return LINEEDIT_RESULT_PENDING for everything except enter and abort.
 *         The result of enter (LINE or TOO_LONG) or abort (ABORT) for those keys.
 */
static lineedit_result_t i__lineedit_on_normal(uint8_t b)
{
    if (i__lineedit_is_printable(b)) {
        i__lineedit_insert(b);
        return LINEEDIT_RESULT_PENDING;
    }
    switch (b) {
    case '\n':
        //deliberate fall through
    case '\r':
        return i__lineedit_enter();
    case (I__KEY_DEL):
        //deliberate fall through
    case (I__KEY_BS):
        i__lineedit_backspace();
        return LINEEDIT_RESULT_PENDING;
    case (I__KEY_CTRL_U):
        i__lineedit_kill();
        return LINEEDIT_RESULT_PENDING;
    case (I__KEY_CTRL_C):
        return i__lineedit_abort();
    case (I__KEY_ESC):
        i__le.state = LINEEDIT__STATE_ESC;
        return LINEEDIT_RESULT_PENDING;
    default:
        return LINEEDIT_RESULT_PENDING;
    }
}

/**
 * @brief Interpret the byte that follows ESC.
 *
 * @details
 * - '[': state becomes CSI and the CSI counter is reset.
 * - 'O': state becomes SS3.
 * - Anything else: state returns to NORMAL, the ESC is dropped, and the byte is reprocessed by
 *   on_normal. So ESC then 'a' stores 'a', and ESC then Ctrl-C aborts.
 *
 * @param[in] b Byte after ESC.
 *
 * @return LINEEDIT_RESULT_PENDING for '[' and 'O'.
 *         The result of on_normal for any other byte.
 */
static lineedit_result_t i__lineedit_on_esc(uint8_t b)
{
    switch (b) {
    case '[':
        i__le.state = LINEEDIT__STATE_CSI;
        i__le.csi_len = 0;
        return LINEEDIT_RESULT_PENDING;
    case 'O':
        i__le.state = LINEEDIT__STATE_SS3;
        return LINEEDIT_RESULT_PENDING;
    default:
        i__le.state = LINEEDIT__STATE_NORMAL;
        return i__lineedit_on_normal(b);
    }
}

/**
 * @brief Interpret the byte after ESC O (SS3).
 *
 * @details
 * SS3 is a 3-byte form (ESC O x) some terminals use for arrow and function keys. State returns to
 * NORMAL. A printable byte is the key code and is swallowed. Anything else is not part of a key and
 * is reprocessed by on_normal.
 *
 * @param[in] b Byte after ESC O.
 *
 * @return LINEEDIT_RESULT_PENDING if the byte was swallowed.
 *         The result of on_normal otherwise.
 */
static lineedit_result_t i__lineedit_on_ss3(uint8_t b)
{
    i__le.state = LINEEDIT__STATE_NORMAL;
    if (i__lineedit_is_printable(b)) {
        return LINEEDIT_RESULT_PENDING;
    }
    return i__lineedit_on_normal(b);
}

/**
 * @brief Interpret a byte inside a CSI sequence (ESC [ ...).
 *
 * @details
 * Checked in this order:
 * - ESC (0x1B): restart, state becomes ESC.
 * - Final byte 0x40..0x7E: sequence done, state becomes NORMAL, byte swallowed.
 * - Intermediate or parameter 0x20..0x3F: counted in @c csi_len and swallowed. When the count
 *   reaches I__LINEEDIT_CSI_MAX the parser gives up, state becomes NORMAL and the rest of the
 *   sequence is treated as literal text (cosmetic).
 * - Any other byte (control bytes, DEL 0x7F, >= 0x80): the sequence is broken, state becomes
 *   NORMAL and the byte is reprocessed by on_normal. This keeps Ctrl-C and Enter working.
 *
 * The cap stops garbage from trapping the parser in CSI state forever.
 *
 * @param[in] b Byte inside the sequence.
 *
 * @return LINEEDIT_RESULT_PENDING if the byte was swallowed or restarted the sequence.
 *         The result of on_normal if the byte was reprocessed.
 */
static lineedit_result_t i__lineedit_on_csi(uint8_t b)
{
    if (b == I__KEY_ESC) {
        i__le.state = LINEEDIT__STATE_ESC;
        return LINEEDIT_RESULT_PENDING;
    } else if (b >= I__CSI_FINAL_MIN && b <= I__CSI_FINAL_MAX) {
        i__le.state = LINEEDIT__STATE_NORMAL;
        return LINEEDIT_RESULT_PENDING;
    } else if (b >= I__CSI_INTER_MIN && b <= I__CSI_PARAM_MAX) {
        i__le.csi_len++;
        if (i__le.csi_len >= I__LINEEDIT_CSI_MAX) {
            i__le.state = LINEEDIT__STATE_NORMAL;
            return i__lineedit_on_normal(b);
        }
        return LINEEDIT_RESULT_PENDING;
    }
    i__le.state = LINEEDIT__STATE_NORMAL;
    return i__lineedit_on_normal(b);
}

/** @brief Reset all editor state. */
void i_lineedit_init(void)
{
    i__lineedit_clear();
    i__le.state = LINEEDIT__STATE_NORMAL;
    i__le.last_was_cr = false;
    i__le.last = LINEEDIT_RESULT_PENDING;
}

/** @brief Clear the previous line if needed, swallow the LF of CRLF, run the state handler and record the result. */
lineedit_result_t i_lineedit_feed(uint8_t b)
{
    if (i__le.last == LINEEDIT_RESULT_LINE) {
        i__lineedit_clear();
    }

    i__le.last = LINEEDIT_RESULT_PENDING;

    if (i__le.state == LINEEDIT__STATE_NORMAL && i__le.last_was_cr && (char)b == '\n') {
        i__le.last_was_cr = false;
        return LINEEDIT_RESULT_PENDING;
    }
    lineedit_result_t ret = LINEEDIT_RESULT_PENDING;
    switch (i__le.state) {
    case LINEEDIT__STATE_NORMAL:
        ret = i__lineedit_on_normal(b);
        break;
    case LINEEDIT__STATE_ESC:
        ret = i__lineedit_on_esc(b);
        break;
    case LINEEDIT__STATE_CSI:
        ret = i__lineedit_on_csi(b);
        break;
    case LINEEDIT__STATE_SS3:
        ret = i__lineedit_on_ss3(b);
        break;
    }
    i__le.last_was_cr = ((char)b == '\r');
    if (ret != LINEEDIT_RESULT_PENDING) {
        i__le.last = ret;
    }
    return ret;
}

/** @brief Return the buffer only if the last result was LINE, else NULL. */
const char *i_lineedit_line(void)
{
    if (i__le.last == LINEEDIT_RESULT_LINE) {
        return i__le.buf;
    }
    return NULL;
}

/** @brief Return the number of stored bytes. */
size_t i_lineedit_len(void)
{
    return i__le.len;
}
