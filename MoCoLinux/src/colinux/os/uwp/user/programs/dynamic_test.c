/* SPDX-License-Identifier: GPL-2.0-or-later */
typedef unsigned long size_t;
extern long linux_call(long,long,long,long,long,long);
static size_t length(const char *s) { size_t n=0; while(s[n]) ++n; return n; }
static void print(const char *s) { linux_call(1,1,(long)s,(long)length(s),0,0); }
#define CHECK(x) do { if(!(x)) { print("dynamic: FAIL " #x "\n"); return 91; } } while(0)
#if defined(LEAF)
int leaf_state;
extern int app_value;
__attribute__((constructor)) static void init(void) { leaf_state=13; }
__attribute__((destructor)) static void fini(void) { print("dynamic: leaf fini OK\n"); }
int leaf_value(void) { return app_value+leaf_state; }
#elif defined(MIDDLE)
extern int leaf_state,leaf_value(void);
int module_state;
int *const relro_pointer=&module_state;
static int local=9;
int *relative_pointer=&local;
extern int optional_missing __attribute__((weak));
__attribute__((constructor)) static void init(void) { module_state=leaf_state==13?27:-1; }
__attribute__((destructor)) static void fini(void) { print("dynamic: middle fini OK\n"); }
int module_value(void) { return leaf_value()+module_state+*relative_pointer+(&optional_missing?optional_missing:0); }
void module_print(void) { print("dynamic: DSO syscall profile OK\n"); }
#else
extern int module_state,module_value(void);
extern int *const relro_pointer;
extern void module_print(void);
extern void _start(void);
int app_value=17;
static unsigned char bss[8192];
static int initialized;
__attribute__((constructor)) static void init(void) { initialized=module_state==27; }
__attribute__((destructor)) static void fini(void) { print("dynamic: app fini OK\n"); }
int dynamic_main(int argc,char **argv,char **env) {
    CHECK(argc==2 && argv[1][0]=='M' && env[0] && env[0][0]=='D');
    CHECK(initialized && module_state==27 && module_value()==66 && !bss[0] && !bss[8191]);
    size_t *aux=(size_t *)env; while(*aux) ++aux; ++aux; size_t entry=0,phdr=0,phnum=0;
    while(aux[0]) { if(aux[0]==9) entry=aux[1]; if(aux[0]==3) phdr=aux[1]; if(aux[0]==5) phnum=aux[1]; aux+=2; }
    CHECK(entry==(size_t)_start && phdr && phnum);
    module_print();
    long pid=linux_call(57,0,0,0,0,0); CHECK(pid>=0);
    if(!pid) { module_state=99; CHECK(module_value()==138); linux_call(60,23,0,0,0,0); return 91; }
    int status=0; CHECK(linux_call(61,pid,(long)&status,0,0,0)==pid && status==(23<<8) && module_state==27);
    pid=linux_call(57,0,0,0,0,0); CHECK(pid>=0);
    if(!pid) { *(volatile size_t *)&relro_pointer=0; linux_call(60,91,0,0,0,0); }
    CHECK(linux_call(61,pid,(long)&status,0,0,0)==pid && status==11);
    print("dynamic: GNU_RELRO CPU write protection OK\n");
    print("dynamic: PIE, needed graph, interposition, weak, relocations, BSS, constructors, auxv and fork banks OK\n");
    return 0;
}
#endif
