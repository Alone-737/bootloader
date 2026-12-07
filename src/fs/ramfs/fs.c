#include "fs.h"
#include "vfs.h"
#include "kheap.h"
#include "vga.h"
#include "string.h"

static struct dentry *fs_resolve_parent(const char *path, const char **leaf)
{
    const char *slash = strrchr(path, '/');
    if (!slash)
    {
        *leaf = path;
        return vfs_get_cwd();
    }

    char parent_path[FS_NAME * 4];
    int plen = (int)(slash - path);
    if (plen == 0)
    {
        *leaf = slash + 1;
        return vfs_get_root();
    }
    if (plen >= (int)sizeof(parent_path))
        return NULL;

    for (int i = 0; i < plen; i++)
        parent_path[i] = path[i];
    parent_path[plen] = '\0';

    *leaf = slash + 1;
    return vfs_lookup_path(NULL, parent_path);
}

int fs_create(const char *name)
{
    if (!name || strlen(name) == 0)
        return VFS_EINVAL;

    const char *leaf;
    struct dentry *parent = fs_resolve_parent(name, &leaf);
    if (!parent)
        return VFS_ENOENT;
    if (parent->inode->type != INODE_DIR)
        return VFS_ENOTDIR;
    if (strlen(leaf) == 0)
        return VFS_EINVAL;
    if (strlen(leaf) >= FS_NAME)
        return VFS_ENAMETOOLONG;
    if (vfs_lookup(parent, leaf))
        return VFS_EEXIST;

    struct dentry *dent = vfs_create(parent, leaf);
    return dent ? VFS_OK : VFS_ENOMEM;
}

int fs_mkdir(const char *name)
{
    if (!name || strlen(name) == 0)
        return VFS_EINVAL;

    const char *leaf;
    struct dentry *parent = fs_resolve_parent(name, &leaf);
    if (!parent)
        return VFS_ENOENT;
    if (parent->inode->type != INODE_DIR)
        return VFS_ENOTDIR;
    if (strlen(leaf) == 0)
        return VFS_EINVAL;
    if (strlen(leaf) >= FS_NAME)
        return VFS_ENAMETOOLONG;
    if (vfs_lookup(parent, leaf))
        return VFS_EEXIST;

    struct dentry *dent = vfs_mkdir(parent, leaf);
    return dent ? VFS_OK : VFS_ENOMEM;
}

int fs_delete(const char *name)
{
    if (!name || strlen(name) == 0)
        return VFS_EINVAL;
    struct dentry *dent = vfs_lookup_path(NULL, name);
    if (!dent)
        return VFS_ENOENT;
    return vfs_delete(dent);
}

int fs_rename(const char *oldname, const char *newname)
{
    if (!oldname || !newname)
        return VFS_EINVAL;
    if (strlen(newname) == 0)
        return VFS_EINVAL;
    if (strlen(newname) >= FS_NAME)
        return VFS_ENAMETOOLONG;
    if (strcmp(oldname, newname) == 0)
        return VFS_OK;

    struct dentry *dent = vfs_lookup_path(NULL, oldname);
    if (!dent)
        return VFS_ENOENT;

    const char *new_leaf;
    struct dentry *new_parent = fs_resolve_parent(newname, &new_leaf);
    if (!new_parent)
        return VFS_ENOENT;
    if (new_parent->inode->type != INODE_DIR)
        return VFS_ENOTDIR;
    if (strlen(new_leaf) == 0)
        return VFS_EINVAL;
    if (strlen(new_leaf) >= FS_NAME)
        return VFS_ENAMETOOLONG;
    if (vfs_lookup(new_parent, new_leaf))
        return VFS_EEXIST;

    if (new_parent != dent->parent)
    {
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
        dent->next = new_parent->children;
        new_parent->children = dent;
        dent->parent = new_parent;
    }

    strcpy(dent->name, new_leaf);
    strcpy(dent->inode->name, new_leaf);
    return VFS_OK;
}

int fs_copy(const char *src, const char *dst)
{
    struct dentry *src_dent = vfs_lookup_path(NULL, src);
    if (!src_dent)
        return VFS_ENOENT;
    if (src_dent->inode->type != INODE_FILE)
        return VFS_EISDIR;

    int rc = fs_create(dst);
    if (rc < 0)
        return rc;

    if (src_dent->inode->ops)
    {
        char *tmp = (char *)kmalloc(FS_SIZE);
        if (!tmp)
            return VFS_ENOMEM;
        int n = vfs_read(src_dent->inode, tmp, FS_SIZE);
        if (n < 0)
        {
            kfree(tmp);
            return n;
        }
        rc = fs_write(dst, tmp, n);
        kfree(tmp);
        return rc < 0 ? rc : VFS_OK;
    }

    rc = fs_write(dst, src_dent->inode->data, (int)src_dent->inode->size);
    return rc < 0 ? rc : VFS_OK;
}

int fs_write(const char *name, const char *data, int len)
{
    if (len < 0)
        return VFS_EINVAL;
    struct dentry *dent = vfs_lookup_path(NULL, name);
    if (!dent)
        return VFS_ENOENT;
    if (dent->inode->type != INODE_FILE)
        return VFS_EISDIR;
    return vfs_write(dent->inode, data, (uint32_t)len);
}

int fs_append(const char *name, const char *data, int len)
{
    if (len < 0)
        return VFS_EINVAL;
    struct dentry *dent = vfs_lookup_path(NULL, name);
    if (!dent)
        return VFS_ENOENT;
    if (dent->inode->type != INODE_FILE)
        return VFS_EISDIR;
    return vfs_append(dent->inode, data, (uint32_t)len);
}

int fs_read_at(const char *name, uint32_t offset, char *buf, int max_len)
{
    if (max_len < 0)
        return VFS_EINVAL;
    struct dentry *dent = vfs_lookup_path(NULL, name);
    if (!dent)
        return VFS_ENOENT;
    if (dent->inode->type != INODE_FILE)
        return VFS_EISDIR;
    return vfs_read_at(dent->inode, offset, buf, (uint32_t)max_len);
}

int fs_read(const char *name, char *buf, int max_len)
{
    return fs_read_at(name, 0, buf, max_len);
}

int fs_get_size(const char *name)
{
    struct dentry *dent = vfs_lookup_path(NULL, name);
    if (!dent)
        return VFS_ENOENT;
    return (int)dent->inode->size;
}

int fs_exists(const char *name)
{
    struct dentry *root = NULL; /* cwd-relative */
    return vfs_lookup_path(root, name) != NULL;
}

void fs_list(void)
{
    vfs_list(vfs_get_cwd());
}
