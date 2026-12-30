// files-compat.c - Darwin's stat, statfs and extended attribute calls over statx and mountinfo
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define _GNU_SOURCE
#include "include/argon-files.h"
#undef statfs
#undef argon_mount
#undef unmount
#undef stat
#undef lstat
#undef fstat
#undef getxattr
#undef setxattr
#undef removexattr
#include <fcntl.h>
#include <pwd.h>
#include <stdatomic.h>
#include <spawn.h>
#include <sys/wait.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysmacros.h>
#include <unistd.h>

extern char **environ;

// mountinfo writes space, tab, newline and backslash as three octal digits
static void unescape(char *s)
{
    char *w = s;

    while (*s) {
        if (s[0] == '\\' && s[1] >= '0' && s[1] <= '3' && s[2] >= '0' && s[2] <= '7' && s[3] >= '0' && s[3] <= '7') {
            *w++ = (char)((s[1] - '0') << 6 | (s[2] - '0') << 3 | (s[3] - '0'));
            s += 4;
        } else {
            *w++ = *s++;
        }
    }
    *w = 0;
}

static bool listed(const char *type, const char *const *names)
{
    for (; *names; names++)
        if (strcmp(type, *names) == 0)
            return true;
    return false;
}

static uint32_t flags_for(const char *type, const char *on, const char *options)
{
    static const char *const remote[] = { "nfs", "nfs4", "cifs", "smb3", "smbfs", "9p", "afs", "ceph", "fuse.sshfs", "fuse.rclone", "glusterfs", NULL };
    static const char *const journaled[] = { "ext3", "ext4", "xfs", "jfs", "reiserfs", "ntfs3", NULL };
    // what the kernel and services mount for themselves, never a volume to show
    static const char *const internal[] = { "proc", "sysfs", "devtmpfs", "devpts", "tmpfs", "cgroup", "cgroup2", "pstore", "bpf", "efivarfs",
        "securityfs", "debugfs", "tracefs", "configfs", "fusectl", "mqueue", "hugetlbfs", "ramfs", "rpc_pipefs", "binfmt_misc", "nsfs",
        "autofs", "fuse.portal", "fuse.gvfsd-fuse", "overlay", "squashfs", NULL };
    uint32_t flags = 0;

    if (strncmp(options, "ro", 2) == 0 && (options[2] == ',' || options[2] == 0))
        flags |= MNT_RDONLY;
    if (!listed(type, remote))
        flags |= MNT_LOCAL;
    if (listed(type, journaled))
        flags |= MNT_JOURNALED;
    if (strcmp(on, "/") == 0)
        flags |= MNT_ROOTFS;
    // the earlier versions of files are no drive
    else if (listed(type, internal) || strcmp(on, "/run/argonix-history") == 0)
        flags |= MNT_DONTBROWSE;
    return flags;
}

// one line of mountinfo: id parent major:minor root mountpoint options [optional...] - type source superoptions
static bool parse(char *line, unsigned long long *id, struct argon_mount *m)
{
    char *save = NULL, *field[6], *type, *source, *tail = strstr(line, " - ");

    if (tail == NULL)
        return false;
    *tail = 0;
    for (int i = 0; i < 6; i++)
        if ((field[i] = strtok_r(i ? NULL : line, " ", &save)) == NULL)
            return false;
    if ((type = strtok_r(tail + 3, " ", &save)) == NULL || (source = strtok_r(NULL, " \n", &save)) == NULL)
        return false;
    unescape(field[4]);
    unescape(source);
    memset(m, 0, sizeof(*m));
    *id = strtoull(field[0], NULL, 10);
    snprintf(m->f_mntonname, sizeof(m->f_mntonname), "%s", field[4]);
    snprintf(m->f_mntfromname, sizeof(m->f_mntfromname), "%s", source);
    snprintf(m->f_fstypename, sizeof(m->f_fstypename), "%s", type);
    m->f_flags = flags_for(type, field[4], field[5]);
    return true;
}

