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

; Exit or sleep the current task. The Rust helper marks the PCB, then we save
; this stack through sched_switch and leave through a popad/iretd frame.
; These are called from ordinary C code, so the frame is built here rather
; than being supplied by an interrupt gate.
extern sched_switch
extern proc_mark_exit
extern proc_mark_sleep
extern proc_mark_sleep_until

; C signature: void proc_exit(int status)
global proc_exit
proc_exit:
    push dword [esp + 4]
    call proc_mark_exit
    add esp, 4
    jmp proc_dispatch

; C signature: void proc_sleep(uint32_t ticks)
global proc_sleep
proc_sleep:
    push dword [esp + 4]
    call proc_mark_sleep
    add esp, 4
    jmp proc_dispatch

; C signature: void proc_sleep_until(uint32_t deadline_tick)
global proc_sleep_until
proc_sleep_until:
    push dword [esp + 4]
    call proc_mark_sleep_until
    add esp, 4

; Build the frame the task resumes through: eflags, cs, eip (the C return
; address) then the pushad block. A zombie's frame is never used because the
; scheduler only picks Ready tasks, but building it costs four instructions
; and keeps one exit path for all three calls.
proc_dispatch:
    mov eax, [esp]          ; C return address
    push dword 0x202        ; eflags, IF set
    push dword 0x08         ; kernel code segment
    push eax
    pushad
    mov eax, esp
    push eax
    call sched_switch
    mov esp, eax
    popad
    iretd
