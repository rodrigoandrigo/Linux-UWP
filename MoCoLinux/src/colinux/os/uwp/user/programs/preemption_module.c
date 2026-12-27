/* SPDX-License-Identifier: GPL-2.0-or-later */
int preempt_spin(unsigned *arrived){
 __atomic_fetch_add(arrived,1,__ATOMIC_SEQ_CST);
 while(__atomic_load_n(arrived,__ATOMIC_SEQ_CST)!=3)__asm__ __volatile__("pause":::"memory");
 return 77;
}
