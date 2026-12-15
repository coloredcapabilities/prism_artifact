/*
 * sgx_urts.c — Untrusted runtime implementation (PRISM SGX compatibility layer).
 *
 * Maps the SGX lifecycle API onto PRISM's /dev/tee + cinvoke mechanism.
 * Implements the ECALL/OCALL loop around tee_cinvoke_ecall; the value the
 * enclave (or the HMM) leaves in a0 selects what happens next:
 *   0                      ECALL finished              -> SGX_SUCCESS
 *   OCALL_MAGIC            enclave requests an OCALL   -> dispatch, re-enter
 *   TEE_INTR_MAGIC         HMM checkpointed on a timer -> re-enter (resume)
 *   TEE_FAULT_MAGIC        HMM caught an enclave fault -> SGX_ERROR_ENCLAVE_LOST
 *   0xDEAD<<48 | caller    enclave called abort()      -> SGX_ERROR_ENCLAVE_CRASHED
 *   < 0x10000              EDL dispatcher status       -> returned as sgx_status_t
 *   anything else                                      -> SGX_ERROR_UNEXPECTED
 */

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/ioccom.h>
#include <errno.h>

#include "../include/sgx_error.h"
#include "../include/sgx_eid.h"
#include "../include/sgx_urts.h"
#include "../include/sgx_ocall.h"
#include "ecall_table.h"

/* ---- tee_ioctl interface (inline to avoid kernel header dependency) ---- */

struct tee_ioctl_create {
    uintptr_t tic_uaddr;
    uint64_t  tic_size;
    uint64_t  tic_otype;
    uint64_t  tic_entry_va;
    uintptr_t tic_code_cap;
    uintptr_t tic_data_cap;
    uint8_t   tic_measurement[TEE_MEASUREMENT_SZ];
    uint8_t   tic_attest_sig[TEE_ATTEST_SIG_SZ];
    uint8_t   tic_attest_pubkey[TEE_ATTEST_KEY_SZ];
    uint64_t  tic_cap_relocs_off;
    uint64_t  tic_cap_relocs_size;
    uint64_t  tic_elf_text_vma;
    uint64_t  tic_static_size;
    uint64_t  tic_pvt_slots;   /* IN: temporal slots (0 => default max) */
};

#define TEE_IOC_MAGIC     'T'
#define TEE_IOCTL_CREATE  _IOWR(TEE_IOC_MAGIC, 0, struct tee_ioctl_create)

#define OCALL_MAGIC       0x4C41434F
#define TEE_INTR_MAGIC    0x52544E49
#define TEE_FAULT_MAGIC   0x544C4146   /* "FALT" — enclave took a terminal CHERI/CAM fault */

/* ---- global state ----------------------------------------------------- */

struct enclave_state __prism_enclaves[MAX_ENCLAVES];
unsigned long __prism_intr_resumes;
unsigned long __prism_ocalls;
unsigned long __prism_faults;
unsigned long __prism_last_fault_cause;
extern uint64_t __prism_last_a1;      /* tee_cinvoke_ecall.S */

/* ---- external: cinvoke wrappers ---------------------------------------- */

extern uint64_t tee_cinvoke_ecall(void *code_cap, void *data_cap, void *ecall_args);

/* ---- weak OCALL dispatch (linked in from generated Enclave_u.c) -------- */

extern void __ocall_dispatch(ocall_buf_t *buf) __attribute__((weak));

/* ---- helpers ---------------------------------------------------------- */

static int
find_free_slot(void)
{
    for (int i = 0; i < MAX_ENCLAVES; i++) {
        if (!__prism_enclaves[i].active)
            return i;
    }
    return -1;
}

static int
find_slot_by_eid(sgx_enclave_id_t eid)
{
    for (int i = 0; i < MAX_ENCLAVES; i++) {
        if (__prism_enclaves[i].active &&
            __prism_enclaves[i].otype == eid)
            return i;
    }
    return -1;
}

/* ---- API implementation ----------------------------------------------- */

