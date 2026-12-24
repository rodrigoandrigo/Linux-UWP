/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Guest fixture only: operates on a disposable test image, never packaged. */
extern long linux_call(long,long,long,long,long,long);
static long call(long n,long a,long b,long c) {return linux_call(n,a,b,c,0,0);}
int terminal_main(long argc,char **argv,char **envp) {
    (void)envp;if(argc!=2)return 2;
    if(argv[1][0]=='l') {
        return call(87,(long)"/home/.local/state/moco/editor-checkpoint",0,0)<0 || call(87,(long)"/home/.local/state/moco/session-checkpoint",0,0)<0;
    }
    if(argv[1][0]=='c' || argv[1][0]=='s') {
        int clean=argv[1][0]=='s';
        const char *data=clean?"MOCO_EDITOR_V1\n/home/Documents/note.txt\n1 19 5 0\n":"MOCO_SESSION_V1\n1\n";
        long length=0;while(data[length])++length;
        const char *path=clean?"/home/.local/state/moco/editor-checkpoint":"/home/.local/state/moco/session-checkpoint";
        long fd=linux_call(257,-100,(long)path,0x201,0600,0);
        if(fd<0)return 3;
        int error=call(1,fd,(long)data,length)!=length;
        if(call(74,fd,0,0))error=1;
        if(call(3,fd,0,0))error=1;
        return error;
    }
    return 2;
}
