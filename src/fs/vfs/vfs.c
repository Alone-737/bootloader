#include "vfs.h"
#include "kheap.h"
#include "vga.h"
#include "string.h"

static struct dentry root_dentry;
static struct inode root_inode;
static uint32_t next_inode_id = 1;

/* Current working directory: relative paths in vfs_lookup_path start here. */
static struct dentry *cwd_dentry;

void vfs_init(void)
{
    root_dentry.name[0] = '/';
    root_dentry.name[1] = '\0';
    root_dentry.parent = NULL;
    root_dentry.children = NULL;
    root_dentry.next = NULL;

    root_inode.id = next_inode_id++;
    root_inode.name[0] = '/';
    root_inode.name[1] = '\0';
    root_inode.type = INODE_DIR;
    root_inode.size = 0;
    root_inode.data = NULL;
    root_inode.refcount = 1;
    root_inode.ops = NULL;

    root_dentry.inode = &root_inode;

    cwd_dentry = &root_dentry;
}

struct dentry *vfs_get_cwd(void)
{
    return cwd_dentry;
}

void vfs_set_cwd(struct dentry *d)
{
    if (d && d->inode->type == INODE_DIR)
        cwd_dentry = d;
}

struct dentry *vfs_get_root(void)
{
    return &root_dentry;
}

struct dentry *vfs_lookup(struct dentry *parent, const char *name)
{
    if (!parent || !name)
        return NULL;

    struct dentry *child = parent->children;
    while (child)
    {
        if (strcmp(child->name, name) == 0)
            return child;
        child = child->next;
    }
    return NULL;
}

struct dentry *vfs_lookup_path(struct dentry *start, const char *path)
{
    if (!path || path[0] == '\0')
        return NULL;

    struct dentry *cur = start ? start : cwd_dentry;

    if (path[0] == '/')
    {
        cur = &root_dentry;
        path++;
    }

    char component[VFS_NAME];
    while (*path)
    {
        if (*path == '/')
        {
            path++;
            continue;
        }

        int ci = 0;
        while (*path && *path != '/' && ci < (int)VFS_NAME - 1)
            component[ci++] = *path++;
        component[ci] = '\0';

        if (ci == 0)
            continue;

        if (component[0] == '.' && component[1] == '.' && component[2] == '\0')
        {
            cur = cur->parent ? cur->parent : &root_dentry;
            continue;
        }
        if (component[0] == '.' && component[1] == '\0')
            continue;

        cur = vfs_lookup(cur, component);
        if (!cur)
            return NULL;
    }

    return cur;
}

static struct dentry *dentry_alloc(void)
{
    return (struct dentry *)kmalloc(sizeof(struct dentry));
}

static struct inode *inode_alloc(void)
{
    return (struct inode *)kmalloc(sizeof(struct inode));
}

static void dentry_link(struct dentry *parent, struct dentry *child)
{
    child->parent = parent;
    child->next = parent->children;
    parent->children = child;
}

struct dentry *vfs_mkdir(struct dentry *parent, const char *name)
{
    if (!parent || !name)
        return NULL;
    if (strlen(name) == 0 || strlen(name) >= VFS_NAME)
        return NULL;
    if (vfs_lookup(parent, name))
        return NULL;

    struct dentry *dent = dentry_alloc();
    if (!dent)
        return NULL;

    struct inode *inode = inode_alloc();
    if (!inode)
    {
        kfree(dent);
        return NULL;
    }

    strcpy(dent->name, name);
    dent->children = NULL;
    dent->inode = inode;

    inode->id = next_inode_id++;
    strcpy(inode->name, name);
    inode->type = INODE_DIR;
    inode->size = 0;
    inode->data = NULL;
    inode->refcount = 1;
    inode->ops = NULL;

    dentry_link(parent, dent);
    return dent;
}

struct dentry *vfs_create(struct dentry *parent, const char *name)
{
    if (!parent || !name)
        return NULL;
    if (strlen(name) == 0 || strlen(name) >= VFS_NAME)
        return NULL;
    if (vfs_lookup(parent, name))
        return NULL;

    struct dentry *dent = dentry_alloc();
    if (!dent)
        return NULL;

    struct inode *inode = inode_alloc();
    if (!inode)
    {
        kfree(dent);
        return NULL;
    }

    strcpy(dent->name, name);
    dent->children = NULL;
    dent->inode = inode;

    inode->id = next_inode_id++;
    strcpy(inode->name, name);
    inode->type = INODE_FILE;
    inode->size = 0;
    inode->data = NULL;
    inode->refcount = 1;
    inode->ops = NULL;

    dentry_link(parent, dent);
    return dent;
}

int vfs_delete(struct dentry *dent)
{
    if (!dent)
        return VFS_ENOENT;
    if (dent == &root_dentry)
        return VFS_EBUSY;
    if (dent->children)
        return VFS_ENOTEMPTY;
    if (dent->inode && dent->inode->ops)
        return VFS_EROFS;

    struct dentry *prev = NULL;
    struct dentry *curr = dent->parent->children;
    while (curr)
    {
        if (curr == dent)
        {
            if (prev)
                prev->next = curr->next;
            else
                dent->parent->children = curr->next;
            break;
        }
        prev = curr;
        curr = curr->next;
    }

    if (dent->inode->data)
        kfree(dent->inode->data);
    kfree(dent->inode);
    kfree(dent);
    return VFS_OK;
}

