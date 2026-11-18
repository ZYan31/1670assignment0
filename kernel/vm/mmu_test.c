#include "vm/mmu_test.h"

#include "kalloc.h"
#include "printf.h"
#include "vm/mmu_map.h"
#include "vm/mmu_regs.h"
#include "vm/mmu_test_synth.h"

// Running pass/fail tally, printed at the end.
static int g_pass;
static int g_fail;

// Print one pass/fail line and keep score.
static void check(bool ok, const char* name) {
  printf("[%s] %s\r\n", ok ? "PASS" : "FAIL", name);
  if (ok) {
    g_pass++;
  } else {
    g_fail++;
  }
}

// Fixture shared by test 1 (which builds it) and test 2 (which reads it back).
// va1 and va2 are adjacent pages, so they share every upper table (same l1
// leaf table); va3 is far away, so it needs a fresh table path. The PAs are
// made up and page-aligned -- the MMU is off and we never dereference them,
// we only check that the descriptors store them.
static pagetable_t g_pt;
static uint64 g_va1 = 0x0000000000400000ULL;  // 4 MiB
static uint64 g_va2 = 0x0000000000401000ULL;  // next page: shares tables w/ va1
static uint64 g_va3 = 0x0000004000000000ULL;  // 256 GiB: separate tables
static uint64 g_pa1 = 0x0000000010000000ULL;
static uint64 g_pa2 = 0x0000000010001000ULL;
static uint64 g_pa3 = 0x0000000020000000ULL;

// --- Test 1 (handout): create a page table and add mappings. ----------------
static void test_create_and_map(void) {
  g_pt = pagetable_create();
  check(g_pt != nullptr, "create top-level table");
  if (!g_pt) return;

  // Different attributes on purpose (data vs code), to prove attr is stored.
  check(pagetable_add_mapping(g_pt, g_va1, g_pa1, DESC_DATA_PAGE_ATTR) == 0,
        "map va1 (data)");
  check(pagetable_add_mapping(g_pt, g_va2, g_pa2, DESC_CODE_PAGE_ATTR) == 0,
        "map va2 (code, shares tables with va1)");
  check(pagetable_add_mapping(g_pt, g_va3, g_pa3, DESC_DATA_PAGE_ATTR) == 0,
        "map va3 (separate tables)");
}

// --- Test 2 (handout): the mappings read back correctly. --------------------
static void test_readback(void) {
  if (!g_pt) {
    check(false, "readback: page table was not created");
    return;
  }

  // The leaf descriptor must hold exactly pa | attr.
  uint64* s1 = pagetable_walk(g_pt, g_va1);
  check(s1 && *s1 == (g_pa1 | DESC_DATA_PAGE_ATTR),
        "va1 leaf == pa1 | data attr");
  uint64* s2 = pagetable_walk(g_pt, g_va2);
  check(s2 && *s2 == (g_pa2 | DESC_CODE_PAGE_ATTR),
        "va2 leaf == pa2 | code attr");
  uint64* s3 = pagetable_walk(g_pt, g_va3);
  check(s3 && *s3 == (g_pa3 | DESC_DATA_PAGE_ATTR),
        "va3 leaf == pa3 | data attr");

  // Translate must work for ANY byte in the page, not just the first.
  uint64 out;
  check(pagetable_translate(g_pt, g_va1, &out) == 0 && out == g_pa1,
        "translate va1 -> pa1 (first byte)");
  check(pagetable_translate(g_pt, g_va1 + 0x40, &out) == 0 &&
            out == g_pa1 + 0x40,
        "translate va1+0x40 -> pa1+0x40 (middle byte)");
  check(pagetable_translate(g_pt, g_va1 + 0xFFF, &out) == 0 &&
            out == g_pa1 + 0xFFF,
        "translate va1+0xFFF -> pa1+0xFFF (last byte)");

  // A VA we never mapped must come back unmapped.
  check(pagetable_translate(g_pt, 0x0000000000500000ULL, &out) != 0,
        "unmapped VA -> translate fails");
}

