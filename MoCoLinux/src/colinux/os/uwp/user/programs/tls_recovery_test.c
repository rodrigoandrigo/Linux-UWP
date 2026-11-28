/* SPDX-License-Identifier: GPL-2.0-or-later */
extern long linux_call(long,long,long,long,long,long);
static long call(long n,long a,long b,long c) { return linux_call(n,a,b,c,0,0); }
static void out(const char* s) { long n=0; while(s[n]) ++n; call(1,1,(long)s,n); }
#define CHECK(x) do { if(!(x)) { out("TLS recovery TEST FAIL: " #x "\n"); return 90; } } while(0)
static unsigned long area[32];
int terminal_main(long argc,char** argv,char** env) {
    (void)argc; (void)argv; (void)env;
    unsigned long* base=area+8; base[0]=(unsigned long)base; base[1]=0x123456789abcdef0UL; base[-1]=0x1020304050607080UL;
    CHECK(call(158,0x1002,(long)base,0)==0);
    for(int i=0;i<1000;++i) {
        unsigned long value;
        __asm__ volatile("xor %%eax,%%eax; .byte 0xf3,0x48,0x0f,0xae,0xd0; movq %%fs:8,%0"
            : "=r"(value) : : "rax","cc","memory");
        CHECK(value==base[1]);
    }
    unsigned long negative;
    __asm__ volatile("xor %%eax,%%eax; .byte 0xf3,0x48,0x0f,0xae,0xd0; movq %%fs:-8,%0"
        : "=r"(negative) : : "rax","cc","memory");
    CHECK(negative==base[-1]);
    const unsigned long stored=0x8877665544332211UL;
    __asm__ volatile("xor %%eax,%%eax; .byte 0xf3,0x48,0x0f,0xae,0xd0; movq %0,%%fs:8"
        : : "r"(stored) : "rax","cc","memory");
    CHECK(base[1]==stored);
    CHECK(call(158,0x1002,0,0)==0);
    out("TLS recovery: 1002 lost FS loads/stores, signed offsets and data integrity OK\n");
    return 0;
}
