/* SPDX-License-Identifier: GPL-2.0-or-later */
extern long linux_call(long,long,long,long,long,long);
int terminal_main(long argc,char** argv,char** envp) {
    (void)argc; (void)argv; (void)envp;
    const char message[]="external ELF: requested exit 23\n";
    linux_call(1,1,(long)message,sizeof(message)-1,0,0);
    return 23;
}
