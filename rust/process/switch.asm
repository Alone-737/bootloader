[BITS 32]

%macro RESTORE_SEGMENTS_AND_IRET 0
    mov ax, 0x10
    test dword [esp + 36], 3
    jz %%ring0
    mov ax, 0x23
%%ring0:
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    popad
    iretd
%endmacro

; Start the first task. Argument on the stack is the prepared kernel stack
; pointer returned by proc_init_shell. That stack already holds a pushad frame
; and an iretd frame, so this never returns.
global sched_start
sched_start:
    mov eax, [esp + 4]
    mov esp, eax
    RESTORE_SEGMENTS_AND_IRET

; Exit, sleep, or yield the current task. The Rust helper marks the PCB, then we
; save this stack through sched_switch and leave through a popad/iretd frame.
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
    jmp proc_dispatch

; C signature: void proc_yield(void)
global proc_yield
proc_yield:
    jmp proc_dispatch

; Build the frame the task resumes through: eflags, cs, eip (the C return
; address) then the pushad block. A zombie's frame is never used because the
; scheduler only picks Ready tasks, but building it costs four instructions
; and keeps one exit path for all four calls.
proc_dispatch:
    pop eax                 ; C return address
    push dword 0x202        ; eflags, IF set
    push dword 0x08         ; kernel code segment
    push eax
    pushad
    mov eax, esp
    push eax
    call sched_switch
    mov esp, eax
    RESTORE_SEGMENTS_AND_IRET
