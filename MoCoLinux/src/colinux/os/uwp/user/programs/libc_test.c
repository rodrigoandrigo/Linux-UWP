/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/utsname.h>
static __thread int thread_value = 47;
extern char** environ;
int main(int argc,char** argv) {
    if(argc>0 && argv[0][0]) { char saved=argv[0][0]; argv[0][0]='X'; if(argv[0][0]!='X') return 118; argv[0][0]=saved; }
    char* home=getenv("HOME");
    if(!home || !*home) return 119;
    char savedHome=*home; *home='X'; if(*home!='X') return 120; *home=savedHome;
    if(thread_value!=47) return 101;
    if(argc==2 && !strcmp(argv[1],"--again")) {
        puts("musl: libc startup and TLS reset after exec OK");
        if(fflush(stdout)) return 110;
        char* next[]={"/bin/moco-terminal","--from-exec",0};
        execve(next[0],next,environ); return 111;
    }
    thread_value=73;
    struct utsname name;
    if(uname(&name) || strcmp(name.sysname,"Linux")) return 102;
    char* data=malloc(8192);
    if(!data) return 103;
    memset(data,'x',8192); data[8191]=0;
    if(strlen(data)!=8191 || thread_value!=73) return 104;
    char* grown=realloc(data,32768);
    if(!grown || grown[0]!='x' || grown[8190]!='x' || grown[8191]!=0) return 106;
    free(grown);
    data=calloc(64,32);
    if(!data) return 107;
    for(int i=0;i<2048;++i) if(data[i]) return 108;
    free(data);
    FILE* file=fopen("/home/musl-note.txt","r");
    if(file) {
        char previous[64];
        if(!fgets(previous,sizeof(previous),file) || strcmp(previous,"musl-file-73\n") || fclose(file)) return 117;
        puts("musl: previous session file OK");
    }
    file=fopen("/home/musl-note.txt","w+");
    if(!file) return 112;
    if(fprintf(file,"musl-file-%d\n",thread_value)!=13 || fflush(file) || fsync(fileno(file))) return 113;
    rewind(file);
    char line[64];
    if(!fgets(line,sizeof(line),file) || strcmp(line,"musl-file-73\n") || fclose(file)) return 114;
    errno=0;
    if(close(63)!=-1 || errno!=EBADF) return 105;
    printf("musl: main TLS malloc errno uname OK (%s)\n",name.release);
    puts("musl: stdio file write/read and allocation growth OK");
    if(fflush(stdout)) return 115;
    char* next[]={argv[0],"--again",0};
    execve(next[0],next,environ); return 116;
}
