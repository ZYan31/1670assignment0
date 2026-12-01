#ifndef _FS_PATH_H
#define _FS_PATH_H

#include "fs/vfs.h"

// Paths and mount points (Quest 5).
//
// Our code (fs_init(), and the self-tests) calls the three functions
// below, so please keep their names and what they do. Add whatever else
// you need.

// Build the tree of file systems: make the root directory of myfs_mnt
// (or, if that is nullptr, of fat_mnt) the root of the tree, and mount
// FAT on /fat. fs_init() calls this once, at boot.
void path_init(void);

// The vnode for `path`, with a new reference, in *out. A path that starts
// with '/' starts at the root; any other path starts at `start` (a
// directory; nullptr means the root). Returns 0, or a negative error code:
// -ENOENT if a name does not exist (or the path is ""), -ENOTDIR if a name
// before the last is not a directory, -ENAMETOOLONG if the path or a name
// in it is too long.
int path_lookup(struct vnode* start, const char* path, struct vnode** out);

// Like path_lookup(), but for the directory that holds the last name of
// `path`: returns that directory (with a new reference) in *dir, and copies
// the last name into `name` (VFS_NAME_MAX + 1 bytes). For "/a/b/c", that
// is the vnode for "/a/b", and "c". Fails with -EINVAL if the last name is
// "." or "..", or if the path has no last name (like "/").
int path_parent(struct vnode* start, const char* path, struct vnode** dir,
                char* name);

#endif  // _FS_PATH_H
