use super::context::CpuContext;
use super::pid::{alloc_pid, Pid};

pub const MAX_PROCS: usize = 64;
pub const STACK_SIZE: usize = 16384;

/// Written at the bottom of every kernel stack and checked on each switch.
const STACK_GUARD: u32 = 0x5A5A_5A5A;
const TIMER_HZ: u32 = 100;

#[repr(u8)]
#[derive(Clone, Copy, PartialEq)]
pub enum ProcessState {
    Ready,
    Running,
    Sleeping,
    Zombie,
}

pub struct Process {
    pub pid: Pid,
    pub state: ProcessState,
    pub context: CpuContext,
    pub kernel_stack: usize,
    pub user_stack: usize,
    pub entry_point: usize,
    pub cr3: usize,
    /// Timer tick at which a sleeping task becomes ready.
    pub wakeup_tick: u32,
    /// Switches this task has been running through.
    pub cpu_ticks: u32,
    /// Value passed to `proc_exit`, meaningful once the task is a zombie.
    pub exit_status: i32,
}

/// Snapshot passed to the C shell for the `ps` command.
#[repr(C)]
pub struct ProcInfo {
    pub pid: u32,
    pub state: u8,
    pub slot: u32,
    pub esp: u32,
    pub entry: u32,
    pub cr3: u32,
    pub ticks: u32,
    pub exit_status: i32,
}

fn snapshot(slot: usize, p: &Process) -> ProcInfo {
    ProcInfo {
        pid: p.pid.0,
        state: p.state as u8,
        slot: slot as u32,
        esp: p.context.esp,
        entry: p.entry_point as u32,
        cr3: p.cr3 as u32,
        ticks: p.cpu_ticks,
        exit_status: p.exit_status,
    }
}

/// Fill `out` with one record per occupied slot. Returns the number written.
#[no_mangle]
pub extern "C" fn proc_list(out: *mut ProcInfo, max: u32) -> u32 {
    let mut count = 0u32;
    unsafe {
        let table = core::ptr::addr_of!(PROCESS_TABLE);
        for slot in 0..MAX_PROCS {
            if count >= max {
                break;
            }
            if let Some(p) = (*table)[slot].as_ref() {
                *out.add(count as usize) = snapshot(slot, p);
                count += 1;
            }
        }
    }
    count
}

/// Look up a task by PID and fill `out`. Returns 1 if found, 0 otherwise.
/// Zombie slots still match until the scheduler reclaims them.
#[no_mangle]
pub extern "C" fn proc_find(pid: u32, out: *mut ProcInfo) -> u32 {
    unsafe {
        let table = core::ptr::addr_of!(PROCESS_TABLE);
        for slot in 0..MAX_PROCS {
            if let Some(p) = (*table)[slot].as_ref() {
                if p.pid.0 == pid {
                    *out = snapshot(slot, p);
                    return 1;
                }
            }
        }
    }
    0
}

/// PID of the currently running task.
#[no_mangle]
pub extern "C" fn proc_current_pid() -> u32 {
    unsafe { PROCESS_TABLE[CURRENT].as_ref().map_or(0, |p| p.pid.0) }
}

/// State of the currently running task, or 0xFF when no task is loaded yet.
/// Used by `panic` to print context.
#[no_mangle]
pub extern "C" fn proc_current_state() -> u32 {
    unsafe {
        PROCESS_TABLE[CURRENT]
            .as_ref()
            .map_or(0xFF, |p| p.state as u32)
    }
}

extern "C" {
    pub(crate) fn timer_get_ticks() -> u32;
    pub(crate) fn kpanic_str(msg: *const u8) -> !;
    pub(crate) fn tss_set_stack(esp0: u32);
}

#[inline]
pub(crate) fn read_cr3() -> usize {
    let cr3: usize;
    unsafe {
        core::arch::asm!("mov {}, cr3", out(reg) cr3, options(nomem, nostack));
    }
    cr3
}

#[inline]
pub(crate) unsafe fn write_cr3(cr3: usize) {
    core::arch::asm!("mov cr3, {}", in(reg) cr3, options(nostack));
}

/// Fail hard with a message. `msg` must be NUL terminated.
pub(crate) fn kpanic(msg: &[u8]) -> ! {
    unsafe { kpanic_str(msg.as_ptr()) }
}

/// Interrupts off for the lifetime of the guard, then back to how they were.
pub(crate) struct IrqGuard {
    was_enabled: bool,
}

