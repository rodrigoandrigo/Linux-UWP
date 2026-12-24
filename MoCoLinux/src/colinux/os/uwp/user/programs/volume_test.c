/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <sys/stat.h>
#include <sys/vfs.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/wait.h>
#include <dirent.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){printf("volume FAIL line=%d %s errno=%d\n",__LINE__,#x,errno);fflush(stdout);_Exit(90);}}while(0)
static const char *name="/mnt/data/Long directory with spaces/ação õ café.txt";
static const size_t blob_size=256*1024+37;
static unsigned char byte_at(size_t n){return (unsigned char)(n*73+19);}
static unsigned char pattern(size_t n){return n>=128 && n<132?(unsigned char)"MMAP"[n-128]:byte_at(n);}
static void read_exact(int fd,void *data,size_t size){size_t at=0;while(at<size){ssize_t n=read(fd,(char*)data+at,size-at);CHECK(n>0);at+=(size_t)n;}}
static void write_exact(int fd,const void *data,size_t size){size_t at=0;while(at<size){ssize_t n=write(fd,(const char*)data+at,size-at);CHECK(n>0);at+=(size_t)n;}}
static void check_blob(void){int fd=open(name,O_RDONLY);CHECK(fd>=0);unsigned char data[4096];for(size_t at=0;at<blob_size;){size_t n=blob_size-at;if(n>sizeof data)n=sizeof data;read_exact(fd,data,n);for(size_t i=0;i<n;i++)CHECK(data[i]==pattern(at+i));at+=n;}CHECK(read(fd,data,1)==0);CHECK(!close(fd));}
static void filesystem(const char *kind){struct statfs root,home,fdstat;struct stat a,b;CHECK(!statfs("/mnt/data",&root));CHECK(root.f_type==(!strcmp(kind,"ntfs3")?0x7366746e:0x4d44));CHECK(root.f_bsize>=512 && root.f_blocks>0 && root.f_bavail>0);CHECK(!statfs("/home",&home) && home.f_type==0x4d5a);CHECK(!stat("/home",&a) && !stat("/mnt/data",&b) && a.st_dev!=b.st_dev);int fd=open("/mnt/data",O_RDONLY|O_DIRECTORY);CHECK(fd>=0 && !fstatfs(fd,&fdstat) && fdstat.f_type==root.f_type);CHECK(!close(fd));puts("volume actual LKL filesystem and separate Minix home OK");}
static void copy(const char *source,const char *target){int in=open(source,O_RDONLY),out=open(target,O_WRONLY|O_CREAT|O_TRUNC,0755);CHECK(in>=0 && out>=0);char bytes[8192];ssize_t n;while((n=read(in,bytes,sizeof bytes))>0)write_exact(out,bytes,(size_t)n);CHECK(n==0 && !fsync(out));CHECK(!close(in) && !close(out));}
static void initial(const char *self){CHECK(!mkdir("/mnt/data/Long directory with spaces",0755));int fd=open(name,O_RDWR|O_CREAT|O_EXCL,0644);CHECK(fd>=0);unsigned char data[4096];for(size_t at=0;at<blob_size;){size_t n=blob_size-at;if(n>sizeof data)n=sizeof data;for(size_t i=0;i<n;i++)data[i]=(unsigned char)((at+i)*73+19);write_exact(fd,data,n);at+=n;}CHECK(!fsync(fd));void *map=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);CHECK(map!=MAP_FAILED);memcpy((char*)map+128,"MMAP",4);CHECK(!msync(map,4096,MS_SYNC) && !munmap(map,4096));CHECK(!fsync(fd) && !close(fd));
 CHECK(!mkdir("/mnt/data/moved",0755));fd=open("/mnt/data/source.txt",O_WRONLY|O_CREAT|O_EXCL,0644);CHECK(fd>=0);write_exact(fd,"rename contents",15);CHECK(!fsync(fd) && !close(fd));CHECK(!rename("/mnt/data/source.txt","/mnt/data/moved/renamed.txt"));CHECK(access("/mnt/data/source.txt",F_OK)==-1 && errno==ENOENT);
 fd=open("/mnt/data/sparse.bin",O_RDWR|O_CREAT|O_TRUNC,0644);CHECK(fd>=0 && !ftruncate(fd,524289));CHECK(lseek(fd,262144,SEEK_SET)==262144);unsigned char zeros[4096];read_exact(fd,zeros,sizeof zeros);for(size_t i=0;i<sizeof zeros;i++)CHECK(!zeros[i]);CHECK(!fsync(fd) && !close(fd));
 CHECK(unlink("/mnt/data/missing.txt")==-1 && errno==ENOENT);fd=open("/mnt/data/invalid:name",O_WRONLY|O_CREAT,0644);CHECK(fd==-1);check_blob();
 copy(self,"/mnt/data/volume-program");char profile[4096];CHECK(snprintf(profile,sizeof profile,"%s.moco",self)>0);copy(profile,"/mnt/data/volume-program.moco");sync();puts("volume write/rename/truncate/Unicode/shared mmap and sync OK");execl("/mnt/data/volume-program","volume-program","after-exec",(char*)0);CHECK(0);}
