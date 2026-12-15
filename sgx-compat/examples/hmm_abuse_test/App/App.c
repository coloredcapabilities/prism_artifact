/*
 * App.c — HMM/kernel robustness test for /dev/tee ioctls.
 *
 * Tests that malformed parameters to TEE_IOCTL_CREATE and TEE_IOCTL_GEN_ATT
 * are rejected cleanly by the kernel/firmware without crashing the kernel.
 * Finally verifies that a valid enclave still works after all the abuse.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/ioccom.h>
#include "sgx_urts.h"
#include "sgx_error.h"
#include "Enclave_u.h"
#include "ecall_table.h"

/* ---- tee_ioctl interface (inline to avoid kernel header dependency) ---- */

#define TEE_MEASUREMENT_SZ 32
#define TEE_ATTEST_SIG_SZ  64
#define TEE_ATTEST_KEY_SZ  32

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
    uint64_t  tic_pvt_slots;
};

struct tee_att_report {
    uint64_t tar_otype;
    uint8_t  tar_attest_chal[TEE_MEASUREMENT_SZ];
    uint8_t  tar_measurement[TEE_MEASUREMENT_SZ];
    uint8_t  tar_bbl_measurement[TEE_MEASUREMENT_SZ];
    uint8_t  tar_attest_sig[TEE_ATTEST_SIG_SZ];
};

#define TEE_IOC_MAGIC     'T'
#define TEE_IOCTL_CREATE  _IOWR(TEE_IOC_MAGIC, 0, struct tee_ioctl_create)
#define TEE_IOCTL_GEN_ATT _IOWR(TEE_IOC_MAGIC, 1, struct tee_att_report)

/* ---- cap_relocs entry structure ---- */

struct cap_reloc {
    uint64_t cap_location;
    uint64_t cap_base;
    uint64_t cap_offset;
    uint64_t cap_length;
    uint64_t perms;
};

/* ---- helpers ---- */

void print_message(const char *str)
{
    printf("[enclave] %s\n", str);
}

static void *
read_enclave_file(const char *path, size_t *out_size)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "read_enclave_file: open(%s) failed: %s\n", path, strerror(errno));
        return NULL;
    }

    off_t sz = lseek(fd, 0, SEEK_END);
    if (sz < 0) {
        close(fd);
        return NULL;
    }
    lseek(fd, 0, SEEK_SET);

    void *buf = malloc(sz);
    if (!buf) {
        close(fd);
        return NULL;
    }

    if (read(fd, buf, sz) != sz) {
        free(buf);
        close(fd);
        return NULL;
    }

    close(fd);
    *out_size = sz;
    return buf;
}

/* ---- test case helpers ---- */

static int test_pass_count = 0;
static int test_fail_count = 0;

#define TEST_EXPECT_FAIL(n, desc) \
    do { \
        printf("[%d] %s\n", n, desc); \
    } while (0)

#define TEST_EXPECT_SUCCESS(n, desc) \
    do { \
        printf("[%d] %s\n", n, desc); \
    } while (0)

#define TEST_PASS(...) \
    do { \
        printf("    -> "); \
        printf(__VA_ARGS__); \
        printf(" : PASS\n"); \
        test_pass_count++; \
    } while (0)

#define TEST_FAIL(...) \
    do { \
        printf("    -> "); \
        printf(__VA_ARGS__); \
        printf(" : FAIL\n"); \
        test_fail_count++; \
    } while (0)

/* ---- raw ioctl test cases ---- */

static void
test_case_1_bad_size(const char *enclave_path)
{
    TEST_EXPECT_FAIL(1, "size not a page multiple (3 pages + 1 byte) -> expect failure");

    int fd = open("/dev/tee", O_RDWR);
    if (fd < 0) {
        TEST_FAIL("cannot open /dev/tee");
        return;
    }

    /* Mmap a 1 MiB region but describe it with a size that is not a page
     * multiple. (A page multiple that is not a power of two, e.g. 3 pages, is
     * legal: the kernel rounds it up to the next power of two.) */
    size_t alloc_size = 1 << 20;
    void *mem = mmap(NULL, alloc_size, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_ALIGNED(20), -1, 0);
    if (mem == MAP_FAILED) {
        close(fd);
        TEST_FAIL("mmap failed");
        return;
    }

    /* Read enclave file into the mapping */
    size_t file_size;
    void *file_data = read_enclave_file(enclave_path, &file_size);
    if (!file_data) {
        munmap(mem, alloc_size);
        close(fd);
        TEST_FAIL("cannot read enclave file");
        return;
    }
    memcpy(mem, file_data, file_size < alloc_size ? file_size : alloc_size);
    free(file_data);

    struct tee_ioctl_create c;
    memset(&c, 0, sizeof(c));
    c.tic_uaddr = (uintptr_t)mem;
    c.tic_size = 3 * 4096 + 1;  /* not page-aligned -> EINVAL */
    c.tic_elf_text_vma = 0x1000;
    c.tic_static_size = 0x1000;

    int ret = ioctl(fd, TEE_IOCTL_CREATE, &c);
    int err = errno;

    munmap(mem, alloc_size);
    close(fd);

    if (ret < 0) {
        TEST_PASS("ioctl failed (errno=%d, %s)", err, strerror(err));
    } else {
        TEST_FAIL("ioctl succeeded unexpectedly");
    }
}

