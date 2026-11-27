#include "elf.h"
#include "proc.h"
#include "printf.h"
#include "utils.h"
#include "aarch64.h"
#include "vm/mmu_map.h"
#include "vm/mmu_macros.h"
#include "vm/mmu_regs.h"
#include "vm/mmu_init.h"
#include "vm/mmu_switch.h"   // mmu_switch_pagetable()
#include "vm/cache.h"        // icache_sync_pou()
#include "kalloc.h"

void print_elf_header(const struct elf_header* ehdr) {
  printf("ELF header:\r\n");

  // Print magic number
  printf("\tMagic:\t\t\t");
  for (int i = 0; i < EI_NIDENT; ++i) {
    printf("%x ", ehdr->e_ident[i]);
  }
  printf("\r\n");

  // Print class
  printf("\tClass:\t\t\t");
  switch (ehdr->e_ident[EI_CLASS]) {
    case ELFCLASSNONE: {
      printf("Invalid");
      break;
    }
    case ELFCLASS32: {
      printf("ELF32");
      break;
    }
    case ELFCLASS64: {
      printf("ELF64");
      break;
    }
    default: {
      printf("Unsupported");
    }
  }
  printf("\r\n");

  // Print Data
  printf("\tData:\t\t\t");
  switch (ehdr->e_ident[EI_DATA]) {
    case ELFDATANONE: {
      printf("Invalid");
      break;
    }
    case ELFDATA2LSB: {
      printf("Two's complement, little endian");
      break;
    }
    case ELFDATA2MSB: {
      printf("Two's complement, big endian");
      break;
    }
    default: {
      printf("Unsupported");
    }
  }
  printf("\r\n");

  // Print version
  printf("\tVersion:\t\t");
  switch (ehdr->e_ident[EI_VERSION]) {
    case EV_NONE: {
      printf("%c (invalid)", '0' + EV_NONE);
      break;
    }
    case EV_CURRENT: {
      printf("%c (current)", '0' + EV_CURRENT);
      break;
    }
    default: {
      printf("Unsupported");
    }
  }
  printf("\r\n");

  // Print type
  printf("\tType:\t\t\t");
  switch (ehdr->e_type) {
    case ET_NONE: {
      printf("No file type");
      break;
    }
    case ET_REL: {
      printf("REL (Relocatable file)");
      break;
    }
    case ET_EXEC: {
      printf("EXEC (Executable file)");
      break;
    }
    case ET_DYN: {
      printf("DYN (Shared object file)");
      break;
    }
    case ET_CORE: {
      printf("CORE (Core file)");
      break;
    }
    case ET_LOPROC: {
      printf("LOPROC (Processor-specific)");
      break;
    }
    case ET_HIPROC: {
      printf("HIPROC (Processor-specific)");
      break;
    }
    default: {
      printf("Unsupported");
    }
  }
  printf("\r\n");

  // Print machine
  printf("\tMachine:\t\t");
  switch (ehdr->e_machine) {
    case ET_NONE: {
      printf("No machine");
      break;
    }
    case EM_M32: {
      printf("AT&T WE 32100");
      break;
    }
    case EM_SPARC: {
      printf("SPARC");
      break;
    }
    case EM_386: {
      printf("Intel architecture");
      break;
    }
    case EM_68K: {
      printf("Motorola 68000");
      break;
    }
    case EM_88K: {
      printf("Motorola 88000");
      break;
    }
    case EM_860: {
      printf("Intel 80860");
      break;
    }
    case EM_MIPS: {
      printf("MIPS RS3000 Big-Endian");
      break;
    }
    case EM_MIPS_RS4_BE: {
      printf("MIPS RS4000 Big-Endian");
      break;
    }
    case EM_AARCH64: {
      printf("AArch64");
      break;
    }
    default: {
      printf("Reserved for future use");
    }
  }
  printf("\r\n");

  // Print entry
  printf("\tEntry point address:\t%p\r\n", (uint64)ehdr->e_entry);

  // Print program headers
  printf("\nProgram headers:\r\n");
  for (int i = 0, offset = ehdr->e_phoff; i < ehdr->e_phnum;
       ++i, offset += sizeof(struct elf_prog_header)) {
    print_elf_prog_header((struct elf_prog_header*)((char*)ehdr + offset));
  }
}

