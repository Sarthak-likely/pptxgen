/* office.c — unified front-end that routes a source file to the correct
 * generator by extension:
 *   .pres       -> pptxgen (present)
 *   .docxbuild  -> docxgen
 *   .xlsxbuild  -> xlsxgen
 * Usage:  office <input> [output]
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr,
            "usage: office <input>\n"
            "  input.pres      -> .pptx (present)\n"
            "  input.docxbuild  -> .docx (docxgen)\n"
            "  input.xlsxbuild  -> .xlsx (xlsxgen)\n");
        return 1;
    }
    const char *in = argv[1];
    const char *out = argc > 2 ? argv[2] : NULL;
    const char *ext = strrchr(in, '.');
    const char *prog = NULL;
    char default_out[256];

    if (ext && !strcmp(ext, ".pres")) {
        prog = "present";
        if (!out) { out = default_out; snprintf(default_out, sizeof default_out, "output.pptx"); }
    } else if (ext && !strcmp(ext, ".docxbuild")) {
        prog = "docxgen";
        if (!out) { out = default_out; snprintf(default_out, sizeof default_out, "%s", in); default_out[strlen(default_out)-strlen(".docxbuild")] = 0; strcat(default_out, ".docx"); }
    } else if (ext && !strcmp(ext, ".xlsxbuild")) {
        prog = "xlsxgen";
        if (!out) { out = default_out; snprintf(default_out, sizeof default_out, "%s", in); default_out[strlen(default_out)-strlen(".xlsxbuild")] = 0; strcat(default_out, ".xlsx"); }
    } else {
        fprintf(stderr, "office: unknown extension for %s (use .pres/.docxbuild/.xlsxbuild)\n", in);
        return 1;
    }

    /* resolve generator next to this executable */
    char self[1024];
    size_t got = readlink("/proc/self/exe", self, sizeof self - 1);
    char bindir[1024] = "";
    if (got > 0 && got < sizeof self) {
        self[got] = 0;
        char *slash = strrchr(self, '/');
        if (slash) { size_t l = (size_t)(slash - self); memcpy(bindir, self, l); bindir[l] = 0; }
    }
    char cmd[1024];
    if (bindir[0]) snprintf(cmd, sizeof cmd, "\"%s/%s\" \"%s\" \"%s\"", bindir, prog, in, out);
    else snprintf(cmd, sizeof cmd, "%s \"%s\" \"%s\"", prog, in, out);
    return system(cmd);
}
