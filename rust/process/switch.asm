[BITS 32]

; Start the first task. Argument on the stack is the prepared kernel stack
; pointer returned by proc_init_shell. That stack already holds a pushad frame
; and an iretd frame, so this never returns.
global sched_start
sched_start:
    mov eax, [esp + 4]
    mov esp, eax
    popad
    iretd

; Exit or sleep the current task. The Rust helper marks the PCB; then we save
; this stack through sched_switch, load the next task's stack, and leave via
; the prepared popad/iretd frame. Neither stub returns.
extern sched_switch
extern proc_mark_exit
extern proc_mark_sleep

global proc_exit
proc_exit:
    call proc_mark_exit
    jmp proc_dispatch

; C signature: void proc_sleep(uint32_t ticks)
global proc_sleep
proc_sleep:
    push dword [esp + 4]
    call proc_mark_sleep
    add esp, 4

proc_dispatch:
    mov eax, esp
    push eax
    call sched_switch
    mov esp, eax
    popad
    iretd
