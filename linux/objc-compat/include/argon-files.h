// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// argon-files.h: Darwin's stat, statfs and extended attribute calls for the sources that read their extra fields.
// include it after the system headers, it renames the calls and structures for the rest of the file.
// implemented in files-compat.c
#pragma once
#include <stdbool.h>
#include <errno.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/types.h>
#include <sys/xattr.h>
#include <time.h>

#define MNT_RDONLY      0x00000001
#define MNT_LOCAL       0x00001000
#define MNT_ROOTFS      0x00004000
#define MNT_DONTBROWSE  0x00100000
#define MNT_AUTOMOUNTED 0x00400000
#define MNT_JOURNALED   0x00800000
#define MNT_NOWAIT      2

#define UF_IMMUTABLE 0x00000002
#define UF_HIDDEN    0x00008000
#define SF_IMMUTABLE 0x00020000

#ifndef XATTR_NOFOLLOW
#define XATTR_NOFOLLOW 0x0001
#endif

struct argon_mount {
    unsigned long f_bsize, f_blocks, f_bfree, f_bavail, f_files, f_ffree;
    struct { int32_t val[2]; } f_fsid;
    uint32_t f_flags;
    char f_fstypename[32], f_mntonname[4096], f_mntfromname[4096];
};

struct argon_filestat {
    dev_t st_dev;
    ino_t st_ino;
    mode_t st_mode;
    nlink_t st_nlink;
    uid_t st_uid;
    gid_t st_gid;
    dev_t st_rdev;
    off_t st_size;
    blksize_t st_blksize;
    blkcnt_t st_blocks;
    uint32_t st_flags, st_gen;
    // glibc's names, which its st_mtime and the like expand to
    struct timespec st_atim, st_mtim, st_ctim, st_birthtim;
};

#define st_atimespec st_atim
#define st_mtimespec st_mtim
#define st_ctimespec st_ctim
#define st_birthtimespec st_birthtim
#define st_birthtime st_birthtim.tv_sec

int argon_mount_of(const char *path, struct argon_mount *out);
// every mount, in storage the next call from the same thread reuses
int argon_mounts(struct argon_mount **out, int flags);
// as many mounts as fit in size bytes, or how many there are without a buffer
int argon_getfsstat(struct argon_mount *out, long size, int flags);
// /run/media/NAME, where UDisks and argonix-share mount for the person: what macOS has in /Volumes
const char *argon_volumes(void);
// the volumes there as full paths, one after the other, the last followed by an empty one. Asks no server and no disk. To be freed
char *argon_volume_list(void);
// a drive built into the computer, not one that is plugged in or on a server
bool argon_volume_internal(const char *path);
// a folder of another computer. Does not ask that computer, which may be gone
bool argon_volume_remote(const char *path);
// asks UDisks, which lets the person at the machine take off a removable volume without root
int argon_unmount(const char *path, int flags);
int argon_filestat(const char *path, struct argon_filestat *out);
int argon_filelstat(const char *path, struct argon_filestat *out);
int argon_filefstat(int fd, struct argon_filestat *out);
// Linux has no hidden flag, and its immutable flag is root's to set: ENOTSUP when a change is asked for
int argon_lchflags(const char *path, uint32_t flags);
// Darwin's names go in the user namespace, the one an ordinary process may write
ssize_t argon_getxattr(const char *path, const char *name, void *value, size_t size, uint32_t position, int options);
int argon_setxattr(const char *path, const char *name, const void *value, size_t size, uint32_t position, int options);
int argon_removexattr(const char *path, const char *name, int options);

#define statfs argon_mount
#define argon_mount(path, out) argon_mount_of((path), (out))
#define getmntinfo argon_mounts
#define getfsstat argon_getfsstat
#define unmount argon_unmount
#define stat argon_filestat
#define lstat argon_filelstat
#define fstat argon_filefstat
#define lchflags argon_lchflags
#define getxattr argon_getxattr
#define setxattr argon_setxattr
#define removexattr argon_removexattr
#define fsid_t __typeof__(((struct argon_mount *)0)->f_fsid)