// --- Test 3 (handout): duplicate / invalid mappings are rejected, no leak. --
static void test_rejects_and_no_leak(void) {
  pagetable_t pt = pagetable_create();
  check(pt != nullptr, "create table (reject tests)");
  if (!pt) return;

  uint64 va = 0x0000000000600000ULL;
  uint64 pa = 0x0000000030000000ULL;
  check(pagetable_add_mapping(pt, va, pa, DESC_DATA_PAGE_ATTR) == 0,
        "map va for duplicate test");

  // Duplicate: must fail, leave the original untouched, and free no pages.
  uint64 before = kalloc_nfree();
  int r = pagetable_add_mapping(pt, va, 0x40000000ULL, DESC_CODE_PAGE_ATTR);
  uint64 after = kalloc_nfree();
  check(r != 0, "duplicate mapping rejected");
  check(before == after, "duplicate mapping leaks no pages");
  uint64* s = pagetable_walk(pt, va);
  check(s && *s == (pa | DESC_DATA_PAGE_ATTR),
        "duplicate left the original mapping unchanged");

  // Misaligned VA: must fail, no leak.
  before = kalloc_nfree();
  r = pagetable_add_mapping(pt, va + 0x40, pa, DESC_DATA_PAGE_ATTR);
  after = kalloc_nfree();
  check(r != 0, "misaligned VA rejected");
  check(before == after, "misaligned VA leaks no pages");

  // VA with bits 63:48 set: must fail, no leak.
  before = kalloc_nfree();
  r = pagetable_add_mapping(pt, 1ULL << 48, pa, DESC_DATA_PAGE_ATTR);
  after = kalloc_nfree();
  check(r != 0, "VA >= 2^48 rejected");
  check(before == after, "out-of-range VA leaks no pages");
}

// --- Test 4 (handout): walk/translate agree with a table we did NOT build. --
static void test_synth(void) {
  const struct synth_pt_case* cases;
  uint64 ncases;
  pagetable_t top = mmu_test_generate_synth_pt(&cases, &ncases);

  for (uint64 i = 0; i < ncases; i++) {
    uint64 va = cases[i].va;
    uint64* slot = pagetable_walk(top, va);
    uint64 out;
    int t = pagetable_translate(top, va, &out);

    bool ok;
    if (cases[i].mapped) {
      // walk must find the exact descriptor; translate the exact PA.
      ok = slot && (*slot & DESC_VALID) && (*slot == cases[i].desc) &&
           (t == 0) && (out == cases[i].pa);
    } else {
      // not mapped: translate must report failure.
      ok = (t != 0);
    }
    check(ok, cases[i].what);
  }
}

// --- Test 5 (extra): a page can be freed and then allocated again. ----------
static void test_free_then_realloc(void) {
  uint64 start = kalloc_nfree();
  void* p = kalloc();
  check(p != nullptr, "kalloc hands out a page");
  check(kalloc_nfree() == start - 1, "free count drops by 1 after kalloc");

  kfree(p);
  check(kalloc_nfree() == start, "free count restored after kfree");

  void* q = kalloc();  // the pool can hand a page out again
  check(q != nullptr, "can allocate again after freeing");
  kfree(q);
  check(kalloc_nfree() == start, "pool back to where it started");
}

// --- Test 6 (extra): a failed call leaves the page table and pool unchanged. -
static void test_failed_leaves_unchanged(void) {
  pagetable_t pt = pagetable_create();
  if (!pt) {
    check(false, "create (unchanged test)");
    return;
  }

  uint64 va = 0x0000000000800000ULL;
  uint64 out;
  check(pagetable_translate(pt, va, &out) != 0, "VA starts unmapped");

  uint64 before = kalloc_nfree();
  // Misaligned VA -> add_mapping must fail before touching anything.
  int r = pagetable_add_mapping(pt, va + 0x10, 0x40000000ULL,
                                DESC_DATA_PAGE_ATTR);
  check(r != 0, "bad call failed");
  check(pagetable_translate(pt, va, &out) != 0,
        "VA still unmapped after failed call");
  check(kalloc_nfree() == before, "failed call left the pool unchanged");
}

void mmu_run_tests(void) {
  g_pass = 0;
  g_fail = 0;
  printf("=== mmu tests ===\r\n");
  test_create_and_map();          // 1 (handout)
  test_readback();                // 2 (handout)
  test_rejects_and_no_leak();     // 3 (handout)
  test_synth();                   // 4 (handout)
  test_free_then_realloc();       // 5 (extra)
  test_failed_leaves_unchanged();  // 6 (extra)
  printf("=== mmu tests: %d passed, %d failed ===\r\n", g_pass, g_fail);
}