static void sizes(struct argon_mount *m, const struct statfs *fs)
{
    m->f_bsize = fs->f_bsize;
    m->f_blocks = fs->f_blocks;
    m->f_bfree = fs->f_bfree;
    m->f_bavail = fs->f_bavail;
    m->f_files = fs->f_files;
    m->f_ffree = fs->f_ffree;
    memcpy(&m->f_fsid, &fs->f_fsid, sizeof(m->f_fsid));
}


const char *argon_volumes(void)
{
    static _Atomic(char *) kept;
    char *folder = kept, *none = NULL;
    struct passwd *who;

    if (folder != NULL)
        return folder;
    if ((who = getpwuid(getuid())) == NULL || asprintf(&folder, "/run/media/%s", who->pw_name) < 0)
        return "/run/media/-";
    if (!atomic_compare_exchange_strong(&kept, &none, folder)) {
        free(folder);
        folder = none;
    }
    return folder;
}

char *argon_volume_list(void)
{
    const char *folder = argon_volumes();
    size_t inside = strlen(folder), size = 0, room = 0;
    FILE *table = fopen("/proc/self/mountinfo", "re");
    char *line = NULL, *list = calloc(1, 1);
    unsigned long long id;
    struct argon_mount m;

    while (table != NULL && list != NULL && getline(&line, &room, table) > 0) {
        if (!parse(line, &id, &m) || strncmp(m.f_mntonname, folder, inside) != 0 || m.f_mntonname[inside] != '/' || strchr(m.f_mntonname + inside + 1, '/') != NULL)
            continue;
        size_t length = strlen(m.f_mntonname) + 1;
        char *grown = realloc(list, size + length + 1);
        if (grown == NULL)
            break;
        list = grown;
        memcpy(list + size, m.f_mntonname, length);
        size += length;
        list[size] = 0;
    }
    free(line);
    if (table != NULL)
        fclose(table);
    return list;
}

bool argon_volume_remote(const char *path)
{
    size_t room = 0;
    FILE *table = fopen("/proc/self/mountinfo", "re");
    char *line = NULL;
    unsigned long long id;
    struct argon_mount m;
    bool remote = false;

    while (table != NULL && getline(&line, &room, table) > 0)
        if (parse(line, &id, &m) && strcmp(m.f_mntonname, path) == 0)
            remote = !(m.f_flags & MNT_LOCAL);
    free(line);
    if (table != NULL)
        fclose(table);
    return remote;
}

bool argon_volume_internal(const char *path)
{
    size_t room = 0;
    FILE *table = fopen("/proc/self/mountinfo", "re");
    char *line = NULL, device[64] = "", *real, *part;
    unsigned long long id;
    unsigned major, minor;
    struct argon_mount m;
    bool internal = false;

    while (table != NULL && getline(&line, &room, table) > 0) {
        bool numbers = sscanf(line, "%*u %*u %u:%u", &major, &minor) == 2;
        if (parse(line, &id, &m) && strcmp(m.f_mntonname, path) == 0 && strncmp(m.f_mntfromname, "/dev/", 5) == 0) {
            struct stat st;
            // btrfs has a number of its own there, its device has the drive's
            if (stat(m.f_mntfromname, &st) == 0 && S_ISBLK(st.st_mode))
                major = major(st.st_rdev), minor = minor(st.st_rdev), numbers = true;
            if (numbers)
                snprintf(device, sizeof(device), "/sys/dev/block/%u:%u", major, minor);
        }
    }
    free(line);
    if (table != NULL)
        fclose(table);
    if (*device == 0 || (real = realpath(device, NULL)) == NULL)
        return false;
    internal = strstr(real, "/usb") == NULL && strstr(real, "/mmc_host/") == NULL && strstr(real, "/firewire") == NULL;
    // the drive's own folder, or the one above a partition's, says whether its medium comes out
    for (int up = 0; internal && up < 2; up++) {
        char file[4200], c = '0';
        FILE *f;

        snprintf(file, sizeof(file), "%s/removable", real);
        if ((f = fopen(file, "re")) != NULL) {
            c = fgetc(f);
            fclose(f);
            internal = c != '1';
            break;
        }
        if ((part = strrchr(real, '/')) == NULL)
            break;
        *part = 0;
    }
    free(real);
    return internal;
}

