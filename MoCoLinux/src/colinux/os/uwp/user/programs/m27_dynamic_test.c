/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define CHECK(x) do{if(!(x)){printf("M27 DYNAMIC FAIL line=%d errno=%d: %s\n",__LINE__,errno,#x);exit(86);}}while(0)
extern int needed_access(int);
int plugin_ctor_count;
static void mapped(void* address,const char* name,unsigned long long inode){
 FILE* f=fopen("/proc/self/maps","r");CHECK(f);char line[1024];int found=0;
 while(fgets(line,sizeof line,f)){unsigned long long low,high,offset,ino;char mode[5];if(sscanf(line,"%llx-%llx %4s %llx %*x:%*x %llu",&low,&high,mode,&offset,&ino)!=5)continue;if((unsigned long long)address>=low&&(unsigned long long)address<high){CHECK(mode[0]=='r'&&mode[2]=='x'&&mode[3]=='p');CHECK(strstr(line,name));if(inode){if(ino!=inode)printf("M27 map inode path=%s actual=%llu expected=%llu\n",name,ino,inode);CHECK(ino==inode);}found=1;break;}}
 CHECK(!fclose(f));CHECK(found);
}
int main(void){setvbuf(stdout,0,_IONBF,0);CHECK(needed_access(-1)==31);struct stat st;CHECK(!stat("/home/apps/m27-dynamic/program",&st));mapped((void*)main,"/home/apps/m27-dynamic/program",st.st_ino);mapped((void*)malloc,"/lib/ld-musl-x86_64.so.1",0);mapped((void*)needed_access,"/home/apps/m27-dynamic/libneeded.so",0);
 void* handle=dlopen("/home/apps/m27-dynamic/liblate.so",RTLD_NOW);CHECK(handle&&plugin_ctor_count==1);int (*access)(int)=dlsym(handle,"plugin_access");CHECK(access&&access(-1)==71);CHECK(!stat("/home/apps/m27-dynamic/liblate.so",&st));mapped((void*)access,"/home/apps/m27-dynamic/liblate.so",st.st_ino);
 CHECK(!rename("/home/apps/m27-dynamic/liblate.so","/home/apps/m27-dynamic/renamed.so"));mapped((void*)access,"/home/apps/m27-dynamic/renamed.so",st.st_ino);CHECK(!unlink("/home/apps/m27-dynamic/renamed.so"));mapped((void*)access,"/home/apps/m27-dynamic/renamed.so (deleted)",st.st_ino);CHECK(!dlclose(handle));mapped((void*)access,"/home/apps/m27-dynamic/renamed.so (deleted)",st.st_ino);
 puts("M27 DYNAMIC MAPS PASS");return 0;}