static void
test_case_2_too_small(const char *enclave_path)
{
    TEST_EXPECT_FAIL(2, "enclave too small (2 pages) -> expect failure");

    int fd = open("/dev/tee", O_RDWR);
    if (fd < 0) {
        TEST_FAIL("cannot open /dev/tee");
        return;
    }

    /* 2 pages = 8192 bytes, power of 2, but too small for firmware */
    size_t alloc_size = 2 * 4096;
    void *mem = mmap(NULL, alloc_size, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_ALIGNED(13), -1, 0);
    if (mem == MAP_FAILED) {
        close(fd);
        TEST_FAIL("mmap failed");
        return;
    }

    size_t file_size;
    void *file_data = read_enclave_file(enclave_path, &file_size);
    if (file_data) {
        memcpy(mem, file_data, file_size < alloc_size ? file_size : alloc_size);
        free(file_data);
    }

    struct tee_ioctl_create c;
    memset(&c, 0, sizeof(c));
    c.tic_uaddr = (uintptr_t)mem;
    c.tic_size = alloc_size;
    c.tic_elf_text_vma = 0x1000;
    c.tic_static_size = 0x1000;

    int ret = ioctl(fd, TEE_IOCTL_CREATE, &c);
    int err = errno;

    munmap(mem, alloc_size);
    close(fd);

    if (ret < 0) {
        TEST_PASS("ioctl failed (errno=%d, %s)", err, strerror(err));
    } else {
        TEST_FAIL("ioctl succeeded unexpectedly (otype=%lu)", (unsigned long)c.tic_otype);
    }
}

static void
test_case_3_relocs_size_bad(const char *enclave_path)
{
    TEST_EXPECT_FAIL(3, "cap_relocs_size not multiple of 40 -> expect failure");

    int fd = open("/dev/tee", O_RDWR);
    if (fd < 0) {
        TEST_FAIL("cannot open /dev/tee");
        return;
    }

    size_t alloc_size = 1 << 20;
    void *mem = mmap(NULL, alloc_size, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_ALIGNED(20), -1, 0);
    if (mem == MAP_FAILED) {
        close(fd);
        TEST_FAIL("mmap failed");
        return;
    }

    size_t file_size;
    void *file_data = read_enclave_file(enclave_path, &file_size);
    if (file_data) {
        memcpy(mem, file_data, file_size < alloc_size ? file_size : alloc_size);
        free(file_data);
    }

    struct tee_ioctl_create c;
    memset(&c, 0, sizeof(c));
    c.tic_uaddr = (uintptr_t)mem;
    c.tic_size = alloc_size;
    c.tic_elf_text_vma = 0x1000;
    c.tic_static_size = 0x4000;
    c.tic_cap_relocs_off = 0x3000;
    c.tic_cap_relocs_size = 42;  /* Not multiple of 40 */

    int ret = ioctl(fd, TEE_IOCTL_CREATE, &c);
    int err = errno;

    munmap(mem, alloc_size);
    close(fd);

    if (ret < 0) {
        TEST_PASS("ioctl failed (errno=%d, %s)", err, strerror(err));
    } else {
        TEST_FAIL("ioctl succeeded unexpectedly");
    }
}