sgx_status_t
sgx_create_enclave(const char *file_name, int debug,
    sgx_launch_token_t *launch_token, int *launch_token_updated,
    sgx_enclave_id_t *enclave_id, sgx_misc_attribute_t *misc_attr)
{
    (void)debug;
    (void)launch_token;

    if (launch_token_updated)
        *launch_token_updated = 0;
    if (misc_attr)
        memset(misc_attr, 0, sizeof(*misc_attr));

    if (!file_name || !enclave_id)
        return SGX_ERROR_INVALID_PARAMETER;

    int slot = find_free_slot();
    if (slot < 0)
        return SGX_ERROR_OUT_OF_MEMORY;

    /*
     * Raw ELF loader: no dlopen needed.
     * With -Bsymbolic, all captable entries are in __cap_relocs (BBL resolves them).
     * We just read file content into an aligned mmap.
     */
    int elf_fd = open(file_name, O_RDONLY);
    if (elf_fd < 0) {
        fprintf(stderr, "sgx_create_enclave: open(%s) failed\n", file_name);
        return SGX_ERROR_ENCLAVE_FILE_ACCESS;
    }

    uint8_t ehdr[64];
    if (read(elf_fd, ehdr, 64) != 64) {
        close(elf_fd);
        return SGX_ERROR_INVALID_ENCLAVE;
    }

    uint64_t phoff      = *(uint64_t *)(ehdr + 32);
    uint16_t phentsize  = *(uint16_t *)(ehdr + 54);
    uint16_t phnum      = *(uint16_t *)(ehdr + 56);
    uint64_t shoff      = *(uint64_t *)(ehdr + 40);
    uint16_t shentsize  = *(uint16_t *)(ehdr + 58);
    uint16_t shnum      = *(uint16_t *)(ehdr + 60);
    uint16_t shstrndx   = *(uint16_t *)(ehdr + 62);

    /* Find LOAD segment that contains .text (lowest VMA) */
    uint64_t load_vaddr = ~(uint64_t)0;
    uint64_t load_offset = 0;
    uint64_t load_filesz = 0;
    uint64_t load_memsz  = 0;
    for (int i = 0; i < phnum; i++) {
        uint8_t phdr[56];
        lseek(elf_fd, phoff + i * phentsize, SEEK_SET);
        if (read(elf_fd, phdr, 56) != 56) break;
        uint32_t p_type = *(uint32_t *)(phdr + 0);
        if (p_type != 1) continue; /* PT_LOAD */
        uint64_t p_vaddr  = *(uint64_t *)(phdr + 16);
        uint64_t p_offset = *(uint64_t *)(phdr + 8);
        uint64_t p_filesz = *(uint64_t *)(phdr + 32);
        uint64_t p_memsz  = *(uint64_t *)(phdr + 40);
        if (p_vaddr < load_vaddr) {
            load_vaddr  = p_vaddr;
            load_offset = p_offset;
            load_filesz = p_filesz;
            load_memsz  = p_memsz;
        }
    }

    /* Scan sections for .text and __cap_relocs */
    uint64_t elf_text_vma = 0, cap_relocs_off = 0, cap_relocs_sz = 0;
    uint64_t text_size = 0;
    uint64_t static_end_vma = 0;
    uint8_t strhdr[64];
    lseek(elf_fd, shoff + shstrndx * shentsize, SEEK_SET);
    if (read(elf_fd, strhdr, shentsize) != shentsize) {
        close(elf_fd);
        return SGX_ERROR_INVALID_ENCLAVE;
    }
    uint64_t str_off = *(uint64_t *)(strhdr + 24);
    uint64_t str_sz  = *(uint64_t *)(strhdr + 32);
    char *strtab = malloc(str_sz);
    if (!strtab) { close(elf_fd); return SGX_ERROR_OUT_OF_MEMORY; }
    lseek(elf_fd, str_off, SEEK_SET);
    if (read(elf_fd, strtab, str_sz) != (ssize_t)str_sz) {
        free(strtab);
        close(elf_fd);
        return SGX_ERROR_INVALID_ENCLAVE;
    }

    for (int i = 0; i < shnum; i++) {
        uint8_t shdr[64];
        lseek(elf_fd, shoff + i * shentsize, SEEK_SET);
        if (read(elf_fd, shdr, shentsize) != shentsize) break;
        uint32_t name_idx = *(uint32_t *)(shdr + 0);
        if (name_idx >= str_sz) continue;
        if (strcmp(strtab + name_idx, ".text") == 0) {
            elf_text_vma = *(uint64_t *)(shdr + 16);
            text_size = *(uint64_t*)(shdr+32);
        } else if (strcmp(strtab + name_idx, "__cap_relocs") == 0) {
            uint64_t cr_vma = *(uint64_t *)(shdr + 16);
            cap_relocs_sz = *(uint64_t *)(shdr + 32);
            cap_relocs_off = cr_vma; /* store VMA, compute offset after loop */
        }

        uint64_t sh_flags = *(uint64_t *)(shdr + 8);
        if ((sh_flags & 0x2) &&
            strcmp(strtab + name_idx, ".enclave_heap") != 0 &&
            strcmp(strtab + name_idx, ".heap") != 0 &&
            strcmp(strtab + name_idx, ".stack") != 0) {
            uint64_t sh_end = *(uint64_t *)(shdr + 16) + *(uint64_t *)(shdr + 32);
            if (sh_end > static_end_vma)
                static_end_vma = sh_end;
        }

    }
    free(strtab);

    uint64_t static_size = static_end_vma > elf_text_vma
                             ? static_end_vma - elf_text_vma
                             : text_size;

    if (!elf_text_vma || !text_size) {
        close(elf_fd);
        return SGX_ERROR_INVALID_ENCLAVE;
    }
    if (cap_relocs_sz)
        cap_relocs_off = cap_relocs_off - elf_text_vma;

    /* Enclave size = from .text to end of LOAD memsz */
    uint64_t enc_size = (load_vaddr + load_memsz) - elf_text_vma;
    enc_size = (enc_size + 4095) & ~(uint64_t)4095;

    /* Power-of-2 for NAPOT CAM */
    uint64_t alloc_size = 1;
    while (alloc_size < enc_size)
        alloc_size <<= 1;

    int align_shift = 0;
    { uint64_t tmp = alloc_size; while (tmp > 1) { tmp >>= 1; align_shift++; } }

    /* Aligned mmap: the kernel later swaps this mapping's pages for the
     * enclave's contiguous physical pages at the same VA. */
    void *mmap_base = mmap(NULL, alloc_size,
        PROT_READ | PROT_WRITE | PROT_EXEC,
        MAP_PRIVATE | MAP_ANONYMOUS | MAP_ALIGNED(align_shift),
        -1, 0);
    if (mmap_base == MAP_FAILED) {
        fprintf(stderr, "sgx_create_enclave: mmap(aligned %d) failed\n", align_shift);
        close(elf_fd);
        return SGX_ERROR_OUT_OF_MEMORY;
    }

    /*
     * Load file content starting from .text into the aligned mapping.
     * .text file offset = LOAD file offset + (.text VMA - LOAD VMA)
     * Only load filesz worth of bytes; rest is bss (already zeroed by MAP_ANONYMOUS).
     */
    uint64_t text_file_off = load_offset + (elf_text_vma - load_vaddr);
    uint64_t text_filesz = load_filesz - (elf_text_vma - load_vaddr);
    if (text_filesz > alloc_size)
        text_filesz = alloc_size;
    lseek(elf_fd, text_file_off, SEEK_SET);
    if (read(elf_fd, mmap_base, text_filesz) != (ssize_t)text_filesz) {
        close(elf_fd);
        munmap(mmap_base, alloc_size);
        return SGX_ERROR_INVALID_ENCLAVE;
    }
    close(elf_fd);

    fprintf(stderr, "sgx_create_enclave: loaded at %p (align=%d, sz=0x%lx, filesz=0x%lx)\n",
            mmap_base, align_shift, (unsigned long)alloc_size, (unsigned long)text_filesz);

    /* Open TEE device */
    int fd = open("/dev/tee", O_RDWR);
    if (fd < 0) {
        fprintf(stderr, "sgx_create_enclave: open(/dev/tee) failed\n");
        munmap(mmap_base, alloc_size);
        return SGX_ERROR_UNEXPECTED;
    }

    /* Create enclave via ioctl */
    struct tee_ioctl_create c;
    memset(&c, 0, sizeof(c));
    c.tic_uaddr = (uintptr_t)mmap_base;
    c.tic_size  = enc_size;
    c.tic_cap_relocs_off  = cap_relocs_off;
    c.tic_cap_relocs_size = cap_relocs_sz;
    c.tic_elf_text_vma    = elf_text_vma;
    c.tic_static_size     = static_size;

    /* Optional per-run PVT slot count via TEE_PVT_SLOTS env var (0/unset =>
     * BBL default max). Lets you test dynamic temporal-slot sizing without
     * rebuilding. */
    const char *pvt_env = getenv("TEE_PVT_SLOTS");
    if (pvt_env != NULL)
        c.tic_pvt_slots = (uint64_t)strtoul(pvt_env, NULL, 0);

    fprintf(stderr, "sgx_create_enclave: ioctl CREATE (uaddr=%p, sz=0x%lx, relocs_off=0x%lx, relocs_sz=0x%lx, text_vma=0x%lx, pvt_slots=%lu)\n",
            mmap_base, (unsigned long)enc_size, (unsigned long)cap_relocs_off,
            (unsigned long)cap_relocs_sz, (unsigned long)elf_text_vma,
            (unsigned long)c.tic_pvt_slots);

    /*
     * SGX_URTS_DUMP_MEASURED=path: write the exact byte stream the HMM hashes
     * for tic_measurement (tee_color.h, TEE_MEASURE_MAGIC): a 64-byte header
     * block, then per measured page a 64-byte block holding its relative VA
     * and the 4096 page bytes as loaded here (before __cap_relocs are
     * processed). `sha256sum path` must equal the measurement printed below,
     * which lets a verifier reproduce it offline from the enclave file alone.
     */
    const char *dump_path = getenv("SGX_URTS_DUMP_MEASURED");
    if (dump_path != NULL) {
        uint64_t npages = alloc_size / 4096;
        uint64_t code_pages = 1 + (static_size + 4095) / 4096;
        if (static_size > alloc_size || code_pages > npages)
            code_pages = npages;
        FILE *df = fopen(dump_path, "wb");
        if (df == NULL) {
            fprintf(stderr, "sgx_create_enclave: cannot write %s\n", dump_path);
        } else {
            uint64_t hdr[8] = { 0, alloc_size, code_pages, cap_relocs_off,
                                cap_relocs_sz, elf_text_vma, static_size, 0 };
            memcpy(&hdr[0], "PRISM-M1", 8);
            fwrite(hdr, 1, sizeof(hdr), df);
            for (uint64_t i = 0; i < code_pages; i++) {
                uint64_t blk[8] = { i * 4096, 0, 0, 0, 0, 0, 0, 0 };
                fwrite(blk, 1, sizeof(blk), df);
                fwrite((char *)mmap_base + i * 4096, 1, 4096, df);
            }
            fclose(df);
            fprintf(stderr, "sgx_create_enclave: measured bytes written to %s "
                    "(%lu header + %lu pages)\n", dump_path, 64UL,
                    (unsigned long)code_pages);
        }
    }

    if (ioctl(fd, TEE_IOCTL_CREATE, &c) < 0) {
        fprintf(stderr, "[sgx_urts.c] sgx_create_enclave: ioctl failed: %s\n", strerror(errno));
        close(fd);
        munmap(mmap_base, alloc_size);
        return SGX_ERROR_UNEXPECTED;
    }

    /* Store state */
    struct enclave_state *es = &__prism_enclaves[slot];
    es->active     = 1;
    es->fd         = fd;
    es->mmap_base  = mmap_base;
    es->mmap_size  = alloc_size;
    es->otype      = c.tic_otype;
#if __has_feature(capabilities)
    es->code_cap   = (void *)c.tic_code_cap;
    es->data_cap   = (void *)c.tic_data_cap;
#endif
    memcpy(es->measurement, c.tic_measurement, TEE_MEASUREMENT_SZ);
    memcpy(es->attest_pubkey, c.tic_attest_pubkey, TEE_ATTEST_KEY_SZ);
    if (dump_path != NULL) {
        fprintf(stderr, "sgx_create_enclave: measurement = ");
        for (int i = 0; i < TEE_MEASUREMENT_SZ; i++)
            fprintf(stderr, "%02x", c.tic_measurement[i]);
        fprintf(stderr, "\n");
    }

    *enclave_id = c.tic_otype;
    return SGX_SUCCESS;
}

