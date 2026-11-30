/* Called from Rust when the scheduler detects corrupted state. Rust has no way
 * to format strings, so it hands over a plain NUL-terminated message. */
#include "errors.h"
#include "proc_api.h"

void kpanic_str(const char *msg)
{
    int slot_state = (int)proc_current_state();

    if (slot_state != PROC_STATE_NONE)
    {
        panic("%s (pid=%u state=%u)", msg, proc_current_pid(), (unsigned)slot_state);
    }
    panic("%s", msg);
}
