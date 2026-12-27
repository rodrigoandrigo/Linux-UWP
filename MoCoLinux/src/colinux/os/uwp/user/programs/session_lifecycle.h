/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <unistd.h>
#include <stdio.h>
#include <stdint.h>
#define MOCO_LIFECYCLE_CALL 0x4d4f4302
static __thread volatile unsigned long lifecycle_cookie;
static long lifecycle_saved_generation;
static inline void lifecycle_register(unsigned role) {
    lifecycle_cookie=0x4d390000UL+role;
    if(!syscall(MOCO_LIFECYCLE_CALL,0,role,0,0)) printf("lifecycle: registered role=%u pid=%d\n",role,getpid());fflush(stdout);
}
static inline long lifecycle_checkpoint(unsigned role) {return syscall(MOCO_LIFECYCLE_CALL,1,role,0,0);}
static inline void lifecycle_ack(unsigned role,long generation,int error) {
    lifecycle_cookie=0x4d390000UL+role+(unsigned long)generation;lifecycle_saved_generation=generation;
    printf("lifecycle: role=%u checkpoint=%ld pid=%d status=%d\n",role,generation,getpid(),error);
    fflush(stdout);
    syscall(MOCO_LIFECYCLE_CALL,2,role,generation,(long)error);
}
static inline long lifecycle_resumed(unsigned role) {
    static long seen;long generation=syscall(MOCO_LIFECYCLE_CALL,3,role,0,0);
    if(generation>seen) {
        if(lifecycle_saved_generation==generation && lifecycle_cookie!=0x4d390000UL+role+(unsigned long)generation) {puts("lifecycle: TLS FAIL");_exit(98);}
        seen=generation;printf("lifecycle: role=%u resumed=%ld pid=%d tls=%d\n",role,generation,getpid(),lifecycle_saved_generation==generation);fflush(stdout);return generation;
    }return 0;
}