int vfs_write(struct inode *inode, const char *data, uint32_t len)
{
    if (!inode)
        return VFS_EINVAL;
    if (inode->type == INODE_DIR)
        return VFS_EISDIR;
    if (inode->type != INODE_FILE)
        return VFS_EINVAL;
    if (inode->ops)
    {
        if (inode->ops->write)
            return inode->ops->write(inode, data, len);
        return VFS_EROFS;
    }
    if (len == 0)
    {
        if (inode->data)
            kfree(inode->data);
        inode->data = NULL;
        inode->size = 0;
        return 0;
    }
    if (!data)
        return VFS_EINVAL;

    char *new_data = (char *)kmalloc(len);
    if (!new_data)
        return VFS_ENOMEM;

    for (uint32_t i = 0; i < len; i++)
        new_data[i] = data[i];

    if (inode->data)
        kfree(inode->data);

    inode->data = new_data;
    inode->size = len;
    return (int)len;
}

int vfs_read_at(struct inode *inode, uint32_t offset, char *buf, uint32_t max_len)
{
    if (!inode)
        return VFS_EINVAL;
    if (inode->type == INODE_DIR)
        return VFS_EISDIR;
    if (inode->type != INODE_FILE)
        return VFS_EINVAL;
    if (max_len == 0)
        return 0;
    if (!buf)
        return VFS_EINVAL;

    if (inode->ops && inode->ops->read)
    {
        if (offset == 0)
            return inode->ops->read(inode, buf, max_len);

        if (offset > 65536 || max_len > 65536 - offset)
            return 0;

        uint32_t total = offset + max_len;
        char *tmp = (char *)kmalloc(total);
        if (!tmp)
            return VFS_ENOMEM;

        int n = inode->ops->read(inode, tmp, total);
        if (n < 0)
        {
            kfree(tmp);
            return n;
        }
        if ((uint32_t)n <= offset)
        {
            kfree(tmp);
            return 0;
        }
        uint32_t avail = (uint32_t)n - offset;
        uint32_t to_copy = avail < max_len ? avail : max_len;
        for (uint32_t i = 0; i < to_copy; i++)
            buf[i] = tmp[offset + i];
        kfree(tmp);
        return (int)to_copy;
    }

    if (offset >= inode->size || inode->size == 0)
        return 0;
    if (!inode->data)
        return VFS_EIO;

    uint32_t avail = inode->size - offset;
    uint32_t to_copy = avail < max_len ? avail : max_len;
    for (uint32_t i = 0; i < to_copy; i++)
        buf[i] = inode->data[offset + i];
    return (int)to_copy;
}

int vfs_read(struct inode *inode, char *buf, uint32_t max_len)
{
    return vfs_read_at(inode, 0, buf, max_len);
}

int vfs_append(struct inode *inode, const char *data, uint32_t len)
{
    if (!inode)
        return VFS_EINVAL;
    if (inode->type == INODE_DIR)
        return VFS_EISDIR;
    if (inode->type != INODE_FILE)
        return VFS_EINVAL;
    if (inode->ops)
    {
        if (inode->ops->write)
            return inode->ops->write(inode, data, len);
        return VFS_EROFS;
    }
    if (len == 0)
        return 0;
    if (!data)
        return VFS_EINVAL;

    char *new_data = (char *)kmalloc(inode->size + len);
    if (!new_data)
        return VFS_ENOMEM;

    for (uint32_t i = 0; i < inode->size; i++)
        new_data[i] = inode->data[i];
    for (uint32_t i = 0; i < len; i++)
        new_data[inode->size + i] = data[i];

    if (inode->data)
        kfree(inode->data);

    inode->data = new_data;
    inode->size += len;
    return (int)len;
}

const char *vfs_strerror(int err)
{
    switch (err)
    {
    case VFS_OK:           return "Success";
    case VFS_ENOENT:       return "No such file or directory";
    case VFS_EIO:          return "I/O error";
    case VFS_EACCES:       return "Permission denied";
    case VFS_EFAULT:       return "Bad address";
    case VFS_EBUSY:        return "Device or resource busy";
    case VFS_EEXIST:       return "File exists";
    case VFS_ENOTDIR:      return "Not a directory";
    case VFS_EISDIR:       return "Is a directory";
    case VFS_EINVAL:       return "Invalid argument";
    case VFS_ENOSPC:       return "No space left on device";
    case VFS_EROFS:        return "Read-only file system";
    case VFS_ENAMETOOLONG: return "File name too long";
    case VFS_ENOTEMPTY:    return "Directory not empty";
    case VFS_ENOMEM:       return "Out of memory";
    default:               return "Unknown error";
    }
}

int vfs_list(struct dentry *dir)
{
    if (!dir)
        return -1;

    int found = 0;
    struct dentry *child = dir->children;
    while (child)
    {
        if (child->inode->type == INODE_DIR)
            vga_printf("  %s/\n", child->name);
        else
            vga_printf("  %s  (%d bytes)\n", child->name, child->inode->size);
        found = 1;
        child = child->next;
    }
    if (!found)
        vga_puts("  (empty)\n");
    return found;
}

/*
 * Mount table: records which path was claimed by which filesystem
 * type for the `mount` command. The dentry tree itself stays single,
 * so a mount point is a directory like any other.
 */

#define VFS_MOUNTS 8

static struct
{
    const char *path;
    const char *fstype;
} mounts[VFS_MOUNTS];
static int mount_count;

struct dentry *vfs_mount(const char *path, const char *fstype)
{
    if (!path || !fstype || path[0] != '/' || mount_count == VFS_MOUNTS)
        return NULL;
    if (vfs_lookup_path(NULL, path))
        return NULL;

    struct dentry *dent = vfs_mkdir(&root_dentry, path + 1);
    if (!dent)
        return NULL;

    mounts[mount_count].path = path;
    mounts[mount_count].fstype = fstype;
    mount_count++;
    return dent;
}

void vfs_list_mounts(void)
{
    for (int i = 0; i < mount_count; i++)
        vga_printf("%s on %s type %s\n", mounts[i].fstype, mounts[i].path,
                   mounts[i].fstype);
}
