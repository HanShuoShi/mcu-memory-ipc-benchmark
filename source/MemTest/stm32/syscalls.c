/* newlib 最小系统调用：printf 走 USART1，malloc 走静态堆 */
#include <_ansi.h>
#include <sys/stat.h>
#include <errno.h>
#include "bsp.h"

extern char _end;
static char* s_brk = 0;
static char s_heap[1 * 1024] __attribute__((aligned(8)));

void* _sbrk(int incr)
{
    char* prev;
    if (s_brk == 0) s_brk = s_heap;
    prev = s_brk;
    if (prev + incr > s_heap + sizeof(s_heap)) {
        return (void*)-1;   /* 不设 errno：-ffreestanding 下 newlib 的 errno 宏不可用 */
    }
    s_brk += incr;
    return prev;
}

int _write(int fd, char* ptr, int len)
{
    (void)fd;
    for (int i = 0; i < len; i++) bsp_uart_putc(ptr[i]);
    return len;
}

int _read(int fd, char* ptr, int len) { (void)fd; (void)ptr; (void)len; return 0; }
int _close(int fd) { (void)fd; return -1; }
int _fstat(int fd, struct stat* st) { (void)fd; st->st_mode = S_IFCHR; return 0; }
int _isatty(int fd) { (void)fd; return 1; }
int _lseek(int fd, int ptr, int dir) { (void)fd; (void)ptr; (void)dir; return 0; }
void _exit(int code) { (void)code; for (;;) { } }
int _getpid(void) { return 1; }
int _kill(int pid, int sig) { (void)pid; (void)sig; return -1; }
