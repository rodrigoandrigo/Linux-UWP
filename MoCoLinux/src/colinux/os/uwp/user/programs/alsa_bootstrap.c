/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
static int copy(const char *source,const char *target){int in=open(source,O_RDONLY),out=open(target,O_WRONLY|O_CREAT|O_TRUNC,0644);if(in<0 || out<0)return -1;char bytes[8192];ssize_t size;while((size=read(in,bytes,sizeof bytes))>0){ssize_t at=0;while(at<size){ssize_t n=write(out,bytes+at,(size_t)(size-at));if(n<=0)return -1;at+=n;}}int error=size<0 || fsync(out);close(in);close(out);return error;}
int main(int argc,char **argv){if(argc!=2)return 2;mkdir("/home/lib",0755);if(copy("/home/apps/asound/program","/home/lib/libasound.so.2") || copy("/home/apps/asound/program.moco","/home/lib/libasound.so.2.moco")){perror("alsa library staging");return 3;}setenv("LD_LIBRARY_PATH","/home/lib",1);execl("/home/apps/alsa/program","alsa",argv[1],(char*)0);perror("alsa exec");return 4;}