sgx_status_t
sgx_destroy_enclave(sgx_enclave_id_t enclave_id)
{
    int slot = find_slot_by_eid(enclave_id);
    if (slot < 0)
        return SGX_ERROR_INVALID_PARAMETER;

    struct enclave_state *es = &__prism_enclaves[slot];

    if (es->fd >= 0)
        close(es->fd);
    if (es->mmap_base && es->mmap_size)
        munmap(es->mmap_base, es->mmap_size);

    memset(es, 0, sizeof(*es));
    return SGX_SUCCESS;
}

sgx_status_t
sgx_ecall(sgx_enclave_id_t eid, void *ecall_args)
{
    int slot = find_slot_by_eid(eid);
    if (slot < 0)
        return SGX_ERROR_INVALID_PARAMETER;

    struct enclave_state *es = &__prism_enclaves[slot];

#if __has_feature(capabilities)
    if (!__builtin_cheri_tag_get(es->code_cap) ||
        !__builtin_cheri_tag_get(es->data_cap))
        return SGX_ERROR_ENCLAVE_LOST;
#endif

    /*
     * ECALL/OCALL loop:
     * The ocall_buf pointer is embedded in the ecall_args struct at offset 16
     * (after ecall_id + retval). The generated ECALL wrapper sets it before
     * calling us. On OCALL, the enclave writes to that buffer and texit with
     * OCALL_MAGIC. We dispatch, then re-enter.
     */
    ocall_buf_t *ocall_buf = NULL;
    if (ecall_args)
        ocall_buf = *(ocall_buf_t **)((char *)ecall_args + 16);

    for (;;) {
        uint64_t ret = tee_cinvoke_ecall(es->code_cap, es->data_cap, ecall_args);

        if (ret == OCALL_MAGIC) {
            __prism_ocalls++;
            if (__ocall_dispatch && ocall_buf)
                __ocall_dispatch(ocall_buf);
            /* Re-enter with the same ecall_args. The trampoline's resume
             * paths ignore ca3, but a re-entry that finds no pending state
             * (e.g. after the HMM cleared the SSA on a fault) dispatches as a
             * first entry and dereferences it. */
        } else if (ret == TEE_INTR_MAGIC) {
            /* The HMM checkpointed the enclave into its SSA and the kernel
             * serviced the interrupt. Re-entering (same caps, same args) makes
             * the trampoline execute the resume gate. Same reasoning as OCALL
             * for keeping ecall_args. */
            __prism_intr_resumes++;
        } else if (ret == TEE_FAULT_MAGIC) {
            /* The enclave took a synchronous CHERI/CAM fault. The HMM
             * (tee_enclave_fault) has already deactivated the CAM entry and
             * scrubbed the register frame, then returned here at the enclave's
             * sentry. This is a terminal, caught memory-safety violation: the
             * enclave is NOT resumed. Report it so the caller can score it
             * (Juliet: "detected"; a real app: enclave crashed). The enclave
             * remains valid for a fresh ECALL (CAM re-activates on re-entry). */
            __prism_faults++;
            __prism_last_fault_cause = __prism_last_a1;
            return SGX_ERROR_ENCLAVE_LOST;
        } else if (ret == 0) {
            return SGX_SUCCESS;
        } else if ((ret >> 48) == 0xDEAD) {
            /* __tee_abort_exit: the enclave called abort(); a1/a0 carry the
             * caller address. Terminal for this ECALL, enclave stays valid. */
            __prism_faults++;
            __prism_last_fault_cause = ret;
            return SGX_ERROR_ENCLAVE_CRASHED;
        } else if (ret < 0x10000) {
            /* Status from the EDL dispatcher: SGX_ERROR_INVALID_FUNCTION for
             * an ECALL id outside the EDL, SGX_ERROR_INVALID_PARAMETER when a
             * marshalling buffer lies inside the enclave. */
            return (sgx_status_t)ret;
        } else {
            return SGX_ERROR_UNEXPECTED;
        }
    }
}
