global _start
extern main
extern sys_exit

_start:
    xor rbp, rbp
    call main
    call sys_exit
