/* 6s mono s16 44100Hz 440Hz sine WAV. Mute zeroes samples -> RMS drops to 0. */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

#define RATE 44100
#define SECS 6
#define N (RATE*SECS)

static void w32(FILE*f,unsigned v){fputc(v&255,f);fputc((v>>8)&255,f);fputc((v>>16)&255,f);fputc((v>>24)&255,f);}
static void w16(FILE*f,unsigned v){fputc(v&255,f);fputc((v>>8)&255,f);}

int main(int argc,char**argv){
    FILE*f=fopen(argc>1?argv[1]:"tone.wav","wb");
    if(!f){perror("open");return 1;}
    unsigned data=N*2;
    fwrite("RIFF",1,4,f); w32(f,36+data); fwrite("WAVE",1,4,f);
    fwrite("fmt ",1,4,f); w32(f,16); w16(f,1); w16(f,1);
    w32(f,RATE); w32(f,RATE*2); w16(f,2); w16(f,16);
    fwrite("data",1,4,f); w32(f,data);
    for(int i=0;i<N;i++){
        int s=(int)(10000.0*sin(2*M_PI*440.0*i/RATE));
        w16(f,(unsigned short)s);
    }
    fclose(f);
    printf("wrote %d samples (%ds)\n",N,SECS);
    return 0;
}
