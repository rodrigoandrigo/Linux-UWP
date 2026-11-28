/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/syscall.h>
extern char** environ;
#define CHECK(test) do { if(!(test)) { printf("filesystem TEST FAIL line %d: %s (errno=%d)\n",__LINE__,#test,errno); fflush(stdout); return 100; } } while(0)
int main(int argc,char** argv) {
    if(argc==2 && !strcmp(argv[1],"--again")) {
        struct stat st;
        CHECK(stat("/home/posix-validation/moved",&st)==0 && st.st_size==3 && (st.st_mode&0777)==0640);
        puts("filesystem: metadata survives exec OK"); CHECK(fflush(stdout)==0);
        char* next[]={"/bin/moco-terminal","--from-exec",0}; execve(next[0],next,environ); CHECK(0);
    }
    struct stat previous;
    if(stat("/home/posix-validation/moved",&previous)==0) {
        CHECK(S_ISREG(previous.st_mode) && previous.st_size==3 && (previous.st_mode&0777)==0640 && previous.st_nlink==1);
        puts("filesystem: previous session metadata OK");
    } else CHECK(errno==ENOENT);
    CHECK(mkdir("/home/posix-validation",0700)==0 || errno==EEXIST);
    int dir=open("/home/posix-validation",O_RDONLY|O_DIRECTORY|O_CLOEXEC); CHECK(dir>=3);
    unlinkat(dir,"record",0); unlinkat(dir,"hard",0); unlinkat(dir,"soft",0); unlinkat(dir,"moved",0);
    int file=openat(dir,"record",O_CREAT|O_TRUNC|O_RDWR|O_CLOEXEC,0600); CHECK(file>=3);
    CHECK(write(file,"metadata",8)==8 && fsync(file)==0);
    struct stat fdStat,pathStat,linkStat;
    CHECK(fstat(file,&fdStat)==0 && S_ISREG(fdStat.st_mode) && fdStat.st_size==8);
    CHECK(fstatat(dir,"record",&pathStat,0)==0 && pathStat.st_ino==fdStat.st_ino && pathStat.st_dev==fdStat.st_dev);
    CHECK(pathStat.st_nlink==1 && (pathStat.st_mode&0777)==0600 && pathStat.st_blksize>0);
    CHECK(pathStat.st_mtim.tv_sec>0 && pathStat.st_mtim.tv_nsec>=0 && pathStat.st_mtim.tv_nsec<1000000000);
    struct statx extended;
    CHECK(statx(dir,"record",0,STATX_BASIC_STATS,&extended)==0 && extended.stx_ino==fdStat.st_ino && extended.stx_size==8);
    CHECK(major(pathStat.st_dev)==extended.stx_dev_major && minor(pathStat.st_dev)==extended.stx_dev_minor);
    CHECK(fchmod(file,0640)==0 && ftruncate(file,3)==0 && fstat(file,&fdStat)==0 && fdStat.st_size==3 && (fdStat.st_mode&0777)==0640);
    CHECK(faccessat(dir,"record",R_OK|W_OK,0)==0);
    CHECK(linkat(dir,"record",dir,"hard",0)==0 && fstatat(dir,"hard",&linkStat,0)==0);
    CHECK(linkStat.st_ino==fdStat.st_ino && linkStat.st_nlink==2);
    CHECK(symlinkat("record",dir,"soft")==0);
    CHECK(fstatat(dir,"soft",&linkStat,AT_SYMLINK_NOFOLLOW)==0 && S_ISLNK(linkStat.st_mode) && linkStat.st_size==6);
    CHECK(fstatat(dir,"soft",&linkStat,0)==0 && linkStat.st_ino==fdStat.st_ino && S_ISREG(linkStat.st_mode));
    char target[16]; memset(target,'!',sizeof(target));
    CHECK(readlinkat(dir,"soft",target,sizeof(target))==6 && !memcmp(target,"record",6) && target[6]=='!');
    CHECK(readlinkat(dir,"soft",target,0)==0); // musl probes with a one-byte temporary
    errno=0; CHECK(syscall(SYS_readlinkat,dir,"soft",target,0)==-1 && errno==EINVAL);
    errno=0; CHECK(syscall(SYS_readlinkat,dir,"soft",target,-1)==-1 && errno==EINVAL);
    CHECK(renameat(dir,"record",dir,"moved")==0);
    errno=0; CHECK(fstatat(dir,"soft",&linkStat,0)==-1 && errno==ENOENT);
    CHECK(fstatat(dir,"soft",&linkStat,AT_SYMLINK_NOFOLLOW)==0 && S_ISLNK(linkStat.st_mode));
    CHECK(fstatat(dir,"moved",&linkStat,0)==0 && linkStat.st_ino==fdStat.st_ino);
    CHECK(stat("/home/posix-validation/moved",&linkStat)==0 && lstat("/home/posix-validation/soft",&linkStat)==0 && S_ISLNK(linkStat.st_mode));
    puts("filesystem: stat ABI, directory-relative files, hardlinks and symlinks OK");
    int absolute=openat(-1,"/home/posix-validation/moved",O_RDONLY); CHECK(absolute>=3); CHECK(close(absolute)==0);
    errno=0; CHECK(openat(-1,"moved",O_RDONLY)==-1 && errno==EBADF);
    errno=0; CHECK(syscall(SYS_newfstatat,dir,"moved",(void*)1,0)==-1 && errno==EFAULT);
    errno=0; CHECK(syscall(SYS_statx,dir,"moved",0,STATX_BASIC_STATS,(void*)1)==-1 && errno==EFAULT);
    errno=0; CHECK(fstat(63,&linkStat)==-1 && errno==EBADF);
    errno=0; CHECK(syscall(SYS_fstat,-100,&linkStat)==-1 && errno==EBADF);
    errno=0; CHECK(syscall(SYS_newfstatat,dir,"moved",&linkStat,0x2000)==-1 && errno==EINVAL);
    errno=0; CHECK(syscall(SYS_newfstatat,dir,"moved",&linkStat,0x20000000)==-1 && errno==EINVAL);
    CHECK(syscall(SYS_newfstatat,file,"",&linkStat,AT_EMPTY_PATH)==0 && linkStat.st_ino==fdStat.st_ino);
    DIR* entries=fdopendir(dup(dir)); CHECK(entries!=0);
    int seen=0; struct dirent* entry;
    while((entry=readdir(entries))) if(!strcmp(entry->d_name,"moved")) seen=1;
    CHECK(seen && closedir(entries)==0);
    CHECK(unlinkat(dir,"soft",0)==0 && unlinkat(dir,"hard",0)==0);
    CHECK(fstat(file,&fdStat)==0 && fdStat.st_nlink==1 && fsync(file)==0);
    CHECK(close(file)==0 && close(dir)==0);
    puts("filesystem: libc directory iteration, errors and empty-path descriptors OK"); CHECK(fflush(stdout)==0);
    char* next[]={argv[0],"--again",0}; execve(next[0],next,environ); CHECK(0);
}