impl IrqGuard {
    pub(crate) fn new() -> Self {
        let flags: u32;
        unsafe {
            core::arch::asm!("pushfd", "pop {}", out(reg) flags, options(nomem));
            core::arch::asm!("cli", options(nomem, nostack));
        }
        IrqGuard {
            was_enabled: flags & 0x200 != 0,
        }
    }
}

impl Drop for IrqGuard {
    fn drop(&mut self) {
        if self.was_enabled {
            unsafe { core::arch::asm!("sti", options(nomem, nostack)) };
        }
    }
}

/// Called by the `proc_exit` assembly stub. Mark the current task a zombie so
/// the scheduler reclaims its slot once another task is running.
#[no_mangle]
pub extern "C" fn proc_mark_exit(status: i32) {
    let _g = IrqGuard::new();
    unsafe {
        if let Some(p) = PROCESS_TABLE[CURRENT].as_mut() {
            p.exit_status = status;
            p.state = ProcessState::Zombie;
        }
    }
}

/// Called by the `proc_sleep` assembly stub with a duration in timer ticks.
#[no_mangle]
pub extern "C" fn proc_mark_sleep(ticks: u32) {
    let now = unsafe { timer_get_ticks() };
    proc_sleep_until_tick(now.saturating_add(ticks));
}

/// Called by the `proc_sleep_until` assembly stub with an absolute tick.
#[no_mangle]
pub extern "C" fn proc_mark_sleep_until(deadline: u32) {
    proc_sleep_until_tick(deadline);
}

fn proc_sleep_until_tick(deadline: u32) {
    let _g = IrqGuard::new();
    unsafe {
        if let Some(p) = PROCESS_TABLE[CURRENT].as_mut() {
            p.wakeup_tick = deadline;
            p.state = ProcessState::Sleeping;
        }
    }
}

pub(crate) static mut PROCESS_TABLE: [Option<Process>; MAX_PROCS] = [const { None }; MAX_PROCS];
pub(crate) static mut CURRENT: usize = 0;
pub(crate) static mut SCHED_ACTIVE: bool = false;

static mut STACKS: [u8; MAX_PROCS * STACK_SIZE] = [0; MAX_PROCS * STACK_SIZE];

fn stack_top(slot: usize) -> usize {
    unsafe { core::ptr::addr_of!(STACKS).cast::<u8>().add((slot + 1) * STACK_SIZE) as usize }
}

pub(crate) fn stack_bottom(slot: usize) -> usize {
    unsafe { core::ptr::addr_of!(STACKS).cast::<u8>().add(slot * STACK_SIZE) as usize }
}

pub(crate) fn stack_intact(slot: usize) -> bool {
    unsafe { core::ptr::read_volatile(stack_bottom(slot) as *const u32) == STACK_GUARD }
}

/// Build the frame `popad; iretd` expects for a task that has never run.
/// Memory from low to high: pushad frame (edi..eax), then eip, cs, eflags.
fn make_frame(top: usize, entry: usize) -> usize {
    unsafe {
        let mut p = (top as *mut u32).sub(11);
        *p = 0;                 // edi
        p = p.add(1); *p = 0;   // esi
        p = p.add(1); *p = 0;   // ebp
        p = p.add(1); *p = top as u32; // esp
        p = p.add(1); *p = 0;   // ebx
        p = p.add(1); *p = 0;   // edx
        p = p.add(1); *p = 0;   // ecx
        p = p.add(1); *p = 0;   // eax
        p = p.add(1); *p = entry as u32; // eip
        p = p.add(1); *p = 0x08; // kernel code segment
        p = p.add(1); *p = 0x202; // eflags, IF set
        (top as *mut u32).sub(11) as usize
    }
}

/// Build the frame `popad; iretd` expects for a Ring 3 task that has never run.
/// Memory from low to high: pushad frame (edi..eax), eip, cs, eflags, user_esp, ss.
fn make_user_frame(top: usize, entry: usize, user_sp: usize) -> usize {
    unsafe {
        let mut p = (top as *mut u32).sub(13);
        *p = 0;                 // edi
        p = p.add(1); *p = 0;   // esi
        p = p.add(1); *p = 0;   // ebp
        p = p.add(1); *p = top as u32; // esp
        p = p.add(1); *p = 0;   // ebx
        p = p.add(1); *p = 0;   // edx
        p = p.add(1); *p = 0;   // ecx
        p = p.add(1); *p = 0;   // eax
        p = p.add(1); *p = entry as u32; // eip
        p = p.add(1); *p = 0x1B; // user code segment (RPL 3)
        p = p.add(1); *p = 0x202; // eflags, IF set, IOPL 0
        p = p.add(1); *p = user_sp as u32; // user stack pointer
        p = p.add(1); *p = 0x23; // user data/stack segment (RPL 3)
        (top as *mut u32).sub(13) as usize
    }
}

