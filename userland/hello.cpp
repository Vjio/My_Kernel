#include "userland.hpp"

extern "C" int main(void *arg);

static unsigned long str_len(const char *s) {
    unsigned long n = 0;
    while (s[n])
        n++;
    return n;
}

static void print(const char *s) {
    sys_write(1, s, str_len(s));
}

// these exist to prove the loader handles all segment kinds
static const char rodata_msg[] = "hello from userland! (.rodata works)\n";
static char data_msg[]         = "(.data works)\n";
static volatile char bss_buf[256];

int main(void *arg) {
    (void)arg;

    print(rodata_msg);
    print(data_msg);

    int bss_clean = 1;
    for (unsigned i = 0; i < sizeof(bss_buf); i++)
        if (bss_buf[i] != 0)
            bss_clean = 0;
    print(bss_clean ? "(.bss is zeroed)\n" : "BSS NOT ZEROED!\n");

    return 0;
}