static void
test_case_4_relocs_outside_measured(const char *enclave_path)
{
    TEST_EXPECT_FAIL(4, "relocs table outside measured code pages -> expect failure");

    int fd = open("/dev/tee", O_RDWR);
    if (fd < 0) {
        TEST_FAIL("cannot open /dev/tee");
        return;
    }

    size_t alloc_size = 1 << 20;
    void *mem = mmap(NULL, alloc_size, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_ALIGNED(20), -1, 0);
    if (mem == MAP_FAILED) {
        close(fd);
        TEST_FAIL("mmap failed");
        return;
    }

    size_t file_size;
    void *file_data = read_enclave_file(enclave_path, &file_size);
    if (file_data) {
        memcpy(mem, file_data, file_size < alloc_size ? file_size : alloc_size);
        free(file_data);
    }

    struct tee_ioctl_create c;
    memset(&c, 0, sizeof(c));
    c.tic_uaddr = (uintptr_t)mem;
    c.tic_size = alloc_size;
    c.tic_elf_text_vma = 0x1000;
    c.tic_static_size = 0x1000;  /* Only 1 page measured */
    c.tic_cap_relocs_off = 0x80000;  /* Far outside the measured region */
    c.tic_cap_relocs_size = 40;

    int ret = ioctl(fd, TEE_IOCTL_CREATE, &c);
    int err = errno;

    munmap(mem, alloc_size);
    close(fd);

    if (ret < 0) {
        TEST_PASS("ioctl failed (errno=%d, %s)", err, strerror(err));
    } else {
        TEST_FAIL("ioctl succeeded unexpectedly");
    }
}

static void
test_case_5_relocs_dest_outside(const char *enclave_path)
{
    TEST_EXPECT_FAIL(5, "relocs entry destination outside region -> expect failure");

    int fd = open("/dev/tee", O_RDWR);
    if (fd < 0) {
        TEST_FAIL("cannot open /dev/tee");
        return;
    }

    size_t alloc_size = 1 << 20;
    void *mem = mmap(NULL, alloc_size, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_ALIGNED(20), -1, 0);
    if (mem == MAP_FAILED) {
        close(fd);
        TEST_FAIL("mmap failed");
        return;
    }

    size_t file_size;
    void *file_data = read_enclave_file(enclave_path, &file_size);
    if (file_data) {
        memcpy(mem, file_data, file_size < alloc_size ? file_size : alloc_size);
        free(file_data);
    }

    uint64_t elf_text_vma = 0x1000;
    struct cap_reloc *reloc = (struct cap_reloc *)((char *)mem + 0x3000);
    reloc->cap_location = elf_text_vma + 0x200000;  /* Destination way outside */
    reloc->cap_base = elf_text_vma;
    reloc->cap_offset = 0;
    reloc->cap_length = 16;
    reloc->perms = 0;

    struct tee_ioctl_create c;
    memset(&c, 0, sizeof(c));
    c.tic_uaddr = (uintptr_t)mem;
    c.tic_size = alloc_size;
    c.tic_elf_text_vma = elf_text_vma;
    c.tic_static_size = 0x4000;
    c.tic_cap_relocs_off = 0x3000;
    c.tic_cap_relocs_size = 40;

    int ret = ioctl(fd, TEE_IOCTL_CREATE, &c);
    int err = errno;

    munmap(mem, alloc_size);
    close(fd);

    if (ret < 0) {
        TEST_PASS("ioctl failed (errno=%d, %s)", err, strerror(err));
    } else {
        TEST_FAIL("ioctl succeeded unexpectedly");
    }
}

static void
test_case_6_relocs_target_oob(const char *enclave_path)
{
    TEST_EXPECT_FAIL(6, "relocs entry target out of bounds -> expect failure");

    int fd = open("/dev/tee", O_RDWR);
    if (fd < 0) {
        TEST_FAIL("cannot open /dev/tee");
        return;
    }

    size_t alloc_size = 1 << 20;
    void *mem = mmap(NULL, alloc_size, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_ALIGNED(20), -1, 0);
    if (mem == MAP_FAILED) {
        close(fd);
        TEST_FAIL("mmap failed");
        return;
    }

    size_t file_size;
    void *file_data = read_enclave_file(enclave_path, &file_size);
    if (file_data) {
        memcpy(mem, file_data, file_size < alloc_size ? file_size : alloc_size);
        free(file_data);
    }

    uint64_t elf_text_vma = 0x1000;
    struct cap_reloc *reloc = (struct cap_reloc *)((char *)mem + 0x3000);
    reloc->cap_location = elf_text_vma + 0x3100;  /* Within static_size */
    reloc->cap_base = elf_text_vma + 0x100000;    /* Target base outside */
    reloc->cap_offset = 0;
    reloc->cap_length = 0x100000;
    reloc->perms = 0;

    struct tee_ioctl_create c;
    memset(&c, 0, sizeof(c));
    c.tic_uaddr = (uintptr_t)mem;
    c.tic_size = alloc_size;
    c.tic_elf_text_vma = elf_text_vma;
    c.tic_static_size = 0x4000;
    c.tic_cap_relocs_off = 0x3000;
    c.tic_cap_relocs_size = 40;

    int ret = ioctl(fd, TEE_IOCTL_CREATE, &c);
    int err = errno;

    munmap(mem, alloc_size);
    close(fd);

    if (ret < 0) {
        TEST_PASS("ioctl failed (errno=%d, %s)", err, strerror(err));
    } else {
        TEST_FAIL("ioctl succeeded unexpectedly");
    }
}

