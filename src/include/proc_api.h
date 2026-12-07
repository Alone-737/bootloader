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
    uint32_t cr3;
    uint32_t ticks;
    int32_t exit_status;
} proc_info_t;

#define PROC_STATE_READY 0
#define PROC_STATE_RUNNING 1
#define PROC_STATE_SLEEPING 2
#define PROC_STATE_ZOMBIE 3
#define PROC_STATE_NONE 255

/* Must match MAX_PROCS in rust/process/process.rs. */
#define PROC_LIST_MAX 64

uint32_t proc_list(proc_info_t *out, uint32_t max);
uint32_t proc_find(uint32_t pid, proc_info_t *out);
uint32_t proc_current_pid(void);
uint32_t proc_current_state(void);
uint32_t proc_spawn(uint32_t entry);
uint32_t proc_spawn_user(uint32_t entry, uint32_t user_stack, uint32_t cr3);
void proc_exit(int status);
void proc_sleep(uint32_t ticks);
void proc_sleep_until(uint32_t deadline_tick);
void proc_yield(void);
uint32_t proc_ms_to_ticks(uint32_t ms);
uint32_t sched_switch_count(void);
void sched_start(uint32_t sp);

#endif
