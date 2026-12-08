/* The argv builder of the x86_64-windows entry (design S8 4.2): the
 * command line comes from GetCommandLineW (kernel32; shell32's
 * CommandLineToArgvW is outside the import surface), is split by our
 * parser under the Windows quoting rules, and each token is converted
 * UTF-16 -> UTF-8 with WideCharToMultiByte(CP_UTF8). argv[0] is the
 * full first token, never trimmed.
 *
 * Storage is HeapAlloc'd on the process heap, not malloc'd: the
 * malloc core reaches this target in Task 3, and argv lives for the
 * whole process anyway, so nothing here is ever freed.
 */
#include <win/win_base.h>

/* Split the command line into dequoted tokens, packed NUL-terminated
 * into `out`; toks receives each token's start. Returns the token
 * count. The rules (msvcrt/CommandLineToArgvW compatible):
 *   - 2n backslashes + '"' -> n backslashes, toggle quoting;
 *   - 2n+1 backslashes + '"' -> n backslashes and a literal '"', no
 *     toggle;
 *   - '"' '"' inside quotes -> one literal '"';
 *   - space/tab outside quotes ends the token.
 * An empty quoted section still opens a (possibly empty) token: the
 * way `prog "" rest` keeps its empty second argument. */
static unsigned long gs_parse_cmdline(const WCHAR *cmd, WCHAR *out,
                                      const WCHAR **toks)
{
    unsigned long ntok = 0, o = 0, bs = 0;
    int in_quotes = 0;
    const WCHAR *tok = 0;
    const WCHAR *p;
    for (p = cmd; ; p++) {
        WCHAR c = *p;
        if (c == '\\') {
            bs++;
            continue;
        }
        if (c == '"') {
            unsigned long i;
            for (i = 0; i < bs / 2; i++) out[o++] = '\\';
            if (bs & 1) {
                bs = 0;
                out[o++] = '"';
                continue;
            }
            bs = 0;
            if (in_quotes && p[1] == '"') {
                out[o++] = '"';
                p++;
                continue;
            }
            in_quotes = !in_quotes;
            if (!tok) tok = out + o;
            continue;
        }
        while (bs) {
            out[o++] = '\\';
            bs--;
        }
        if (c == ' ' || c == '\t' || c == 0) {
            if (tok) {
                out[o++] = 0;
                toks[ntok++] = tok;
                tok = 0;
            }
            if (c == 0) break;
            continue;
        }
        if (!tok) tok = out + o;
        out[o++] = c;
    }
    return ntok;
}

char **gs_windows_argv_get(int *argc)
{
    HANDLE heap = GetProcessHeap();
    const WCHAR *cmd = GetCommandLineW();
    unsigned long len = 0;
    while (cmd[len]) len++;
    /* A token takes at least one character plus a separator, so
     * len/2+1 is the token ceiling; the dequoted text is never longer
     * than the command line itself. */
    WCHAR *text = HeapAlloc(heap, 0, (len + 1) * sizeof(WCHAR));
    const WCHAR **toks = HeapAlloc(heap, 0, (len / 2 + 2) * sizeof(*toks));
    char **argv;
    unsigned long n, i;
    if (!text || !toks) goto failed;
    n = gs_parse_cmdline(cmd, text, toks);
    argv = HeapAlloc(heap, 0, (n + 1) * sizeof(char *));
    if (!argv) goto failed;
    for (i = 0; i < n; i++) {
        int bytes = WideCharToMultiByte(CP_UTF8, 0, toks[i], -1, 0, 0, 0, 0);
        if (bytes <= 0) goto failed;
        argv[i] = HeapAlloc(heap, 0, (size_t)bytes);
        if (!argv[i]) goto failed;
        if (WideCharToMultiByte(CP_UTF8, 0, toks[i], -1, argv[i], bytes,
                                0, 0) <= 0)
            goto failed;
    }
    argv[n] = 0;
    *argc = (int)n;
    return argv;

failed:
    /* No malloc yet to report through, and no stdio to print with:
     * a failed start dies loudly (the abort-ish code, 134). */
    ExitProcess(134);
}
