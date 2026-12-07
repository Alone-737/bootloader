#include "syscall.h"
#include "vga.h"
#include "paging.h"
#include "keyboard.h"
#include "proc_api.h"

extern uint32_t ring3_return_esp;
extern uint32_t ring3_return_ebp;

typedef struct
{
    uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax;
} syscall_regs_t;

static int valid_user_ptr(uint32_t addr, uint32_t len)
{
    return addr >= USER_BASE && addr <= USER_LIMIT && len <= USER_LIMIT - addr;
}

static uint32_t sys_write(syscall_regs_t *r)
{
    uint32_t ptr = r->ebx;
    uint32_t len = r->ecx;

    if ((r->ebx == 1 || r->ebx == 2) && r->ecx >= USER_BASE && r->edx != 0)
    {
        ptr = r->ecx;
        len = r->edx;
    }

    if (len == 0)
        return 0;

    if (!valid_user_ptr(ptr, len))
    {
        vga_puts("[syscall] sys_write: invalid user pointer\n");
        return (uint32_t)-14; /* -EFAULT */
    }

    for (uint32_t i = 0; i < len; i++)
    {
        char c = *((char *)ptr + i);
        vga_putchar(c);
    }
    return len;
}

static uint32_t sys_read(syscall_regs_t *r)
{
    uint32_t ptr = r->ebx;
    uint32_t len = r->ecx;

    /* Support both (buf, len) and Linux-style (fd=0, buf, len). */
    if (r->ebx == 0 && r->edx != 0)
    {
        ptr = r->ecx;
        len = r->edx;
    }
    else if (r->ebx > 0 && r->ebx < USER_BASE && r->ecx >= USER_BASE && r->edx != 0)
    {
        return (uint32_t)-9; /* -EBADF */
    }

    if (len == 0)
        return 0;

    if (!valid_user_ptr(ptr, len))
    {
        vga_puts("[syscall] sys_read: invalid user pointer\n");
        return (uint32_t)-14; /* -EFAULT */
    }

    char *out = (char *)ptr;
    uint32_t count = 0;
    while (count < len)
    {
        char c = keyboard_getchar();
        out[count++] = c;
        if (c == '\n')
            break;
    }
    return count;
}

static uint32_t sys_getpid(syscall_regs_t *r)
{
    (void)r;
    return proc_current_pid();
}

static uint32_t sys_yield(syscall_regs_t *r)
{
    (void)r;
    proc_yield();
    return 0;
}

static uint32_t sys_exit(syscall_regs_t *r)
{
    if (proc_current_pid() > 1)
    {
        proc_exit((int)r->ebx);
    }

    vga_puts("\n[user] exit called, returning to shell\n");

    if (ring3_return_esp && ring3_return_ebp)
    {
        __asm__ volatile(
            "mov %0, %%ebp\n"
            "mov %1, %%esp\n"
            "sti\n"
            "ret\n"
            : : "r"(ring3_return_ebp), "r"(ring3_return_esp)
        );
    }

    vga_puts("[syscall] sys_exit: no return context, halting\n");
    for (;;) __asm__ volatile("cli; hlt");
    return 0;
}

#define SYSCALL_MAX 160

typedef uint32_t (*syscall_fn_t)(syscall_regs_t *);

static syscall_fn_t syscall_table[SYSCALL_MAX] = {0};

void syscall_init(void)
{
    syscall_table[SYS_WRITE]  = sys_write;
    syscall_table[SYS_READ]   = sys_read;
    syscall_table[SYS_GETPID] = sys_getpid;
    syscall_table[SYS_YIELD]  = sys_yield;
    syscall_table[SYS_EXIT]   = sys_exit;
}

void syscall_handler(syscall_regs_t *regs)
{
    if (regs->eax >= SYSCALL_MAX || syscall_table[regs->eax] == 0)
    {
        vga_puts("[syscall] invalid number: ");
        vga_printf("%d\n", regs->eax);
        regs->eax = (uint32_t)-38; /* -ENOSYS */
        return;
    }

    regs->eax = syscall_table[regs->eax](regs);
}