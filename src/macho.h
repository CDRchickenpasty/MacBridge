/*
 * macho.h — Mach-O / universal binary parser and in-process loader for x86-64.
 * MacBridge compatibility layer.
 *
 * Milestone 1: parse, validate, map, and enter native x86-64 Mach-O code.
 */
#ifndef MB_MACHO_H
#define MB_MACHO_H

#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>

#define MH_MAGIC_64   0xfeedfacfU
#define MH_CIGAM_64   0xcffaedfeU
#define FAT_MAGIC     0xcafebabeU
#define FAT_MAGIC_64  0xcafebabfU

#define CPU_TYPE_X86_64 0x01000007U
#define CPU_TYPE_ARM64  0x0100000cU
#define CPU_TYPE_MASK   0x00ffffffU
#define CPU_SUBTYPE_X86_64_ALL 3U

#define LC_SEGMENT_64          0x19U
#define LC_SYMTAB              0x02U
#define LC_THREAD              0x04U
#define LC_UNIXTHREAD          0x05U
#define LC_LOAD_DYLIB          0x0cU
#define LC_LOAD_WEAK_DYLIB     0x80000018U
#define LC_REEXPORT_DYLIB      0x8000001fU
#define LC_DYLD_INFO           0x22U
#define LC_DYLD_INFO_ONLY      0x80000022U
#define LC_MAIN                0x80000028U
#define LC_DYLD_CHAINED_FIXUPS 0x80000034U
#define LC_DYLD_EXPORTS_TRIE   0x80000033U
#define LC_ID_DYLIB            0x0dU
#define LC_VERSION_MIN_MACOSX  0x24U
#define LC_BUILD_VERSION       0x32U
#define LC_UUID                0x1bU

/* x86_THREAD_STATE64 flavor / register ordering used by LC_UNIXTHREAD. */
#define X86_THREAD_STATE64 4U
#define X86_THREAD_STATE64_COUNT 42U

#define MB_MAX_DYLIBS 64
#define MB_MAX_SLICES 16

/* Error codes (negative). Exit-code mapping in main.c is documented there. */
#define MB_OK              0
#define MB_ERR_FORMAT     -1   /* malformed Mach-O */
#define MB_ERR_ARCH       -2   /* unsupported CPU type (e.g. arm64 slice) */
#define MB_ERR_ENTRY      -3   /* no / invalid entry point */
#define MB_ERR_MAP        -4   /* mapping failed */
#define MB_ERR_OVERLAP    -5   /* preferred vmaddr range occupied */
#define MB_ERR_SYMBOL     -6   /* unresolved import */
#define MB_ERR_IO         -7

typedef enum {
    MB_ENTRY_NONE = 0,
    MB_ENTRY_MAIN,          /* LC_MAIN: entryoff (file offset) */
    MB_ENTRY_UNIXTHREAD,    /* LC_UNIXTHREAD / LC_THREAD: full register state */
} mb_entry_kind_t;

typedef struct {
    uint64_t x[31];          /* x0-x30 (x29=fp, x30=lr) */
    uint64_t sp;
    uint64_t pc;
    uint32_t cpsr;
    uint64_t rax, rbx, rcx, rdx, rdi, rsi, rbp, rsp;
    uint64_t r8, r9, r10, r11, r12, r13, r14, r15;
    uint64_t rip, rflags, cs, fs, gs;
} mb_thread_state_t;

#define ARM_THREAD_STATE64 6U
#define ARM_THREAD_STATE64_COUNT 68U

typedef struct {
    uint32_t cputype;
    uint32_t cpusubtype;
    uint64_t offset;
    uint64_t size;
} mb_slice_t;

typedef struct {
    uint64_t vmaddr, vmsize, fileoff, filesize;
    uint32_t maxprot, initprot;
    char segname[17];
    int mapped;              /* 1 after mb_macho_map succeeded for this segment */
} mb_seg_map_t;

typedef struct {
    char name[512];
    uint64_t timestamp;
    uint32_t cur_version, compat_version;
} mb_dylib_t;

typedef struct mb_image {
    char path[4096];
    int fd;
    uint8_t *buf;
    size_t size;
    uint64_t slice_off;      /* file offset of the selected slice */
    uint32_t cputype;
    uint32_t cpusubtype;
    uint32_t filetype;
    uint32_t ncmds;
    mb_slice_t slices[MB_MAX_SLICES];
    size_t nslices;          /* 0 for thin binaries */

    mb_seg_map_t *segs;
    size_t nsegs;

    mb_dylib_t dylibs[MB_MAX_DYLIBS];
    size_t ndylibs;

    mb_entry_kind_t entry_kind;
    uint64_t entry;          /* final vmaddr after mapping */
    uint64_t entry_fileoff;  /* LC_MAIN entryoff, before resolving */
    mb_thread_state_t thread;/* LC_UNIXTHREAD state */

    /* dyld metadata (non-chained) */
    uint32_t rebase_off, rebase_size;
    uint32_t bind_off, bind_size;
    uint32_t weak_bind_off, weak_bind_size;
    uint32_t lazy_bind_off, lazy_bind_size;
    int has_dyld_info;
    int has_chained_fixups;
    uint32_t chained_off, chained_size;
    uint32_t exports_off, exports_size;
    uint32_t symoff, nsyms, stroff, strsize;
    int has_symtab;
    uint32_t uuid[4];
    int has_uuid;
    const char *arch_name;
} mb_image_t;

/* Open, parse, validate header and load commands. Selects the x86-64 slice of
 * a universal binary; returns MB_ERR_ARCH when the file has no x86-64 slice. */
int mb_macho_open(const char *path, mb_image_t *img, char *err, size_t errlen);

/* Map segments at their preferred vmaddrs. Never overwrites existing host
 * mappings (uses MAP_FIXED_NOREPLACE and validates overlaps). Validates entry. */
int mb_macho_map(mb_image_t *img, char *err, size_t errlen);

void mb_macho_close(mb_image_t *img);

/* Segment lookup helpers. */
mb_seg_map_t *mb_segment_for_vmaddr(mb_image_t *img, uint64_t addr);
mb_seg_map_t *mb_segment_for_fileoff(mb_image_t *img, uint64_t off);
int mb_addr_in_image(const mb_image_t *img, uint64_t addr, size_t len);
uint64_t mb_image_base(const mb_image_t *img);

/* Build a Darwin-style initial stack: [argc][argv...][NULL][envp...][NULL][apple NULL].
 * Stack pointer returned is 16-byte aligned. */
int mb_build_stack(int argc, char **argv, char **envp,
                   uint64_t *sp_out, uint64_t *argv_out, uint64_t *envp_out,
                   uint64_t *apple_out, char *err, size_t errlen);

/* Bounds of the most recently built guest stack (0,0 if none). */
void mb_stack_bounds(uint64_t *lo, uint64_t *hi);

#endif
