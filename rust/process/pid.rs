use core::sync::atomic::{AtomicU32, Ordering};

/// Typed process ID. A raw integer cannot be passed where a PID is expected.
#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
pub struct Pid(pub u32);

/// PIDs are never 0 (idle). The counter only advances; reuse is handled by
/// the allocator skipping PIDs that are still present in the process table.
static NEXT_PID: AtomicU32 = AtomicU32::new(1);

/// PIDs 1..=PID_LIMIT are handed out in order, then the search restarts at 1
/// so a long-lived system does not walk past the range `ps` can print.
const PID_LIMIT: u32 = 1 << 16;

pub fn alloc_pid() -> Pid {
    loop {
        let mut candidate = NEXT_PID.fetch_add(1, Ordering::SeqCst);
        if candidate == 0 || candidate > PID_LIMIT {
            // Roll over. Other threads cannot race this because the kernel is
            // single-core today; revisit together with SMP.
            NEXT_PID.store(1, Ordering::SeqCst);
            candidate = 1;
        }
        if !pid_in_use(candidate) {
            return Pid(candidate);
        }
    }
}

fn pid_in_use(pid: u32) -> bool {
    unsafe {
        let table = core::ptr::addr_of!(super::process::PROCESS_TABLE);
        (*table).iter().any(|p| p.as_ref().map_or(false, |p| p.pid.0 == pid))
    }
}