static void
test_case_7_relocs_misaligned(const char *enclave_path)
{
    TEST_EXPECT_FAIL(7, "relocs destination not 16-byte aligned -> expect failure");

    int fd = open("/dev/tee", O_RDWR);
    if (fd < 0) {
        TEST_FAIL("cannot open /dev/tee");
        return;
    }

    size_t alloc_size = 1 << 20;
    void *mem = mmap(NULL, alloc_size, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_ALIGNED(20), -1, 0);
    if (mem == MAP_FAILED) {
        close(fd);
        TEST_FAIL("mmap failed");
        return;
    }

    size_t file_size;
    void *file_data = read_enclave_file(enclave_path, &file_size);
    if (file_data) {
        memcpy(mem, file_data, file_size < alloc_size ? file_size : alloc_size);
        free(file_data);
    }

    uint64_t elf_text_vma = 0x1000;
    struct cap_reloc *reloc = (struct cap_reloc *)((char *)mem + 0x3000);
    reloc->cap_location = elf_text_vma + 0x3108;  /* Not 16-byte aligned */
    reloc->cap_base = elf_text_vma;
    reloc->cap_offset = 0;
    reloc->cap_length = 16;
    reloc->perms = 0;

    struct tee_ioctl_create c;
    memset(&c, 0, sizeof(c));
    c.tic_uaddr = (uintptr_t)mem;
    c.tic_size = alloc_size;
    c.tic_elf_text_vma = elf_text_vma;
    c.tic_static_size = 0x4000;
    c.tic_cap_relocs_off = 0x3000;
    c.tic_cap_relocs_size = 40;

    int ret = ioctl(fd, TEE_IOCTL_CREATE, &c);
    int err = errno;

    munmap(mem, alloc_size);
    close(fd);

    if (ret < 0) {
        TEST_PASS("ioctl failed (errno=%d, %s)", err, strerror(err));
    } else {
        TEST_FAIL("ioctl succeeded unexpectedly");
    }
}

static void
test_case_8_huge_static_size(const char *enclave_path)
{
    TEST_EXPECT_FAIL(8, "tic_static_size = ~0ULL (huge) -> expect handled gracefully");

    int fd = open("/dev/tee", O_RDWR);
    if (fd < 0) {
        TEST_FAIL("cannot open /dev/tee");
        return;
    }

    size_t alloc_size = 1 << 20;
    void *mem = mmap(NULL, alloc_size, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_ALIGNED(20), -1, 0);
    if (mem == MAP_FAILED) {
        close(fd);
        TEST_FAIL("mmap failed");
        return;
    }

    size_t file_size;
    void *file_data = read_enclave_file(enclave_path, &file_size);
    if (file_data) {
        memcpy(mem, file_data, file_size < alloc_size ? file_size : alloc_size);
        free(file_data);
    }

    struct tee_ioctl_create c;
    memset(&c, 0, sizeof(c));
    c.tic_uaddr = (uintptr_t)mem;
    c.tic_size = alloc_size;
    c.tic_elf_text_vma = 0x1000;
    c.tic_static_size = ~0ULL;  /* Huge value */

    int ret = ioctl(fd, TEE_IOCTL_CREATE, &c);
    int err = errno;

    munmap(mem, alloc_size);
    close(fd);

    if (ret < 0) {
        TEST_PASS("ioctl failed (errno=%d, %s)", err, strerror(err));
    } else {
        printf("    -> ioctl succeeded (otype=%lu), kernel survived : PASS\n", (unsigned long)c.tic_otype);
        test_pass_count++;
    }
}

