/* The UTF-8 <-> UTF-16 converters of the x86_64-windows target (design
 * S8 4.5): the public encoding of paths and values is UTF-8, the
 * WinAPI boundary is UTF-16, the bridge is CP_UTF8 in both directions.
 * MB_ERR_INVALID_CHARS refuses non-UTF-8 bytes instead of mapping them
 * silently, so a malformed path fails at the boundary rather than
 * creating a file with a mangled name (Review Focus 4: the Cyrillic
 * round trip must be lossless). */
#include <win/win_conv.h>

/* The strict flag of MultiByteToWideChar (CP_UTF8 only). */
#define GS_MB_ERR_INVALID_CHARS 0x00000008UL

int gs_win_utf8_to_utf16(const char *src, int src_bytes, WCHAR *dst,
                         int dst_chars) {
    if (!src || (!dst && dst_chars > 0)) {
        return 0;
    }
    if (src_bytes < 0) {
        /* Up to the NUL, the NUL travels in the output. */
        src_bytes = 0;
        while (src[src_bytes]) {
            src_bytes++;
        }
        src_bytes++;
    }
    return MultiByteToWideChar(CP_UTF8, GS_MB_ERR_INVALID_CHARS, src,
                               src_bytes, dst, dst_chars);
}

int gs_win_utf16_to_utf8(const WCHAR *src, int src_chars, char *dst,
                         int dst_bytes) {
    if (!src || (!dst && dst_bytes > 0)) {
        return 0;
    }
    if (src_chars < 0) {
        src_chars = 0;
        while (src[src_chars]) {
            src_chars++;
        }
    }
    /* WideCharToMultiByte with cchMultiByte = -1 writes a terminator
     * we would have to account for; an explicit length keeps the byte
     * count exact (a directory name is not NUL-terminated in the find
     * data buffer). The caller NUL-terminates what it owns. */
    return WideCharToMultiByte(CP_UTF8, 0, src, src_chars, dst, dst_bytes,
                               0, 0);
}

int gs_win_utf8_path(const char *utf8, WCHAR *dst, int dst_chars) {
    if (!utf8 || !*utf8) {
        return 0; /* the caller maps an empty path to ENOENT */
    }
    return gs_win_utf8_to_utf16(utf8, -1, dst, dst_chars);
}
