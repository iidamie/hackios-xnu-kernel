#!/usr/bin/env python3
"""Host regression for Ace 6's integer FairPlay page-decrypt kernel core."""

from pathlib import Path
import re
import shutil
import subprocess
import tempfile


BOARD = Path(__file__).resolve().parent
ROOT = BOARD.parents[1]
DEV = ROOT / "xnu26/files/bsd/dev/ace6"
CORE = DEV / "ace6_fairplay_core.h"
DRIVER = DEV / "ace6_fairplay.c"
PAGER = ROOT / "xnu26/files/osfmk/vm/vm_apple_protect.c"

HARNESS = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ace6_fairplay_core.h"

#define CHECK(x) do { \
    if (!(x)) { \
        fprintf(stderr, "check failed at line %d: %s\n", __LINE__, #x); \
        return 1; \
    } \
} while (0)

struct tracker {
    size_t allocs;
    size_t frees;
    size_t live;
    int zero_on_free;
};

static void *
tracked_alloc(size_t bytes, void *context)
{
    struct tracker *tracker = context;
    void *result = calloc(1u, bytes);
    if (result != NULL) {
        tracker->allocs++;
        tracker->live++;
    }
    return result;
}

static void
tracked_free(void *pointer, size_t bytes, void *context)
{
    struct tracker *tracker = context;
    const uint8_t *data = pointer;
    if (pointer == NULL) {
        return;
    }
    for (size_t i = 0u; i < bytes; i++) {
        if (data[i] != 0u) {
            tracker->zero_on_free = 0;
            break;
        }
    }
    tracker->frees++;
    tracker->live--;
    free(pointer);
}

