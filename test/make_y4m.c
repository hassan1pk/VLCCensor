/* Self-timestamping 320x240 @10fps 6s I420 Y4M test clip.
 *   base brightness = 40 + idx*3   (so meanY encodes the source frame index)
 *   + an 8px checkerboard of +/-20 (so edges exist -> pixelation is detectable)
 *   neutral chroma.
 * Analyzer can thus recover source time from meanY, and detect blackout
 * (meanY~16) and pixelation (checkerboard averaged away -> low edge energy). */
#include <stdio.h>
#include <stdlib.h>

#define W 320
#define H 240
#define FPS 10
#define SECS 6
#define NF (FPS*SECS)

int main(int argc, char **argv)
{
    FILE *f = fopen(argc > 1 ? argv[1] : "clip.y4m", "wb");
    if (!f) { perror("open"); return 1; }
    fprintf(f, "YUV4MPEG2 W%d H%d F%d:1 Ip A1:1 C420jpeg\n", W, H, FPS);

    unsigned char *Y = malloc(W*H);
    unsigned char *C = malloc((W/2)*(H/2));
    for (int i = 0; i < (W/2)*(H/2); i++) C[i] = 128;

    for (int n = 0; n < NF; n++)
    {
        int base = 40 + n*3;                 /* 40..217 over 60 frames */
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
            {
                int checker = (((x/8) + (y/8)) & 1) ? 20 : -20;
                int v = base + checker;
                Y[y*W+x] = (unsigned char)(v < 0 ? 0 : v > 255 ? 255 : v);
            }
        fwrite("FRAME\n", 1, 6, f);
        fwrite(Y, 1, W*H, f);
        fwrite(C, 1, (W/2)*(H/2), f);
        fwrite(C, 1, (W/2)*(H/2), f);
    }
    free(Y); free(C); fclose(f);
    printf("wrote %d frames (base 40..%d)\n", NF, 40 + (NF-1)*3);
    return 0;
}
