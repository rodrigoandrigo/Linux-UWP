/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MOCO_UTF8_TEXT_H
#define MOCO_UTF8_TEXT_H
#include <stddef.h>
#include <stdint.h>
/* Zero means incomplete; invalid sequences consume one byte as U+FFFD. */
static inline size_t moco_utf8_decode(const unsigned char *s,size_t n,uint32_t *value) {
    if(!n) return 0;
    uint32_t c=s[0],minimum=0;size_t need=1;
    if(c<128) {*value=c;return 1;}
    if(c>=0xc2 && c<=0xdf) {need=2;minimum=0x80;c&=31;}
    else if(c>=0xe0 && c<=0xef) {need=3;minimum=0x800;c&=15;}
    else if(c>=0xf0 && c<=0xf4) {need=4;minimum=0x10000;c&=7;}
    else {*value=0xfffd;return 1;}
    for(size_t i=1;i<need;++i) {
        if(i>=n) return 0;
        if((s[i]&0xc0)!=0x80) {*value=0xfffd;return 1;}
        c=(c<<6)|(s[i]&63);
    }
    if(c<minimum || c>0x10ffff || (c>=0xd800 && c<=0xdfff)) {*value=0xfffd;return 1;}
    *value=c;return need;
}
#endif