static int
hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static int
decode_hex(const char *hex, uint8_t *out, size_t bytes)
{
    if (strlen(hex) != bytes * 2u) return 0;
    for (size_t i = 0u; i < bytes; i++) {
        int hi = hex_value(hex[i * 2u]);
        int lo = hex_value(hex[i * 2u + 1u]);
        if (hi < 0 || lo < 0) return 0;
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return 1;
}

static int
test_crypto(void)
{
    uint8_t key[16], plain[64], cipher[64], out[64], rk[176];
    uint8_t digest[32], expected[32];

    CHECK(decode_hex("000102030405060708090a0b0c0d0e0f", key, 16));
    CHECK(decode_hex("00112233445566778899aabbccddeeff", plain, 16));
    CHECK(decode_hex("69c4e0d86a7b0430d8cdb78070b4c55a", expected, 16));
    CHECK(ace6_fp_aes128_ecb_encrypt(key, plain, out) == ACE6_FP_OK);
    CHECK(memcmp(out, expected, 16) == 0);

    CHECK(decode_hex("2b7e151628aed2a6abf7158809cf4f3c", key, 16));
    CHECK(decode_hex("000102030405060708090a0b0c0d0e0f", out, 16));
    CHECK(decode_hex(
        "6bc1bee22e409f96e93d7e117393172a"
        "ae2d8a571e03ac9c9eb76fac45af8e51"
        "30c81c46a35ce411e5fbc1191a0a52ef"
        "f69f2445df4f9b17ad2b417be66c3710", plain, 64));
    CHECK(decode_hex(
        "7649abac8119b246cee98e9b12e9197d"
        "5086cb9b507219ee95db113a917678b2"
        "73bed6b8e3c1743b7116e69e22229516"
        "3ff1caa1681fac09120eca307586e1a7", cipher, 64));
    ace6_fp_aes128_expand_key(key, rk);
    CHECK(ace6_fp_aes128_cbc_decrypt_rk(rk, out, cipher, out, sizeof(out)) ==
        ACE6_FP_OK);
    CHECK(memcmp(out, plain, sizeof(out)) == 0);

    ace6_fp_md5((const uint8_t *)"abc", 3u, digest);
    CHECK(decode_hex("900150983cd24fb0d6963f7d28e17f72", expected, 16));
    CHECK(memcmp(digest, expected, 16) == 0);

    ace6_fp_sha1((const uint8_t *)"abc", 3u, digest);
    CHECK(decode_hex("a9993e364706816aba3e25717850c26c9cd0d89d",
        expected, 20));
    CHECK(memcmp(digest, expected, 20) == 0);

    ace6_fp_sha256((const uint8_t *)"abc", 3u, digest);
    CHECK(decode_hex(
        "ba7816bf8f01cfea414140de5dae2223"
        "b00361a396177a9cb410ff61f20015ad", expected, 32));
    CHECK(memcmp(digest, expected, 32) == 0);
    return 0;
}

static void
make_register_request(struct ace6_fp_reg_req *request,
    const uint8_t work[16])
{
    memset(request, 0, sizeof(*request));
    request->magic = ACE6_FP_ABI_MAGIC;
    request->version = ACE6_FP_ABI_VERSION;
    request->dev = 7u;
    request->ino = 9ULL;
    request->file_size = 0x412349000ULL;
    request->slice_offset = 0x412341000ULL;
    request->cpu_type = ACE6_FP_CPU_TYPE_ARM64;
    request->cpu_subtype = 0x81000002u;
    request->cryptoff = 0x4000u;
    request->cryptsize = 4096u;
    request->page_count = 1u;
    memcpy(request->work16, work, 16u);
    request->records_user_addr = 1ULL;
    request->records_bytes = sizeof(Ace6FpPageRecord);
}

static int
test_registry_and_page_decrypt(void)
{
    static const uint8_t work[16] = {
        0x20,0x21,0x22,0x23,0x24,0x25,0x26,0x27,
        0x28,0x29,0x2a,0x2b,0x2c,0x2d,0x2e,0x2f
    };
    static const uint8_t wrapped[16] = {
        0xa0,0xa1,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,
        0xa8,0xa9,0xaa,0xab,0xac,0xad,0xae,0xaf
    };
    static const uint8_t iv[16] = {
        0x50,0x51,0x52,0x53,0x54,0x55,0x56,0x57,
        0x58,0x59,0x5a,0x5b,0x5c,0x5d,0x5e,0x5f
    };
    uint8_t expected_key[16], page_key[16], rk[176];
    struct tracker tracker = { .zero_on_free = 1 };
    Ace6FpMemOps mem_ops = { tracked_alloc, tracked_free, &tracker };
    Ace6FpLockOps lock_ops = { 0 };
    Ace6FpRegistry registry;
    struct ace6_fp_reg_req request, changed, invalid;
    struct ace6_fp_unreg_req unregister;
    Ace6FpPageRecord record;
    Ace6FpStats stats;
    Ace6FpPageSnapshot snapshot;
    uint64_t handle = 0u, replacement_handle = 0u;
    uint8_t ciphertext[4096], plaintext[4096], decrypted[4096], block[16];
    uint8_t previous[16];
    const uint64_t page_offset = 0x412345000ULL;

    CHECK(test_crypto() == 0);
    CHECK(ace6_fp_registry_init(&registry, &mem_ops, &lock_ops) == ACE6_FP_OK);
    ace6_fp_registry_get_stats(&registry, &stats);
    CHECK(stats.reg_count == 0u && tracker.live == 0u);

    memcpy(record.wrapped16, wrapped, 16u);
    memcpy(record.page_iv, iv, 16u);
    make_register_request(&request, work);

    invalid = request;
    invalid.reserved0 = 1u;
    CHECK(ace6_fp_registry_register_req(&registry, &invalid, &record, NULL) ==
        ACE6_FP_ERR_INVAL);
    CHECK(tracker.allocs == 0u && tracker.live == 0u);

    CHECK(ace6_fp_registry_register_req(&registry, &request, &record, &handle) ==
        ACE6_FP_OK);
    CHECK(handle != 0u && tracker.live == 2u);
    CHECK(ace6_fp_registry_register_req(&registry, &request, &record, &replacement_handle) ==
        ACE6_FP_OK);
    CHECK(replacement_handle == handle && tracker.live == 2u);
    ace6_fp_registry_get_stats(&registry, &stats);
    CHECK(stats.idempotent_hits == 1u && stats.reg_count == 1u);

    changed = request;
    changed.work16[0] ^= 1u;
    CHECK(ace6_fp_registry_register_req(&registry, &changed, &record, &replacement_handle) ==
        ACE6_FP_ERR_EXISTS);
    CHECK(tracker.live == 2u && tracker.zero_on_free);
    ace6_fp_registry_get_stats(&registry, &stats);
    CHECK(stats.reg_count == 1u && stats.idempotent_hits == 1u);

    CHECK(ace6_fp_registry_lookup_handle(&registry, 7, 0, 9u,
        request.file_size, ACE6_FP_CPU_TYPE_ARM64, 0x81000002u) == handle);
    CHECK(ace6_fp_registry_lookup_handle(&registry, 7, 0, 9u,
        request.file_size, ACE6_FP_CPU_TYPE_ARM64, 0x80000002u) == handle);
    CHECK(ace6_fp_registry_lookup_handle(&registry, 7, 0, 9u,
        request.file_size, ACE6_FP_CPU_TYPE_ARM64, 0x01000003u) == 0u);
    CHECK(ace6_fp_registry_lookup_handle(&registry, 7, 0, 9u,
        request.file_size + 1u, ACE6_FP_CPU_TYPE_ARM64, 0x81000002u) == 0u);

    CHECK(ace6_fp_derive_page_key(wrapped, page_offset, work, page_key) == ACE6_FP_OK);
    CHECK(decode_hex("d5d31c753a80502fffdc191f25cb7b2c",
        expected_key, 16));
    CHECK(memcmp(page_key, expected_key, 16) == 0);

    for (size_t i = 0u; i < sizeof(plaintext); i++) {
        plaintext[i] = (uint8_t)i;
    }
    ace6_fp_aes128_expand_key(page_key, rk);
    memcpy(previous, iv, 16u);
    for (size_t offset = 0u; offset < sizeof(ciphertext); offset += 16u) {
        for (size_t i = 0u; i < 16u; i++) {
            block[i] = (uint8_t)(plaintext[offset + i] ^ previous[i]);
        }
        CHECK(ace6_fp_aes128_ecb_encrypt(page_key, block, ciphertext + offset) ==
            ACE6_FP_OK);
        memcpy(previous, ciphertext + offset, 16u);
    }

    CHECK(ace6_fp_snapshot_page(&registry, handle, page_offset, &snapshot) ==
        ACE6_FP_OK);
    memset(decrypted, 0, sizeof(decrypted));
    CHECK(ace6_fp_decrypt_page_with_snap_and_wipe(
        &snapshot, ciphertext, decrypted, &registry.stats) == ACE6_FP_OK);
    CHECK(memcmp(decrypted, plaintext, sizeof(plaintext)) == 0);

    memcpy(decrypted, ciphertext, sizeof(ciphertext));
    CHECK(ace6_fp_snapshot_page(&registry, handle, page_offset, &snapshot) ==
        ACE6_FP_OK);
    CHECK(ace6_fp_decrypt_page_with_snap_and_wipe(
        &snapshot, decrypted, decrypted, &registry.stats) == ACE6_FP_OK);
    CHECK(memcmp(decrypted, plaintext, sizeof(plaintext)) == 0);

    CHECK(ace6_fp_snapshot_page(&registry, handle,
        page_offset + ACE6_FP_PAGE_SIZE, &snapshot) == ACE6_FP_ERR_BOUNDS);

    changed.flags = ACE6_FP_FLAG_REPLACE;
    CHECK(ace6_fp_registry_register_req(&registry, &changed, &record,
        &replacement_handle) == ACE6_FP_OK);
    CHECK(replacement_handle != 0u && replacement_handle != handle);
    CHECK(ace6_fp_snapshot_page(&registry, handle, page_offset, &snapshot) ==
        ACE6_FP_ERR_STALE);

    memset(&unregister, 0, sizeof(unregister));
    unregister.magic = ACE6_FP_ABI_MAGIC;
    unregister.version = ACE6_FP_ABI_VERSION;
    unregister.dev = 7u;
    unregister.ino = 9u;
    CHECK(ace6_fp_registry_unregister_req(&registry, &unregister, NULL) ==
        ACE6_FP_OK);
    CHECK(ace6_fp_registry_unregister_req(&registry, &unregister, NULL) ==
        ACE6_FP_ERR_NOT_FOUND);
    ace6_fp_registry_destroy(&registry);
    CHECK(tracker.live == 0u && tracker.allocs == tracker.frees);
    CHECK(tracker.zero_on_free);
    ace6_fp_registry_get_stats(&registry, &stats);
    CHECK(stats.reg_count == 0u && stats.total_pages == 0u &&
        stats.total_record_bytes == 0u);
    return 0;
}

int
main(void)
{
    if (test_registry_and_page_decrypt() != 0) {
        return 1;
    }
    printf("Ace 6 FairPlay core: known crypto vectors, on-demand page decryption, "
           "idempotence, replacement, bounds and secret wipe PASS\n");
    return 0;
}
'''


def compilers():
    result = []
    seen = set()
    for name in ("clang", "clang-20", "gcc"):
        path = shutil.which(name)
        if path is None:
            continue
        resolved = str(Path(path).resolve())
        if resolved not in seen:
            result.append(path)
            seen.add(resolved)
    if not result:
        raise SystemExit("No C compiler found for FairPlay host regression")
    return result


def check_sources():
    driver = DRIVER.read_text(encoding="utf-8")
    pager = PAGER.read_text(encoding="utf-8")
    core = "\n".join(path.read_text(encoding="utf-8") for path in (
        CORE, DEV / "ace6_fairplay_core_types.h",
        DEV / "ace6_fairplay_core_crypto.h",
        DEV / "ace6_fairplay_core_registry.h",
        DEV / "ace6_fairplay_core_ops.h"))
    assert 'text_crypter_create_hook_set(ace6_fp_text_crypter_create)' in driver
    assert 'UID_ROOT, GID_WHEEL, 0600' in driver
    assert 'strcmp(id, "com.apple.unfree")' in driver
    assert ('retval = (ret == KERN_MEMORY_ERROR) ? KERN_MEMORY_ERROR : '
            'KERN_ABORTED;') in pager
    assert pager.count("retval = (ret == KERN_MEMORY_ERROR)") == 1
    assert not re.search(r"\b(?:float|double|long double)\b", core)


def main():
    check_sources()
    found = compilers()
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        source = work / "fairplay-core-host.c"
        source.write_text(HARNESS, encoding="utf-8")
        for compiler in found:
            output = work / ("fairplay-" + Path(compiler).name)
            command = [
                compiler, "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                "-fno-omit-frame-pointer", f"-I{DEV}", str(source), "-o", str(output),
            ]
            subprocess.run(command, check=True)
            print(f"running {compiler} ASan+UBSan host regression")
            subprocess.run([str(output)], check=True)

        clang = shutil.which("clang") or shutil.which("clang-20")
        if clang:
            smoke = work / "kernel-header-smoke.c"
            smoke.write_text(
                '#include "ace6_fairplay_core.h"\n'
                'Ace6FpRegistry ace6_fp_header_smoke_registry;\n', encoding="utf-8")
            subprocess.run([
                clang, "-std=c11", "-Wall", "-Wextra", "-Werror",
                "-ffreestanding", "-mgeneral-regs-only", "-DKERNEL",
                "-DACE6_FP_NO_STDLIB", "-DACE6_FP_NO_IOCCOM",
                f"-I{DEV}", "-c", str(smoke), "-o", str(work / "smoke.o"),
            ], check=True)
    print("FairPlay kernel core static checks and host regressions passed")


if __name__ == "__main__":
    main()
