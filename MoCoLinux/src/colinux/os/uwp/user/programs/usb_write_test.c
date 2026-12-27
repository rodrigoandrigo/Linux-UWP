/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/uio.h>
#include <sys/syscall.h>
#include "session_lifecycle.h"
#include "session_store.h"
#define CHECK(x) do{if(!(x)){printf("FAIL usb-write line=%d errno=%d\n",__LINE__,errno);return 1;}}while(0)
static unsigned char data[262181];
static const char *final="/mnt/usb/test-drive/write-area/final.bin";
static void *append(void *arg){
 int fd=open("/mnt/usb/test-drive/write-area/append.txt",O_WRONLY|O_APPEND);if(fd<0)return (void*)1;
 unsigned char record[32];memset(record,'A'+(int)(size_t)arg,sizeof record);record[31]='\n';
 for(int i=0;i<16;++i)if(write(fd,record,sizeof record)!=(ssize_t)sizeof record){close(fd);return (void*)2;}
 return (void*)(size_t)(close(fd)!=0);
}
int main(int argc,char **argv){
 for(size_t i=0;i<sizeof data;++i)data[i]=(unsigned char)(i*13+7);
 if(argc>1 && !strcmp(argv[1],"flush-error")){
  int fd=open(final,O_RDWR);CHECK(fd>=0);CHECK(pwrite(fd,data,3,0)==3);
  errno=0;CHECK(syscall(SYS_syncfs,fd)==-1 && errno==EIO);errno=0;CHECK(fsync(fd)==-1 && errno==EIO);
  errno=0;CHECK(close(fd)==-1 && errno==EIO);errno=0;CHECK(fcntl(fd,F_GETFD)==-1 && errno==EBADF);
  int next=open("/home/usb-close-guard.txt",O_CREAT|O_TRUNC|O_WRONLY,0600);CHECK(next==fd);CHECK(write(next,"guard",5)==5);CHECK(!close(next));CHECK(!unlink("/home/usb-close-guard.txt"));
  puts("usb-write: injected flush EIO propagated by syncfs/fsync/close; descriptor safely retired OK");return 0;
 }
 if(argc>1 && !strcmp(argv[1],"pause")){
  int fd=open(final,O_RDWR);CHECK(fd>=0);CHECK(pwrite(fd,"run",3,0)==3);CHECK(!fsync(fd));lifecycle_register(16);
  long generation=0;for(int i=0;i<15000 && !generation;++i){generation=lifecycle_checkpoint(16);if(!generation)usleep(1000);}CHECK(generation>0);
  lifecycle_ack(16,generation,0);long resumed=0;for(int i=0;i<15000 && !resumed;++i){resumed=lifecycle_resumed(16);if(!resumed)usleep(1000);}CHECK(resumed==generation);
  char bytes[3];CHECK(pread(fd,bytes,3,0)==3 && !memcmp(bytes,"run",3));CHECK(pwrite(fd,data,3,0)==3);CHECK(!fsync(fd));CHECK(!syscall(SYS_syncfs,fd));CHECK(!close(fd));
  puts("usb-write: active descriptor, checkpoint flush and resume preserved data OK");return 0;
 }
 if(argc>1 && !strcmp(argv[1],"verify")){
  unsigned char buffer[4096];size_t offset=0;int fd=open(final,O_RDONLY);CHECK(fd>=0);ssize_t n;
  while((n=read(fd,buffer,sizeof buffer))>0){CHECK(offset+(size_t)n<=sizeof data);CHECK(!memcmp(buffer,data+offset,(size_t)n));offset+=(size_t)n;}
  CHECK(!n && offset==sizeof data);CHECK(!close(fd));
  fd=open("/mnt/usb/test-drive/write-area/a\303\247\303\243o.txt",O_RDONLY);CHECK(fd>=0);CHECK(read(fd,buffer,sizeof buffer)==13);CHECK(!memcmp(buffer,"a\303\247\303\243o \303\265 \303\243\n",13));CHECK(!close(fd));
  struct stat st;CHECK(!stat("/mnt/usb/test-drive/write-area/append.txt",&st) && st.st_size==1024);
  puts("usb-write: persisted data and UTF-8 verified in a new Linux process OK");return 0;
 }
 struct statfs fs;CHECK(!statfs("/mnt/usb/test-drive",&fs));CHECK(fs.f_type==0x65735546 && !(fs.f_flags&1));
 CHECK(!mkdir("/mnt/usb/test-drive/write-area",0755));errno=0;CHECK(mkdir("/mnt/usb/test-drive/write-area",0755)==-1 && errno==EEXIST);
 CHECK(!session_atomic_save("/mnt/usb/test-drive/write-area/atomic.txt","first",5));
 CHECK(!session_atomic_save("/mnt/usb/test-drive/write-area/atomic.txt","desktop save",12));
 const char *path="/mnt/usb/test-drive/write-area/a\303\247\303\243o.txt";
 int fd=open(path,O_CREAT|O_EXCL|O_RDWR,0600);CHECK(fd>=0);CHECK(write(fd,"abcdef",6)==6);CHECK(!fsync(fd));
 errno=0;CHECK(open(path,O_CREAT|O_EXCL|O_RDWR,0600)==-1 && errno==EEXIST);
 CHECK(pwrite(fd,"XYZ",3,1)==3);char bytes[4096];CHECK(pread(fd,bytes,6,0)==6 && !memcmp(bytes,"aXYZef",6));
 CHECK(!ftruncate(fd,3));struct stat st;CHECK(!fstat(fd,&st) && st.st_size==3);CHECK(!ftruncate(fd,4096));
 CHECK(pread(fd,bytes,4093,3)==4093);for(int i=0;i<4093;++i)CHECK(!bytes[i]);CHECK(!fdatasync(fd));CHECK(!close(fd));
 CHECK(!truncate(path,2));fd=open(path,O_WRONLY|O_TRUNC);CHECK(fd>=0);CHECK(!fstat(fd,&st) && !st.st_size);
 struct iovec parts[2]={{"a\303\247\303\243o ",7},{"\303\265 \303\243\n",6}};CHECK(writev(fd,parts,2)==13);CHECK(!close(fd));
 fd=open("/mnt/usb/test-drive/write-area/source.bin",O_CREAT|O_EXCL|O_RDWR,0600);CHECK(fd>=0);
 for(size_t offset=0;offset<sizeof data;){ssize_t n=write(fd,data+offset,sizeof data-offset);CHECK(n>0);offset+=(size_t)n;}CHECK(!fsync(fd));
 errno=0;CHECK(unlink("/mnt/usb/test-drive/write-area/source.bin")==-1 && errno==EBUSY);CHECK(!close(fd));
 fd=open(final,O_CREAT|O_EXCL|O_WRONLY,0600);CHECK(fd>=0);CHECK(write(fd,"old",3)==3);CHECK(!close(fd));
 errno=0;CHECK(syscall(SYS_renameat2,AT_FDCWD,"/mnt/usb/test-drive/write-area/source.bin",AT_FDCWD,final,1)==-1 && errno==EEXIST);
 CHECK(!rename("/mnt/usb/test-drive/write-area/source.bin",final));
 errno=0;CHECK(rename(final,"/mnt/usb/second-drive/moved.bin")==-1 && errno==EXDEV);
 errno=0;CHECK(rename(final,"/mnt/usb/test-drive/write-area/hidden.exe")==-1 && errno==EACCES);
 errno=0;CHECK(open("/mnt/usb/test-drive/write-area/hidden.exe",O_CREAT|O_WRONLY,0600)==-1 && errno==EACCES);
 errno=0;CHECK(open("/mnt/usb/root.txt",O_CREAT|O_WRONLY,0600)==-1 && errno==EROFS);
 fd=open("/mnt/usb/test-drive/write-area/delete.txt",O_CREAT|O_EXCL|O_WRONLY,0600);CHECK(fd>=0);CHECK(!close(fd));CHECK(!unlink("/mnt/usb/test-drive/write-area/delete.txt"));
 fd=open("/mnt/usb/test-drive/write-area/delete.txt",O_CREAT|O_EXCL|O_WRONLY,0600);CHECK(fd>=0);CHECK(write(fd,"new",3)==3);CHECK(!close(fd));CHECK(!unlink("/mnt/usb/test-drive/write-area/delete.txt"));
 errno=0;CHECK(rmdir("/mnt/usb/test-drive/subdir")==-1 && errno==ENOTEMPTY);
 CHECK(!mkdir("/mnt/usb/test-drive/write-area/empty",0755));errno=0;CHECK(rmdir("/mnt/usb/test-drive/write-area/empty")==-1 && errno==EOPNOTSUPP);
 fd=open("/mnt/usb/test-drive/write-area/append.txt",O_CREAT|O_EXCL|O_WRONLY,0600);CHECK(fd>=0);CHECK(!close(fd));
 pthread_t threads[2];CHECK(!pthread_create(&threads[0],0,append,(void*)0));CHECK(!pthread_create(&threads[1],0,append,(void*)1));
 for(int i=0;i<2;++i){void *result=(void*)1;CHECK(!pthread_join(threads[i],&result));CHECK(!result);}
 fd=open("/mnt/usb/test-drive/write-area/append.txt",O_RDONLY);CHECK(fd>=0);CHECK(read(fd,bytes,sizeof bytes)==1024);CHECK(!close(fd));int counts[2]={0,0};
 for(int i=0;i<32;++i){char c=bytes[i*32];CHECK(c=='A' || c=='B');++counts[c-'A'];for(int j=0;j<31;++j)CHECK(bytes[i*32+j]==c);CHECK(bytes[i*32+31]=='\n');}CHECK(counts[0]==16 && counts[1]==16);
 sync();fd=open("/mnt/usb",O_RDONLY|O_DIRECTORY);CHECK(fd>=0);CHECK(!fsync(fd));CHECK(!close(fd));
 puts("usb-write: create/write/writev/pwrite/truncate/append/rename/unlink/mkdir/fsync and guards OK");return 0;
}