static int run(char *const argv[])
{
    int status, rc;
    pid_t pid;

    if ((rc = posix_spawnp(&pid, argv[0], NULL, NULL, argv, environ)) != 0)
        return errno = rc, -1;
    while (waitpid(pid, &status, 0) < 0)
        if (errno != EINTR)
            return -1;
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : (errno = EBUSY, -1);
}

int argon_unmount(const char *path, int flags)
{
    struct argon_mount m;

    (void)flags;
    if (argon_volume_remote(path)) {
        const char *root = getenv("ARGON_ROOT");
        char program[4096];

        snprintf(program, sizeof(program), "%s/bin/argonix-share", root ? root : "/usr/lib/argonix");
        return run((char *const[]){ program, "disconnect", (char *)path, NULL });
    }
    if (argon_mount_of(path, &m) != 0)
        return -1;
    // only the mount point itself, not a folder somewhere on the volume
    char *whole = realpath(path, NULL);
    bool same = whole != NULL && strcmp(whole, m.f_mntonname) == 0;
    free(whole);
    if (!same || strncmp(m.f_mntfromname, "/dev/", 5) != 0)
        return errno = EINVAL, -1;
    char *const argv[] = { "udisksctl", "unmount", "--block-device", m.f_mntfromname, NULL };
    return run(argv);
}

// the descriptor carries the path through argon-root.c's mapping once, for both questions asked of it
int argon_mount_of(const char *path, struct argon_mount *out)
{
    struct statx sx;
    struct statfs fs;
    char *line = NULL;
    size_t room = 0;
    bool found = false;
    FILE *table;
    int fd = open(path, O_PATH | O_CLOEXEC), rc;

    if (fd < 0)
        return -1;
    rc = fstatfs(fd, &fs);
    if (rc == 0)
        rc = statx(fd, "", AT_EMPTY_PATH, STATX_MNT_ID, &sx);
    int saved = errno;
    close(fd);
    if (rc != 0)
        return errno = saved, -1;
    if ((table = fopen("/proc/self/mountinfo", "re")) == NULL)
        return -1;
    while (!found && getline(&line, &room, table) > 0) {
        unsigned long long id;

        found = parse(line, &id, out) && (sx.stx_mask & STATX_MNT_ID) && id == sx.stx_mnt_id;
    }
    free(line);
    fclose(table);
    if (!found)
        return errno = ENOENT, -1;
    sizes(out, &fs);
    return 0;
}

int argon_mounts(struct argon_mount **out, int flags)
{
    static __thread struct argon_mount *mounts;
    size_t count = 0, capacity = 0, room = 0;
    char *line = NULL;
    FILE *table = fopen("/proc/self/mountinfo", "re");

    (void)flags;
    if (table == NULL)
        return 0;
    free(mounts);
    mounts = NULL;
    while (getline(&line, &room, table) > 0) {
        unsigned long long id;
        struct statfs fs;

        if (count == capacity) {
            struct argon_mount *grown = realloc(mounts, (capacity = capacity ? capacity * 2 : 32) * sizeof(*mounts));

            if (grown == NULL)
                break;
            mounts = grown;
        }
        if (!parse(line, &id, &mounts[count]))
            continue;
        // a server that went away would block statfs, so a network mount is listed without its sizes
        if ((mounts[count].f_flags & MNT_LOCAL) && !(mounts[count].f_flags & MNT_DONTBROWSE) && statfs(mounts[count].f_mntonname, &fs) == 0)
            sizes(&mounts[count], &fs);
        count++;
    }
    free(line);
    fclose(table);
    *out = mounts;
    return (int)count;
}

