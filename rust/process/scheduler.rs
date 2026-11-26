use super::process::{
    timer_get_ticks, ProcessState, CURRENT, MAX_PROCS, PROCESS_TABLE, SCHED_ACTIVE,
};

/// Called from timer_handler_asm after `pushad`. Saves the old stack pointer
/// into the current process, picks the next ready process, and returns its
/// saved stack pointer. The caller loads it, then `popad; iretd`.
#[no_mangle]
pub extern "C" fn sched_switch(old_esp: usize) -> usize {
    unsafe {
        if !SCHED_ACTIVE {
            return old_esp;
        }

        let now = timer_get_ticks();
        let old = CURRENT;

        if let Some(p) = PROCESS_TABLE[old].as_mut() {
            p.context.esp = old_esp as u32;
            if p.state == ProcessState::Running {
                p.state = ProcessState::Ready;
            }
        }

        // Wake sleepers whose deadline passed. A woken task is ready, so it
        // can be picked by the scan below on this same tick.
        let table = core::ptr::addr_of_mut!(PROCESS_TABLE);
        for slot in 0..MAX_PROCS {
            if let Some(p) = (*table)[slot].as_mut() {
                if p.state == ProcessState::Sleeping && now >= p.wakeup_tick {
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

        CURRENT = next;

        // The old task is no longer current, so a zombie's stack is safe to
        // reclaim now.
        if let Some(p) = &PROCESS_TABLE[old] {
            if p.state == ProcessState::Zombie {
                PROCESS_TABLE[old] = None;
            }
        }

        if let Some(p) = PROCESS_TABLE[next].as_mut() {
            p.state = ProcessState::Running;
            return p.context.esp as usize;
        }
        old_esp
    }
}
