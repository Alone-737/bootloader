#ifndef PROC_API_H
#define PROC_API_H

#include <stdint.h>

/* Mirrors ProcInfo in rust/process/process.rs. Keep the field order. */
typedef struct proc_info {
    uint32_t pid;
    uint8_t state;
    uint32_t slot;
    uint32_t esp;
    uint32_t entry;
} proc_info_t;

#define PROC_STATE_READY 0
#define PROC_STATE_RUNNING 1
#define PROC_STATE_SLEEPING 2
#define PROC_STATE_ZOMBIE 3

uint32_t proc_list(proc_info_t *out, uint32_t max);
uint32_t proc_find(uint32_t pid, proc_info_t *out);
uint32_t proc_current_pid(void);
uint32_t proc_spawn(uint32_t entry);
void proc_exit(void);
void proc_sleep(uint32_t ticks);

#endif