int argon_getfsstat(struct argon_mount *out, long size, int flags)
{
    struct argon_mount *all;
    int count = argon_mounts(&all, flags);

    if (out == NULL)
        return count;
    if ((size_t)count > (size_t)size / sizeof(*out))
        count = (int)((size_t)size / sizeof(*out));
    memcpy(out, all, (size_t)count * sizeof(*out));
    return count;
}

static struct timespec when(struct statx_timestamp t)
{
    return (struct timespec){ .tv_sec = t.tv_sec, .tv_nsec = t.tv_nsec };
}

static int filestat(int fd, const char *path, struct argon_filestat *out, int flags)
{
    struct statx sx;

    if (statx(fd, path, flags, STATX_BASIC_STATS | STATX_BTIME, &sx) != 0)
        return -1;
    memset(out, 0, sizeof(*out));
    out->st_dev = makedev(sx.stx_dev_major, sx.stx_dev_minor);
    out->st_rdev = makedev(sx.stx_rdev_major, sx.stx_rdev_minor);
    out->st_ino = sx.stx_ino;
    out->st_mode = sx.stx_mode;
    out->st_nlink = sx.stx_nlink;
    out->st_uid = sx.stx_uid;
    out->st_gid = sx.stx_gid;
    out->st_size = (off_t)sx.stx_size;
    out->st_blksize = sx.stx_blksize;
    out->st_blocks = (blkcnt_t)sx.stx_blocks;
    out->st_flags = sx.stx_attributes & STATX_ATTR_IMMUTABLE ? SF_IMMUTABLE : 0;
    out->st_atimespec = when(sx.stx_atime);
    out->st_mtimespec = when(sx.stx_mtime);
    out->st_ctimespec = when(sx.stx_ctime);
    if (sx.stx_mask & STATX_BTIME)
        out->st_birthtimespec = when(sx.stx_btime);
    return 0;
}

int argon_filestat(const char *path, struct argon_filestat *out) { return filestat(AT_FDCWD, path, out, 0); }
int argon_filelstat(const char *path, struct argon_filestat *out) { return filestat(AT_FDCWD, path, out, AT_SYMLINK_NOFOLLOW); }
int argon_filefstat(int fd, struct argon_filestat *out) { return filestat(fd, "", out, AT_EMPTY_PATH); }

int argon_lchflags(const char *path, uint32_t flags)
{
    struct argon_filestat st;

    if (argon_filelstat(path, &st) != 0)
        return -1;
    return st.st_flags == flags ? 0 : (errno = ENOTSUP, -1);
}

static const char *user_name(const char *name, char *buffer, size_t size)
{
    return (size_t)snprintf(buffer, size, "user.%s", name) < size ? buffer : NULL;
}

ssize_t argon_getxattr(const char *path, const char *name, void *value, size_t size, uint32_t position, int options)
{
    char full[256];

    if (position != 0 || user_name(name, full, sizeof(full)) == NULL)
        return errno = EINVAL, -1;
    return options & XATTR_NOFOLLOW ? lgetxattr(path, full, value, size) : getxattr(path, full, value, size);
}

int argon_setxattr(const char *path, const char *name, const void *value, size_t size, uint32_t position, int options)
{
    char full[256];

    if (position != 0 || user_name(name, full, sizeof(full)) == NULL)
        return errno = EINVAL, -1;
    return options & XATTR_NOFOLLOW ? lsetxattr(path, full, value, size, 0) : setxattr(path, full, value, size, 0);
}

int argon_removexattr(const char *path, const char *name, int options)
{
    char full[256];

    if (user_name(name, full, sizeof(full)) == NULL)
        return errno = EINVAL, -1;
    return options & XATTR_NOFOLLOW ? lremovexattr(path, full) : removexattr(path, full);
}
