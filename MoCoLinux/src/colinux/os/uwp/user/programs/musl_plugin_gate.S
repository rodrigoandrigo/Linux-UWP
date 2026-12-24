/* SPDX-License-Identifier: GPL-2.0-or-later */
.text
.global plugin_pid,moco_plugin_site
.type plugin_pid,@function
plugin_pid:
    mov $39,%eax
moco_plugin_site:
    syscall
    ret
.size plugin_pid,.-plugin_pid
.global plugin_fs_recover
.type plugin_fs_recover,@function
plugin_fs_recover:
    xor %eax,%eax
    .byte 0xf3,0x48,0x0f,0xae,0xd0
    movq %fs:0,%rax
    ret
.size plugin_fs_recover,.-plugin_fs_recover
.section .note.GNU-stack,"",@progbits
