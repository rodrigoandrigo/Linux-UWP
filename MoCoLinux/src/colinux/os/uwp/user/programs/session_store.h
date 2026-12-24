/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
static inline int session_atomic_save(const char *path,const char *data,size_t size) {
    char temporary[700];if(snprintf(temporary,sizeof temporary,"%s.moco-tmp",path)>=(int)sizeof temporary)return -1;
    int fd=open(temporary,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);if(fd<0)return -1;
    size_t done=0;int failed=0;
    while(done<size) {ssize_t n=write(fd,data+done,size-done);if(n<0 && errno==EINTR)continue;if(n<=0){failed=1;break;}done+=(size_t)n;}
    if(fsync(fd))failed=1;if(close(fd))failed=1;
    if(!failed && !rename(temporary,path))return 0;
    unlink(temporary);return -1;
}
static inline int session_read_text(const char *path,char *data,size_t capacity,size_t *size) {
    FILE *file=fopen(path,"rb");if(!file)return -1;
    size_t n=fread(data,1,capacity,file);int error=ferror(file);fclose(file);
    if(error || n>=capacity || memchr(data,0,n))return -2;
    data[n]=0;if(size)*size=n;return 0;
}