static void
test_case_9_gen_att_abuse(const char *enclave_path)
{
    TEST_EXPECT_FAIL(9, "GEN_ATT abuse cases");

    /* 9a: GEN_ATT on fresh fd with no enclave */
    printf("    [9a] GEN_ATT on fresh fd (no enclave) with otype 0 -> expect failure\n");
    int fd = open("/dev/tee", O_RDWR);
    if (fd < 0) {
        TEST_FAIL("cannot open /dev/tee");
        return;
    }

    struct tee_att_report tar;
    memset(&tar, 0, sizeof(tar));
    tar.tar_otype = 0;
    int ret = ioctl(fd, TEE_IOCTL_GEN_ATT, &tar);
    int err = errno;
    close(fd);

    if (ret < 0) {
        printf("        -> failed (errno=%d, %s) : PASS\n", err, strerror(err));
        test_pass_count++;
    } else {
        printf("        -> succeeded unexpectedly : FAIL\n");
        test_fail_count++;
    }

    /* 9b: Create a valid enclave, get its fd/otype, then test GEN_ATT with wrong otypes */
    printf("    [9b] Create valid enclave via sgx_create_enclave\n");
    sgx_enclave_id_t eid;
    sgx_launch_token_t token = {0};
    int updated = 0;
    sgx_status_t st = sgx_create_enclave(enclave_path, 0, &token, &updated, &eid, NULL);
    if (st != SGX_SUCCESS) {
        printf("        -> sgx_create_enclave failed: %d : FAIL\n", st);
        test_fail_count++;
        return;
    }

    /* Find the enclave state to get fd */
    struct enclave_state *es = NULL;
    for (int i = 0; i < MAX_ENCLAVES; i++) {
        if (__prism_enclaves[i].active && __prism_enclaves[i].otype == eid) {
            es = &__prism_enclaves[i];
            break;
        }
    }
    if (!es) {
        printf("        -> cannot find enclave state : FAIL\n");
        test_fail_count++;
        sgx_destroy_enclave(eid);
        return;
    }

    printf("        -> enclave created (eid=%lu, fd=%d)\n", (unsigned long)eid, es->fd);

    /* 9c: GEN_ATT with wrong otype */
    printf("    [9c] GEN_ATT with wrong otype (otype ^ (1<<15)) -> expect failure\n");
    memset(&tar, 0, sizeof(tar));
    tar.tar_otype = eid ^ (1ULL << 15);
    ret = ioctl(es->fd, TEE_IOCTL_GEN_ATT, &tar);
    err = errno;
    if (ret < 0) {
        printf("        -> failed (errno=%d, %s) : PASS\n", err, strerror(err));
        test_pass_count++;
    } else {
        printf("        -> succeeded unexpectedly : FAIL\n");
        test_fail_count++;
    }

    /* 9d: GEN_ATT with wrong otype (otype + 1) */
    printf("    [9d] GEN_ATT with wrong otype (otype + 1) -> expect failure\n");
    memset(&tar, 0, sizeof(tar));
    tar.tar_otype = eid + 1;
    ret = ioctl(es->fd, TEE_IOCTL_GEN_ATT, &tar);
    err = errno;
    if (ret < 0) {
        printf("        -> failed (errno=%d, %s) : PASS\n", err, strerror(err));
        test_pass_count++;
    } else {
        printf("        -> succeeded unexpectedly : FAIL\n");
        test_fail_count++;
    }

    /* 9e: GEN_ATT with correct otype -> should succeed */
    printf("    [9e] GEN_ATT with correct otype -> expect success\n");
    memset(&tar, 0, sizeof(tar));
    tar.tar_otype = eid;
    ret = ioctl(es->fd, TEE_IOCTL_GEN_ATT, &tar);
    err = errno;
    if (ret == 0) {
        /* Check signature is not all zeros */
        int all_zero = 1;
        for (int i = 0; i < TEE_ATTEST_SIG_SZ; i++) {
            if (tar.tar_attest_sig[i] != 0) {
                all_zero = 0;
                break;
            }
        }
        if (!all_zero) {
            printf("        -> succeeded, signature non-zero : PASS\n");
            test_pass_count++;
        } else {
            printf("        -> succeeded but signature all zeros : FAIL\n");
            test_fail_count++;
        }
    } else {
        printf("        -> failed (errno=%d, %s) : FAIL\n", err, strerror(err));
        test_fail_count++;
    }

    /* Clean up this enclave */
    sgx_destroy_enclave(eid);
}