void print_elf_prog_header(const struct elf_prog_header* ephdr) {
  // Print segment type
  switch (ephdr->p_type) {
    case PT_NULL: {
      printf("\t- Unused segment");
      break;
    }
    case PT_LOAD: {
      printf("\t- Loadable segment");
      break;
    }
    case PT_DYNAMIC: {
      printf("\t- Dynamic linking information segment");
      break;
    }
    case PT_INTERP: {
      printf("\t- Path name to an interpreter");
      break;
    }
    case PT_NOTE: {
      printf("\t- Auxiliary information segment");
      break;
    }
    case PT_SHLIB: {
      printf("\t- Unspecified segment");
      break;
    }
    case PT_PHDR: {
      printf("\t- Program header segment");
      break;
    }
    case PT_LOPROC:
    case PT_HIPROC: {
      printf("\t- Processor-specific segment");
      break;
    }
    default: {
      printf("\t- Unsupported segment type");
    }
  }

  printf(": ");

  // Print offset + size
  printf("%x -- %x (%d)\r\n", ephdr->p_offset,
         ephdr->p_offset + ephdr->p_filesz, ephdr->p_filesz);
}

// Apply relocations present in the .dynamic section. Each relocation
// refers to an address of a global variable or function in the
// program.  For each address, we add the process' base address
// (pa_start), so it points to the correct address after loading
void apply_relocations(void* pa_start, struct elf_header* ehdr) {
  for (int i = 0, offset = ehdr->e_phoff; i < ehdr->e_phnum;
       ++i, offset += sizeof(struct elf_prog_header)) {
    struct elf_prog_header* ph =
        (struct elf_prog_header*)((char*)ehdr + offset);

    if (ph->p_type != PT_DYNAMIC) {
      continue;
    }

    // Walk the dynamic section to find the relocation table.
    uint64 rela_vaddr = 0;
    uint64 rela_size = 0;
    for (struct elf_dyn* dyn = (struct elf_dyn*)((char*)pa_start + ph->p_vaddr);
         dyn->d_tag != DT_NULL; dyn++) {
      if (dyn->d_tag == DT_RELA) {
        rela_vaddr = dyn->d_val;
      } else if (dyn->d_tag == DT_RELASZ) {
        rela_size = dyn->d_val;
      }
    }

    if (rela_vaddr == 0 || rela_size == 0) break;

    struct elf_rela* rela = (struct elf_rela*)((char*)pa_start + rela_vaddr);
    int nrela = rela_size / sizeof(struct elf_rela);

    for (int r = 0; r < nrela; r++) {
      uint32 type = ELF_R_TYPE(rela[r].r_info);
      if (type != R_AARCH64_RELATIVE) {
        panic("Unsupported relocation type: %d", type);
      }

      // Modify the address given by this relocation
      uint64* patch = (uint64*)((char*)pa_start + rela[r].r_offset);
      *patch = (uint64)pa_start + rela[r].r_addend;
    }

    return;  // Stop processing after .dynamic section is found (there is only
             // one)
  }
}

int load_elf_into_proc(struct elf_header* ehdr, struct proc* proc){
  int ret = load_elf(ehdr, proc);
  if (ret != 0) return ret;   // load failed; spawn() handles the -1 path
  context_t* context = (context_t*)((uint64)proc->kernel_stack - (uint64)sizeof(context_t));
  memset(context, 0, sizeof(context_t));
  context->elr_el1 = (uint64)proc->entryPoint;   // e_entry, no slot added
  context->sp_el0 = USER_STACK_TOP;              // stack grows down from here
  context->spsr_el1 = SPSR_USER;
  proc->context = context;
  return ret;
}

