use super::process::{
    kpanic, read_cr3, stack_intact, tss_set_stack, write_cr3, ProcessState, CURRENT, MAX_PROCS,
    PROCESS_TABLE, SCHED_ACTIVE,
};

/// Total context switches since boot, shown by `htop`.
static mut SWITCHES: u32 = 0;

/// Called from timer_handler_asm after `pushad`, or from the `proc_exit` /
/// `proc_sleep` stubs. Every caller runs with interrupts off and leaves
/// through `popad; iretd`, which restores the new task's flags.
#[no_mangle]
pub extern "C" fn sched_switch(old_esp: usize) -> usize {
    unsafe {
        if !SCHED_ACTIVE {
            return old_esp;
        }

        SWITCHES = SWITCHES.wrapping_add(1);

        let now = timer_get_ticks();
        let old = CURRENT;

        if let Some(p) = PROCESS_TABLE[old].as_mut() {
            p.context.esp = old_esp as u32;
            if p.state == ProcessState::Running {
                p.state = ProcessState::Ready;
            }
        }

        // Reclaim a zombie slot now that it is not the running task. The
        // stack is idle from here until a new task takes the slot, and
        // create_with_pid clears it before reuse.
        if let Some(p) = PROCESS_TABLE[old].as_ref() {
            if p.state == ProcessState::Zombie {
                PROCESS_TABLE[old] = None;
            }
        }

        // Wake sleepers whose deadline passed. Wrapping compare keeps a
        // 32-bit tick counter correct when it rolls over.
        let table = core::ptr::addr_of_mut!(PROCESS_TABLE);
        for slot in 0..MAX_PROCS {
            if let Some(p) = (*table)[slot].as_mut() {
                if p.state == ProcessState::Sleeping
                    && now.wrapping_sub(p.wakeup_tick) < 0x8000_0000
                {
                    p.state = ProcessState::Ready;
                }
            }
        }

        let mut next = old;
        let mut i = 1;
        while i <= MAX_PROCS {
            let idx = (CURRENT + i) % MAX_PROCS;
            if let Some(p) = PROCESS_TABLE[idx].as_ref() {
                if p.state == ProcessState::Ready {
                    next = idx;
                    break;
                }
            }
            i += 1;
        }

        if !stack_intact(next) {
            kpanic(b"kernel stack guard overwritten\0");
        }

        CURRENT = next;

        if let Some(p) = PROCESS_TABLE[next].as_mut() {
            p.state = ProcessState::Running;
            p.cpu_ticks = p.cpu_ticks.wrapping_add(1);
            tss_set_stack(p.kernel_stack as u32);
            if p.cr3 != 0 && p.cr3 != read_cr3() {
                write_cr3(p.cr3);
            }
            return p.context.esp as usize;
        }
        old_esp
    }
}

#[no_mangle]
pub extern "C" fn sched_switch_count() -> u32 {
    unsafe { SWITCHES }
}

extern "C" {
    fn timer_get_ticks() -> u32;
}
