/* /proc: files whose content is generated on each read. */

#include "procfs.h"
#include "vfs.h"
#include "timer.h"
#include "proc_api.h"
#include "string.h"

extern int snprintf(char *buf, size_t sz, const char *fmt, ...);

static int copy_out(const char *src, uint32_t len, char *buf, uint32_t max_len)
{
    uint32_t n = len < max_len ? len : max_len;
    for (uint32_t i = 0; i < n; i++)
        buf[i] = src[i];
    return (int)n;
}

static int version_read(struct inode *inode, char *buf, uint32_t max_len)
{
    (void)inode;
    static const char v[] = "Abyss 1.0 (Solace kernel)\n";
    return copy_out(v, sizeof(v) - 1, buf, max_len);
}

static int uptime_read(struct inode *inode, char *buf, uint32_t max_len)
{
    (void)inode;
    uint32_t ticks = timer_get_ticks(); /* 100 Hz */
    char tmp[32];
    snprintf(tmp, sizeof(tmp), "%u.%02u\n", ticks / 100, ticks % 100);
    return copy_out(tmp, strlen(tmp), buf, max_len);
}

/* One line per live task: pid state slot ticks exit. Zombies are included so
 * a slot that has not been reclaimed yet stays visible. Output longer than the
 * caller's buffer is truncated rather than overflowing it. */
static int tasks_read(struct inode *inode, char *buf, uint32_t max_len)
{
    (void)inode;
    proc_info_t procs[PROC_LIST_MAX];
    uint32_t count = proc_list(procs, PROC_LIST_MAX);
    uint32_t used = 0;
    char line[96];

    for (uint32_t i = 0; i < count && used < max_len; i++)
    {
        int n = snprintf(line, sizeof(line), "%u %u %u %u %d\n",
                         procs[i].pid, (unsigned)procs[i].state, procs[i].slot,
                         procs[i].ticks, procs[i].exit_status);
        if (n <= 0)
            break;
        uint32_t take = (uint32_t)n < max_len - used ? (uint32_t)n : max_len - used;
        for (uint32_t j = 0; j < take; j++)
            buf[used + j] = line[j];
        used += take;
    }
    return (int)used;
}

static struct inode_ops version_ops = {version_read, NULL};
static struct inode_ops uptime_ops = {uptime_read, NULL};
static struct inode_ops tasks_ops = {tasks_read, NULL};

void procfs_init(void)
{
    struct dentry *dir = vfs_mount("/proc", "procfs");
    if (!dir)
        return;

    struct dentry *f = vfs_create(dir, "version");
    if (f)
        f->inode->ops = &version_ops;

    f = vfs_create(dir, "uptime");
    if (f)
        f->inode->ops = &uptime_ops;

    f = vfs_create(dir, "tasks");
    if (f)
        f->inode->ops = &tasks_ops;
}
