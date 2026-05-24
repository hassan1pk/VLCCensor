/* Read raw mono s16 @44100, print RMS per 0.1s and mark silent windows.
 * Sample index is exact time, so this validates audio-mute timing precisely. */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#define RATE 44100
#define WIN (RATE/10)   /* 0.1s */

int main(int argc,char**argv){
    FILE*f=fopen(argc>1?argv[1]:"aout.pcm","rb");
    if(!f){perror("open");return 1;}
    short *buf=malloc(WIN*sizeof(short));
    int w=0; const char*prev="";
    size_t got;
    while((got=fread(buf,sizeof(short),WIN,f))>0){
        double sum=0; for(size_t i=0;i<got;i++) sum+=(double)buf[i]*buf[i];
        double rms=sqrt(sum/got);
        const char*cls = rms<50 ? "MUTED" : "audible";
        if(cls!=prev){ printf("t~%4.1fs  %-7s (rms=%.0f)\n", w*0.1, cls, rms); prev=cls; }
        w++;
    }
    printf("(total %.1fs)\n", w*0.1);
    free(buf); fclose(f);
    return 0;
}
