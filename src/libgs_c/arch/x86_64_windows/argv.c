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
 * count. The parser is a port of the reference CommandLineToArgvW
 * algorithm (wine's shcore implementation, the Windows rules), checked
 * differentially against it under Wine - 21+ command lines, 0 diffs:
 *   - the first token (the executable path) ends at the next quote
 *     when the line itself starts with one, else at the next space,
 *     with no backslash or quote interpretation inside;
 *   - later arguments separate on space/tab only when no quote is
 *     open; a run of quotes closes mod 3, the remainder deciding how
 *     many literal quotes the run leaves;
 *   - 2n backslashes before a quote shrink to n and let the quote act,
 *     2n+1 shrink to n and leave the quote literal.
 * An unbalanced trailing quote ends the last token at the end of the
 * line: the loop can no longer run past the line's NUL, which the
 * first cut did (S8 task 2 review I1). A degenerate empty command line
 * returns one empty token where the reference would answer with
 * GetModuleFileNameW - a real CreateProcess never sends one.
 * An empty quoted section still opens a (possibly empty) token: the
 * way `prog "" rest` keeps its empty second argument. */
static unsigned long gs_parse_cmdline(const WCHAR *cmd, WCHAR *out,
                                      const WCHAR **toks)
{
    unsigned long ntok = 0;
    const WCHAR *p = cmd;
    WCHAR *d = out;
    int qcount = 0, bcount = 0;

    /* argv[0], the executable path: its own rules - no backslash or
     * quote interpretation, and a leading quote closes the token at
     * the next quote, no matter what (even an escaped one). */
    toks[ntok++] = d;
    if (*p == '"') {
        p++;
        while (*p) {
            if (*p == '"') {
                p++;
                break;
            }
            *d++ = *p++;
        }
    } else {
        while (*p && *p != ' ' && *p != '\t')
            *d++ = *p++;
    }
    *d++ = 0;
    while (*p == ' ' || *p == '\t') p++;
    if (!*p)
        return ntok;

    /* The arguments after argv[0]. */
    toks[ntok++] = d;
    for (; *p; p++) {
        WCHAR c = *p;
        if ((c == ' ' || c == '\t') && qcount == 0) {
            /* No quote open: the token ends here, the rest of the
             * separator run is skipped, the next token starts here.
             * With a quote open the space is an ordinary character.
             * The backslash run belongs to the token that just ended:
             * carrying it into the next token would rewind past its
             * NUL at the next quote. */
            *d++ = 0;
            bcount = 0;
            while (p[1] == ' ' || p[1] == '\t') p++;
            if (p[1]) toks[ntok++] = d;
        } else if (c == '\\') {
            /* Copied at once and taken back at the quote that may
             * follow: 2n shrink to n and let the quote act, 2n+1 to n
             * plus a literal quote. */
            *d++ = c;
            bcount++;
        } else if (c == '"') {
            if ((bcount & 1) == 0) {
                d -= bcount / 2;
                qcount++;
            } else {
                d = d - bcount / 2 - 1;
                *d++ = '"';
            }
            bcount = 0;
            /* A run of quotes: the opening one counted, every third
             * quote of the run leaves a literal quote, a remainder of
             * two closes the quoted section. */
            while (p[1] == '"') {
                if (++qcount == 3) {
                    *d++ = '"';
                    qcount = 0;
                }
                p++;
            }
            if (qcount == 2)
                qcount = 0;
        } else {
            *d++ = c;
            bcount = 0;
        }
    }
    *d = 0;
    return ntok;
}

/* Test hook: differential probes (Task 2 review, Task 8 interop) link
 * against this thin wrapper instead of reaching into the static parser. */
unsigned long gs_parse_cmdline_export(const WCHAR *cmd, WCHAR *out,
                                      const WCHAR **toks) {
    return gs_parse_cmdline(cmd, out, toks);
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
