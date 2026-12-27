#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <pthread.h>
#define CHECK(x) do { if(!(x)){printf("FAIL usb line=%d errno=%d\n",__LINE__,errno);return 1;} } while(0)
static void *thread_read(void *argument) {
    size_t offset=(size_t)argument;unsigned char bytes[513];int fd=open("/mnt/usb/test-drive/pattern.bin",O_RDONLY);
    if(fd<0)return (void*)1;
    for(int i=0;i<8;++i){if(pread(fd,bytes,sizeof bytes,(off_t)offset)!=(ssize_t)sizeof bytes){close(fd);return (void*)2;}
        for(size_t j=0;j<sizeof bytes;++j)if(bytes[j]!=(unsigned char)((offset+j)*17+3)){close(fd);return (void*)3;}
        offset+=4093;}
    return (void*)(size_t)(close(fd)!=0);
}
int main(void) {
    const char *root="/mnt/usb/test-drive";
    DIR *dir=opendir("/mnt/usb");CHECK(dir);int found=0;struct dirent *entry;
    while((entry=readdir(dir)))if(!strcmp(entry->d_name,"test-drive"))found=1;
    CHECK(!closedir(dir));CHECK(found);
    struct statfs fs;CHECK(!statfs(root,&fs));CHECK(fs.f_type==0x65735546);
    int fd=open("/mnt/usb/test-drive/pattern.bin",O_RDONLY);CHECK(fd>=0);
    unsigned char buffer[8192];size_t total=0;ssize_t count;
    while((count=read(fd,buffer,sizeof buffer))>0){for(ssize_t i=0;i<count;++i)CHECK(buffer[i]==(unsigned char)((total+(size_t)i)*17+3));total+=(size_t)count;}
    CHECK(count==0);CHECK(total==262181);CHECK(pread(fd,buffer,41,262140)==41);
    CHECK(lseek(fd,0,SEEK_SET)==0);struct iovec vectors[2]={{buffer,17},{buffer+17,31}};CHECK(readv(fd,vectors,2)==48);
    for(size_t i=0;i<48;++i)CHECK(buffer[i]==(unsigned char)(i*17+3));
    CHECK(lseek(fd,123,SEEK_SET)==123);int copy=dup(fd);CHECK(copy>=0);CHECK(read(copy,buffer,13)==13);CHECK(lseek(fd,0,SEEK_CUR)==136);CHECK(!close(copy));CHECK(!close(fd));
    fd=open("/mnt/usb/test-drive/subdir/a\303\247\303\243o.txt",O_RDONLY);CHECK(fd>=0);CHECK(read(fd,buffer,sizeof buffer)==13);CHECK(!memcmp(buffer,"a\303\247\303\243o \303\265 \303\243\n",13));CHECK(!close(fd));
    errno=0;CHECK(open("/mnt/usb/test-drive/hidden.exe",O_RDONLY)==-1 && errno==ENOENT);
    errno=0;CHECK(open("/mnt/usb/test-drive/noextension",O_RDONLY)==-1 && errno==ENOENT);
    errno=0;CHECK(open("/mnt/usb/test-drive/pattern.bin",O_WRONLY)==-1 && errno==EROFS);
    errno=0;CHECK(open("/mnt/usb/test-drive/new.txt",O_CREAT|O_WRONLY,0600)==-1 && errno==EROFS);
    errno=0;CHECK(unlink("/mnt/usb/test-drive/pattern.bin")==-1 && errno==EROFS);
    errno=0;CHECK(rename("/mnt/usb/test-drive/pattern.bin","/mnt/usb/test-drive/new.bin")==-1 && errno==EROFS);
    pthread_t threads[2];CHECK(!pthread_create(&threads[0],NULL,thread_read,(void*)11));CHECK(!pthread_create(&threads[1],NULL,thread_read,(void*)321));
    for(int i=0;i<2;++i){void *result=(void*)1;CHECK(!pthread_join(threads[i],&result));CHECK(!result);}
    pid_t child=fork();CHECK(child>=0);if(!child)_exit(thread_read((void*)791)!=NULL);int status=0;CHECK(waitpid(child,&status,0)==child);CHECK(WIFEXITED(status) && WEXITSTATUS(status)==0);
    puts("usb: brokered FUSE directory, UTF-8, offset, readv, dup, pthread, fork, filtering and read-only checks OK");return 0;
}
