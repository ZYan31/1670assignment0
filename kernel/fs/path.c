#include "fs/path.h"

// Paths and mount points (Quest 5). Until you write them, path_init() does
// nothing, and the others fail with -ENOSYS.

void path_init(void) {}

int path_lookup(struct vnode* start, const char* path, struct vnode** out) {
  (void)start;
  (void)path;
  (void)out;
  return -ENOSYS;
}

int path_parent(struct vnode* start, const char* path, struct vnode** dir,
                char* name) {
  (void)start;
  (void)path;
  (void)dir;
  (void)name;
  return -ENOSYS;
}
