#include "fs/fs_init.h"
#include "fs/vfs.h"

// Your file system's operations (Quests 3, 4, and 7). fs_init() mounts your
// file system on partition 2 as soon as `.mount` is set.
const struct fs_ops myfs_ops = {
    .name = "myfs",
};
