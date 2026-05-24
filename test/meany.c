/* Print mean luma per frame of a raw I420 file. args: file W H fps */
#include <stdio.h>
#include <stdlib.h>
int main(int c,char**v){
    if(c<4){fprintf(stderr,"usage: meany file W H [fps]\n");return 2;}
    FILE*f=fopen(v[1],"rb"); if(!f){perror("open");return 1;}
    int W=atoi(v[2]),H=atoi(v[3]); double fps=c>4?atof(v[4]):25.0;
    long ys=(long)W*H, fs=ys*3/2;
    unsigned char*fr=malloc(fs); int n=0; const char*prev="";
    while(fread(fr,1,fs,f)==(size_t)fs){
        double s=0; for(long i=0;i<ys;i++) s+=fr[i];
        double m=s/ys; const char*cls=m<30?"BLACK":"normal";
        if(cls!=prev){printf("frame %d  t~%.2fs  meanY=%.1f -> %s\n",n,n/fps,m,cls);prev=cls;}
        n++;
    }
    printf("(%d frames)\n",n); free(fr); fclose(f); return 0;
}
