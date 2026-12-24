/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MOCO_SESSION_CHECKPOINT_H
#define MOCO_SESSION_CHECKPOINT_H
#include <stdio.h>
#include <string.h>
#include <limits.h>
struct editor_checkpoint {char path[600];unsigned long long generation;unsigned length,cursor,dirty;};
static inline int checkpoint_path_valid(const char *path,const char *home) {
    size_t n=strlen(home);
    size_t length=strlen(path);
    return n && length>n+1 && length>=3 && !strncmp(path,home,n) && path[n]=='/' && !strchr(path,'\r') && !strchr(path,'\n') && !strstr(path,"/../") && !strstr(path,"/./") && strcmp(path+length-3,"/..") && strcmp(path+length-2,"/.");
}
static inline int checkpoint_number(const char **text,unsigned long long maximum,char delimiter,unsigned long long *out) {
    const char *p=*text;unsigned long long value=0;if(*p<'0' || *p>'9')return -1;
    do {unsigned digit=(unsigned)(*p++-'0');if(value>maximum/10 || (value==maximum/10 && digit>maximum%10))return -1;value=value*10+digit;}while(*p>='0' && *p<='9');
    if(*p!=delimiter)return -1;*text=p+1;*out=value;return 0;
}
static inline int editor_checkpoint_parse(const char *text,const char *home,struct editor_checkpoint *out) {
    struct editor_checkpoint value;unsigned long long length,cursor,dirty;const char *p=text;
    const char *magic="MOCO_EDITOR_V1\n";size_t n=strlen(magic);if(strncmp(p,magic,n))return -1;p+=n;
    const char *end=strchr(p,'\n');if(!end || end==p || (size_t)(end-p)>=sizeof value.path)return -1;
    memcpy(value.path,p,(size_t)(end-p));value.path[end-p]=0;p=end+1;
    if(checkpoint_number(&p,ULLONG_MAX,' ',&value.generation) || checkpoint_number(&p,16384,' ',&length) || checkpoint_number(&p,16384,' ',&cursor) || checkpoint_number(&p,1,'\n',&dirty) || *p || !value.generation || cursor>length || !checkpoint_path_valid(value.path,home))return -1;
    value.length=(unsigned)length;value.cursor=(unsigned)cursor;value.dirty=(unsigned)dirty;
    *out=value;return 0;
}
static inline int session_checkpoint_parse(const char *text,unsigned *mask) {
    const char *magic="MOCO_SESSION_V1\n";size_t n=strlen(magic);if(strncmp(text,magic,n))return -1;
    const char *p=text+n;unsigned long long value;
    if(checkpoint_number(&p,7,'\n',&value) || *p)return -1;
    *mask=(unsigned)value;return 0;
}
#endif