int load_elf(struct elf_header* ehdr, struct proc* p) {
  // Parse ELF header + Sanity checks
  if (ehdr->e_ident[EI_MAG0] != ELFMAG0 || ehdr->e_ident[EI_MAG1] != ELFMAG1 ||
      ehdr->e_ident[EI_MAG2] != ELFMAG2 || ehdr->e_ident[EI_MAG3] != ELFMAG3 ||
      ehdr->e_ident[EI_CLASS] != ELFCLASS64 || ehdr->e_ident[EI_DATA] != ELFDATA2LSB
    || ehdr->e_machine != EM_AARCH64) {return -1;}

  // Load program headers in memory
  bool found = false;
  struct elf_prog_header* ph;

  //loading ELF_PT_LOAD segments
  pagetable_t pt = pagetable_create();
  if (!pt) {return -1;}
  if (mmu_map_kernel(pt) != 0) {goto fail;}
  uint64 code_lo = ~0ULL, code_hi = 0;   // span of all executable segments
  for (int i = 0, offset = ehdr->e_phoff; i < ehdr->e_phnum;
       ++i, offset += sizeof(struct elf_prog_header)) {
    ph = (struct elf_prog_header*)((char*)ehdr + offset);
    if (ph->p_type != PT_LOAD) {continue;}
    if (ph->p_memsz < ph->p_filesz || ph->p_vaddr + ph->p_memsz < ph->p_vaddr){goto fail;}
    if (ph->p_vaddr < USER_MIN_VA || ph->p_vaddr + ph->p_memsz > USER_CANVAS_BASE) goto fail;
    found = true;
    if ((ph->p_flags & PF_W) && (ph->p_flags & PF_X)) goto fail;  // no writable+executable
    uint64 attr = DESC_VALID | DESC_PAGE | DESC_ATTRINDX(MAIR_IDX_NORMAL) |
                  DESC_SH_INNER | DESC_AF | DESC_NX_KERNEL;        // EL1 never executes user memory
    attr |= (ph->p_flags & PF_W) ? DESC_AP_ALL_RW : DESC_AP_ALL_RO;
    if (!(ph->p_flags & PF_X)) attr |= DESC_NX_USER;               // UXN unless the segment is code
    uint64 va_lo = PAGE_ALIGN_DOWN(ph->p_vaddr);
    uint64 va_hi = PAGE_ALIGN_UP(ph->p_vaddr + ph->p_memsz);
    for(uint64 va = va_lo; va < va_hi; va += PAGE_SIZE){
      void* page = kalloc();
      if (!page) goto fail;
      uint64 pa = mmu_ptr_to_pa((uint64*)page);
      // add_mapping frees its own tables on failure, but not this frame.
      if(pagetable_add_mapping(pt, va, pa, attr) != 0){kfree(page); goto fail;}
    }
    if(copy_to_address_space(pt, ph->p_vaddr, (char*)ehdr + ph->p_offset, ph->p_filesz)!=0)
      goto fail;
    if (ph->p_flags & PF_X) {              // remember the code span to sync below
      if (va_lo < code_lo) code_lo = va_lo;
      if (va_hi > code_hi) code_hi = va_hi;
    }
  }
  if (!found) goto fail;

  // Map the user stack: fresh pages for [USER_STACK_TOP - USER_STACK_SIZE, USER_STACK_TOP).
  for (uint64 va = USER_STACK_TOP - USER_STACK_SIZE; va < USER_STACK_TOP; va += PAGE_SIZE) {
    void* page = kalloc();
    if (!page) goto fail;
    if (pagetable_add_mapping(pt, va, mmu_ptr_to_pa((uint64*)page),
                              DESC_DATA_PAGE_ATTR) != 0){kfree(page); goto fail;}
  }

  // With caches on, the code we just wrote sits in the D-cache. Make pt live so
  // its user VAs translate, sync I/D caches over the code in one call so fetches
  // see it, then restore the caller's table.
  if (code_hi != 0) {
    uint64 cur_ttbr0;
    asm volatile("mrs %0, ttbr0_el1" : "=r"(cur_ttbr0));
    mmu_switch_pagetable(mmu_ptr_to_pa(pt));
    icache_sync_pou((void*)code_lo, code_hi - code_lo);
    mmu_switch_pagetable(cur_ttbr0);
  }

  // First saved context: save the table; entry is e_entry itself, stack is USER_STACK_TOP.
  // map the user process stack in physical memory.
  p->top_pt = pt;
  p->entryPoint = (void*)ehdr->e_entry;
  return 0;

fail:
  pagetable_destroy(pt);   // free every frame and table built so far
  return -1;
}
