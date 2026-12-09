/* UTF-8 <-> UTF-16 crossing of the x86_64-windows target (design S8
 * 3.5, win_conv.h): the public path and value encoding is UTF-8, every
 * WinAPI call at the boundary takes UTF-16. Both converters use
 * CP_UTF8 and report failure by returning 0, leaving errno untouched -
 * the caller owns the mapping (open() says EINVAL, the environment
 * loader just skips the entry). */
#ifndef GS_WIN_CONV_H
#define GS_WIN_CONV_H

#include <win/win_base.h>

/* A C string (the NUL travels with it) into dst; dst_chars must leave
 * room for the terminator. Returns the number of WCHAR units written
 * including the NUL, 0 on invalid input. */
int gs_win_utf8_path(const char *utf8, WCHAR *dst, int dst_chars);

/* Raw UTF-8 -> UTF-16: src_bytes units of input (a negative count
 * means "up to the NUL"), dst_chars capacity. Returns the units
 * written (including the NUL when the input carried one), 0 on
 * failure. */
int gs_win_utf8_to_utf16(const char *src, int src_bytes, WCHAR *dst,
                         int dst_chars);

/* UTF-16 -> UTF-8: src_chars units (a negative count means "up to the
 * NUL"), dst_bytes capacity. Returns the bytes written, 0 on failure.
 * No terminator is written: an explicit-length input converts verbatim
 * and the caller NUL-terminates what it owns - the same rule the
 * implementation comments in conv.c (fix round 1: the comment used to
 * promise a terminator "when the input carried one", which only the
 * negative-count form could ever deliver). */
int gs_win_utf16_to_utf8(const WCHAR *src, int src_chars, char *dst,
                         int dst_bytes);

#endif /* GS_WIN_CONV_H */