static void verify(void){check_blob();struct statfs fs;CHECK(!statfs("/mnt/data",&fs));if(fs.f_type==0x7366746e){int cap=open("/mnt/data/Long directory with spaces/AÇÃO Õ CAFÉ.TXT",O_RDONLY);CHECK(cap>=0 && !close(cap));}int fd=open("/mnt/data/Long directory with spaces/ação õ café.TXT",O_RDONLY);CHECK(fd>=0 && !close(fd));DIR *directory=opendir("/mnt/data/Long directory with spaces");CHECK(directory);int found=0;struct dirent *entry;while((entry=readdir(directory)))if(!strcmp(entry->d_name,"ação õ café.txt"))found=1;CHECK(found && !closedir(directory));fd=open("/mnt/data/moved/renamed.txt",O_RDONLY);char bytes[15];CHECK(fd>=0);read_exact(fd,bytes,sizeof bytes);CHECK(!memcmp(bytes,"rename contents",15) && !close(fd));struct stat info;CHECK(!stat("/mnt/data/sparse.bin",&info) && info.st_size==524289);puts("volume persisted bytes/Unicode/casefold/readdir/rename/size OK");}
static void ro(const char *kind){verify();CHECK(open("/mnt/data/new.txt",O_WRONLY|O_CREAT,0644)==-1 && errno==EROFS);CHECK(unlink(name)==-1 && errno==EROFS);CHECK(rename(name,"/mnt/data/no.txt")==-1 && errno==EROFS);CHECK(mount(0,"/mnt/data",0,MS_REMOUNT|MS_NOSUID|MS_NODEV,!strcmp(kind,"ntfs3")?"iocharset=utf8,windows_names,nocase":"utf8=1,shortname=mixed,errors=remount-ro")==-1 && (errno==EACCES || errno==EROFS));int fd=open("/home/ro-home-proof.txt",O_WRONLY|O_CREAT|O_TRUNC,0644);CHECK(fd>=0);write_exact(fd,"home remains writable",21);CHECK(!fsync(fd) && !close(fd));puts("volume read-only disk cannot remount writable; home writable OK");}
static void remount(const char *kind){const char *opts=!strcmp(kind,"ntfs3")?"iocharset=utf8,windows_names,nocase":"utf8=1,shortname=mixed,errors=remount-ro";CHECK(!mount(0,"/mnt/data",0,MS_REMOUNT|MS_RDONLY|MS_NODEV|MS_NOSUID,opts));CHECK(open("/mnt/data/no.txt",O_WRONLY|O_CREAT,0644)==-1 && errno==EROFS);CHECK(!mount(0,"/mnt/data",0,MS_REMOUNT|MS_NODEV|MS_NOSUID,opts));int fd=open("/mnt/data/remount.txt",O_WRONLY|O_CREAT|O_TRUNC,0644);CHECK(fd>=0);write_exact(fd,"remount persists",16);CHECK(!syncfs(fd) && !close(fd));puts("volume Linux remount ro/rw and syncfs OK");}
static void shortnames(void){int fd=open("/mnt/data/SHORT.TXT",O_RDWR|O_CREAT|O_EXCL,0644);CHECK(fd>=0);write_exact(fd,"legacy83",8);CHECK(!fsync(fd) && !close(fd));fd=open("/mnt/data/short.txt",O_RDONLY);CHECK(fd>=0);char bytes[8];read_exact(fd,bytes,sizeof bytes);CHECK(!memcmp(bytes,"legacy83",8) && !close(fd));CHECK(!unlink("/mnt/data/SHORT.TXT"));puts("volume explicit MSDOS 8.3 read/write/casefold OK");}
int main(int argc,char **argv){setvbuf(stdout,0,_IONBF,0);CHECK(argc>=2);if(!strcmp(argv[1],"after-exec")){check_blob();puts("volume trusted ELF/profile execution from FAT/NTFS3 OK");return 0;}CHECK(argc==3);filesystem(argv[2]);if(!strcmp(argv[1],"initial"))initial(argv[0]);else if(!strcmp(argv[1],"verify"))verify();else if(!strcmp(argv[1],"readonly"))ro(argv[2]);else if(!strcmp(argv[1],"remount"))remount(argv[2]);else if(!strcmp(argv[1],"shortnames"))shortnames();else CHECK(0);return 0;}
