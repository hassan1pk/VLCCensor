#include "../src/censor_parse.h"
#include <stdio.h>
#include <string.h>

static void names(unsigned f, char *out)
{
    out[0] = '\0';
    if (f & CENSOR_FLAG_VBL) strcat(out, "VBL ");
    if (f & CENSOR_FLAG_VBO) strcat(out, "VBO ");
    if (f & CENSOR_FLAG_AM)  strcat(out, "AM ");
    if (!f) strcat(out, "(none)");
}

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "sample.censor";
    censor_schedule_t s = {0};
    int errors = 0;
    int rc = censor_parse_file(path, &s, &errors);
    if (rc) { printf("parse failed rc=%d\n", rc); return 1; }

    printf("parsed %zu entries, %d errors\n", s.count, errors);
    char buf[64];
    for (size_t i = 0; i < s.count; i++)
    {
        names(s.entries[i].flags, buf);
        printf("  [%zu] %8lld..%8lld us  flags=%s\n", i,
               (long long)s.entries[i].start_us,
               (long long)s.entries[i].end_us, buf);
    }

    /* spot checks against the sample timeline (guard = 0) */
    struct { double t; } probes[] = {
        {39.0}, {40.0}, {42.15}, {43.0}, {47.0}, {50.0}, {52.0}, {55.0}, {59.0}
    };
    printf("\nflags_at probes (guard=0):\n");
    for (unsigned i = 0; i < sizeof(probes)/sizeof(probes[0]); i++)
    {
        int64_t t = (int64_t)(probes[i].t * 1000000);
        names(censor_flags_at(&s, t, 0), buf);
        printf("  t=%6.2fs -> %s\n", probes[i].t, buf);
    }

    /* guard test: 150ms before first window should now censor */
    names(censor_flags_at(&s, (int64_t)(39.7 * 1e6), 150000), buf);
    printf("\nt=39.70s guard=150ms -> %s (expect VBL AM)\n", buf);

    censor_schedule_clear(&s);
    return 0;
}
