/* Classify each captured raw-I420 320x240 frame and recover its source time.
 *   meanY < 30                  -> BLACKOUT (VBO)
 *   else edgeEnergy < 5         -> PIXELATE (VBL)
 *   else                        -> normal
 * Source frame index recovered from meanY: idx = round((meanY-40)/3),
 * source time = idx/10 s. Prints the captured timeline collapsed to the
 * SOURCE-TIME transitions so timing can be checked against the .censor file. */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#define W 320
#define H 240
#define YS (W*H)
#define CS ((W/2)*(H/2))
#define FS (YS + 2*CS)

static const char *classify(double meanY, double edge)
{
    if (meanY < 30)  return "BLACKOUT";
    if (edge  < 2.0) return "PIXELATE";   /* real pixelate ~0.6; normal ~5+ */
    return "normal";
}

int main(int argc, char **argv)
{
    FILE *f = fopen(argc > 1 ? argv[1] : "vout.yuv", "rb");
    if (!f) { perror("open"); return 1; }

    unsigned char *fr = malloc(FS);
    const char *prev = "";
    int n = 0;
    double last_src = -1;

    while (fread(fr, 1, FS, f) == (size_t)FS)
    {
        double sumY = 0;
        for (int i = 0; i < YS; i++) sumY += fr[i];
        double meanY = sumY / YS;

        double edge = 0; long cnt = 0;
        for (int y = 0; y < H; y++)
            for (int x = 1; x < W; x++) { edge += abs(fr[y*W+x]-fr[y*W+x-1]); cnt++; }
        edge /= cnt;

        const char *cls = classify(meanY, edge);
        double src = (meanY >= 30) ? ((meanY - 40.0)/3.0)/10.0 : last_src;
        if (meanY >= 30) last_src = src;

        if (cls != prev)
        {
            printf("cap#%-4d src~%5.2fs  -> %-8s (meanY=%.1f edge=%.2f)\n",
                   n, src, cls, meanY, edge);
            prev = cls;
        }
        n++;
    }
    printf("(total %d captured frames)\n", n);
    free(fr); fclose(f);
    return 0;
}
