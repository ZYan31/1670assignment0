#include "u_common.h"

/* badptr.c - Quest 3 / Part 3 bad-pointer test.
 *
 * Each call below is illegal. The kernel must reject every one with -1, and
 * must neither leak its own memory nor crash. Expected: all four print -1.
 */
int main(void) {
  char buf[16];

  // (1) a kernel physical address, which no process's page table maps.
  int64 r1 = write(1, (void*)0x80000, 16);

  // (2) the kernel's code in the high map, which EL0 cannot access.
  int64 r2 = write(1, (void*)0x800000080000, 16);

  // (3) length runs far past the end of the process slot.
  int64 r3 = write(1, buf, 100000000);

  // (4) destination of a read is a kernel address.
  int64 r4 = read(0, (void*)0x80000, 1);

  // (5) fd 5 is not an open file descriptor.
  int64 r5 = write(5, buf, 1);

  printf("badptr: r1=%d r2=%d r3=%d r4=%d r5=%d (all should be -1)\r\n",
         (int)r1, (int)r2, (int)r3, (int)r4, (int)r5);

  exit(0);
}