static void
test_case_10_double_create(const char *enclave_path)
{
    TEST_EXPECT_FAIL(10, "Double create on same fd -> expect EBUSY");

    /* Create a valid enclave */
    sgx_enclave_id_t eid;
    sgx_launch_token_t token = {0};
    int updated = 0;
    sgx_status_t st = sgx_create_enclave(enclave_path, 0, &token, &updated, &eid, NULL);
    if (st != SGX_SUCCESS) {
        TEST_FAIL("sgx_create_enclave failed: %d", st);
        return;
    }

    /* Find the enclave state to get fd */
    struct enclave_state *es = NULL;
    for (int i = 0; i < MAX_ENCLAVES; i++) {
        if (__prism_enclaves[i].active && __prism_enclaves[i].otype == eid) {
            es = &__prism_enclaves[i];
            break;
        }
    }
    if (!es) {
        TEST_FAIL("cannot find enclave state");
        sgx_destroy_enclave(eid);
        return;
    }

    /* Try to create another enclave on the same fd */
    size_t alloc_size = 1 << 20;
    void *mem = mmap(NULL, alloc_size, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_ALIGNED(20), -1, 0);
    if (mem == MAP_FAILED) {
        sgx_destroy_enclave(eid);
        TEST_FAIL("mmap failed");
        return;
    }

    size_t file_size;
    void *file_data = read_enclave_file(enclave_path, &file_size);
    if (file_data) {
        memcpy(mem, file_data, file_size < alloc_size ? file_size : alloc_size);
        free(file_data);
    }

    struct tee_ioctl_create c;
    memset(&c, 0, sizeof(c));
    c.tic_uaddr = (uintptr_t)mem;
    c.tic_size = alloc_size;
    c.tic_elf_text_vma = 0x1000;
    c.tic_static_size = 0x4000;

    int ret = ioctl(es->fd, TEE_IOCTL_CREATE, &c);
    int err = errno;

    munmap(mem, alloc_size);
    sgx_destroy_enclave(eid);

    if (ret < 0 && err == EBUSY) {
        TEST_PASS("ioctl failed with EBUSY (errno=%d, %s)", err, strerror(err));
    } else if (ret < 0) {
        TEST_PASS("ioctl failed (errno=%d, %s)", err, strerror(err));
    } else {
        TEST_FAIL("ioctl succeeded unexpectedly");
    }
}

static void
test_case_11_valid_enclave(const char *enclave_path)
{
    TEST_EXPECT_SUCCESS(11, "Create valid enclave and call ecall_benign -> expect SGX_SUCCESS");

    sgx_enclave_id_t eid;
    sgx_launch_token_t token = {0};
    int updated = 0;
    sgx_status_t st = sgx_create_enclave(enclave_path, 0, &token, &updated, &eid, NULL);
    if (st != SGX_SUCCESS) {
        TEST_FAIL("sgx_create_enclave failed: %d", st);
        return;
    }

    st = ecall_benign(eid);
    if (st != SGX_SUCCESS) {
        TEST_FAIL("ecall_benign failed: %d", st);
        sgx_destroy_enclave(eid);
        return;
    }

    sgx_destroy_enclave(eid);
    TEST_PASS("enclave created, ecall succeeded, enclave destroyed");
}

/* ---- main ---- */

int main(int argc, char *argv[])
{
    setvbuf(stdout, NULL, _IOLBF, 0);   /* keep stdout ordered with stderr in logs */
    const char *enclave_path = (argc > 1) ? argv[1] : "./abuse_enclave.so";

    printf("=== HMM/kernel robustness test for /dev/tee ===\n");
    printf("Enclave: %s\n\n", enclave_path);

    test_case_1_bad_size(enclave_path);
    test_case_2_too_small(enclave_path);
    test_case_3_relocs_size_bad(enclave_path);
    test_case_4_relocs_outside_measured(enclave_path);
    test_case_5_relocs_dest_outside(enclave_path);
    test_case_6_relocs_target_oob(enclave_path);
    test_case_7_relocs_misaligned(enclave_path);
    test_case_8_huge_static_size(enclave_path);
    test_case_9_gen_att_abuse(enclave_path);
    test_case_10_double_create(enclave_path);
    test_case_11_valid_enclave(enclave_path);

    printf("\n");
    if (test_fail_count == 0) {
        printf("=== ALL PASS ===\n");
        return 0;
    } else {
        printf("=== FAILURE === (%d passed, %d failed)\n", test_pass_count, test_fail_count);
        return 1;
    }
}