/// Clear a recycled stack before handing it to a new task, so no bytes of the
/// previous task survive into the next one.
fn reset_stack(slot: usize) {
    unsafe {
        core::ptr::write_bytes(stack_bottom(slot) as *mut u8, 0, STACK_SIZE);
        core::ptr::write_volatile(stack_bottom(slot) as *mut u32, STACK_GUARD);
    }
}

fn create_with_pid(
    entry: usize,
    pid: Pid,
    user_stack: usize,
    cr3: usize,
) -> Option<(usize, Pid)> {
    let slot = unsafe {
        let table = core::ptr::addr_of!(PROCESS_TABLE);
        (*table).iter().position(|p| p.is_none())?
    };
    reset_stack(slot);
    let top = stack_top(slot);
    let sp = if user_stack != 0 {
        make_user_frame(top, entry, user_stack)
    } else {
        make_frame(top, entry)
    };
    let effective_cr3 = if cr3 != 0 { cr3 } else { read_cr3() };

    unsafe {
        PROCESS_TABLE[slot] = Some(Process {
            pid,
            state: ProcessState::Ready,
            context: CpuContext {
                esp: sp as u32,
                eip: entry as u32,
                eflags: 0x202,
                ..Default::default()
            },
            kernel_stack: top,
            user_stack,
            entry_point: entry,
            cr3: effective_cr3,
            wakeup_tick: 0,
            cpu_ticks: 0,
            exit_status: 0,
        });
    }
    Some((slot, pid))
}

fn create(entry: usize, user_stack: usize, cr3: usize) -> Option<(usize, Pid)> {
    create_with_pid(entry, alloc_pid(), user_stack, cr3)
}

fn idle() -> ! {
    loop {
        unsafe { core::arch::asm!("hlt"); }
    }
}

/// Create PID 0 (idle) and PID 1 (shell). Returns the stack pointer the
/// assembly entry loads to start the shell.
#[no_mangle]
pub extern "C" fn proc_init_shell(shell_entry: usize) -> usize {
    let _g = IrqGuard::new();
    unsafe {
        let table = core::ptr::addr_of_mut!(PROCESS_TABLE);
        for slot in 0..MAX_PROCS {
            (*table)[slot] = None;
        }
        CURRENT = 0;
        SCHED_ACTIVE = false;
    }

    let _ = create_with_pid(idle as *const () as usize, Pid(0), 0, 0);
    let (shell_slot, _) = match create(shell_entry, 0, 0) {
        Some(v) => v,
        None => kpanic(b"proc_init_shell: no free slot\0"),
    };

    unsafe {
        CURRENT = shell_slot;
        let p = PROCESS_TABLE[shell_slot].as_mut().unwrap();
        p.state = ProcessState::Running;
        tss_set_stack(p.kernel_stack as u32);
        let sp = p.context.esp as usize;
        SCHED_ACTIVE = true;
        sp
    }
}

#[no_mangle]
pub extern "C" fn proc_spawn(entry: usize) -> u32 {
    let _g = IrqGuard::new();
    match create(entry, 0, 0) {
        Some((_, pid)) => pid.0,
        None => 0,
    }
}

#[no_mangle]
pub extern "C" fn proc_spawn_user(entry: usize, user_stack: usize, cr3: usize) -> u32 {
    if user_stack == 0 {
        return 0;
    }
    let _g = IrqGuard::new();
    match create(entry, user_stack, cr3) {
        Some((_, pid)) => pid.0,
        None => 0,
    }
}

/// Milliseconds to timer ticks, rounded up. Kept here so the asm stub and any
/// future caller share one definition.
#[no_mangle]
pub extern "C" fn proc_ms_to_ticks(ms: u32) -> u32 {
    let tick_ms = 1000 / TIMER_HZ;
    (ms.saturating_add(tick_ms - 1)) / tick_ms
}
