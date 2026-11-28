/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
static __thread unsigned tls_value = 73;
static volatile sig_atomic_t handled;
static void handler(int signal) { if(signal == SIGUSR1 && !sched_yield() && tls_value == 73) ++handled; }
__attribute__((noinline)) static int nested(unsigned depth) {
    volatile uint64_t words[96];
    for(unsigned i=0;i<96;++i) words[i] = ((uint64_t)depth<<32) | i;
    if(depth && nested(depth-1)) return 1;
    for(unsigned n=0;n<24;++n) {
        if(sched_yield() || tls_value != 73) return 2;
        for(unsigned i=0;i<96;++i) if(words[i] != (((uint64_t)depth<<32) | i)) return 3;
    }
    return 0;
}
int main(void) {
    const uint64_t vector[2] = {0x123456789abcdef0ULL, 0xfedcba9876543210ULL};
    uint64_t restored[2];
    __asm__ volatile("movdqu %1,%%xmm0; mov $24,%%eax; call moco_libc_syscall_gate; movdqu %%xmm0,%0"
        : "=m"(restored) : "m"(vector) : "rax","rcx","r11","xmm0","memory");
    if(restored[0]!=vector[0] || restored[1]!=vector[1]) return 5;
    unsigned char* heap = malloc(32768);
    if(!heap) return 1;
    for(unsigned i=0;i<32768;++i) heap[i] = (unsigned char)(i*17);
    if(nested(5)) { puts("yield TEST FAIL: stack or TLS"); return 2; }
    for(unsigned i=0;i<32768;++i) if(heap[i] != (unsigned char)(i*17)) return 3;
    if(signal(SIGUSR1,handler)==SIG_ERR || raise(SIGUSR1) || handled!=1) return 4;
    free(heap);
    puts("yield: native CPU continuation, nested stack, heap, TLS and signal handler OK");
    return 0;
}
