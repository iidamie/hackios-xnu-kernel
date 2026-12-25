/* SPDX-License-Identifier: MIT */
/* Host regression for the actual FastRPC invoke codec and PLQ110 registry backend. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ACE6_FASTRPC_SLOT_BYTES 0x20000u
#define Z_WAITOK 0u
#define Z_ZERO 1u
#define say(...) do { if (0) printf(__VA_ARGS__); } while (0)
#define kalloc_data(bytes, flags) (((flags) & Z_ZERO) ? calloc(1, (bytes)) : malloc(bytes))
#define kfree_data(ptr, bytes) do { (void)(bytes); free(ptr); } while (0)

static size_t
fixture_strlcpy(char *out, const char *in, size_t capacity)
{
	size_t len = strlen(in);
	if (capacity) {
		size_t copy = len < capacity ? len : capacity - 1;
		memcpy(out, in, copy);
		out[copy] = 0;
	}
	return len;
}

#define strlcpy fixture_strlcpy

static char *
strnstr(const char *haystack, const char *needle, size_t size)
{
	char *hit = strstr(haystack, needle);
	return hit && (size_t)(hit - haystack) + strlen(needle) <= size ? hit : NULL;
}

static void frpc_cache(uint64_t va, uint32_t bytes, bool publish)
{
	(void)va;
	(void)bytes;
	(void)publish;
}

#include "../../xnu26/files/bsd/dev/ace6/adsp/fastrpc/ace6_fastrpc_rpc.inc"
#define ACE6_SSC_RFS_HOST_TEST
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#include "../../xnu26/files/bsd/dev/ace6/adsp/rfs/ace6_ssc_rfs.inc"

static void
test_invoke(void)
{
	static _Alignas(4096) uint8_t memory[ACE6_FASTRPC_SLOT_BYTES];
	adsp_fastrpc_root.buf_va = (uintptr_t)memory;
	adsp_fastrpc_root.buf_iova = 0x10000;
	adsp_fastrpc_root.buf_ready = true;
	assert(adsp_fastrpc_sns.pd == 2 && adsp_fastrpc_root.pd == 0);
	static uint8_t previous[ADSP_FASTRPC_IO_MAX_BYTES];
	uint32_t fields[4] = { 7, 0, sizeof(previous), sizeof(previous) };
	struct adsp_fastrpc_host_arg args[] = {
		{ fields, sizeof(fields) }, { previous, sizeof(previous) },
		{ NULL, 16 }, { NULL, sizeof(previous) },
	};
	uint32_t offsets[4], size = 0;
	uint32_t sc = ADSP_FASTRPC_SCALARS(ADSP_FASTRPC_LISTENER_NEXT2, 2, 2);
	assert(adsp_fastrpc_build_invoke(&adsp_fastrpc_root, sc, args, offsets, &size));
	assert(size > 65536 && size <= sizeof(memory));
	assert(!memcmp(memory + offsets[0], fields, sizeof(fields)));
	assert(offsets[3] + sizeof(previous) == size);
	struct fastrpc_remote_buf buf;
	memcpy(&buf, memory + 3 * sizeof(buf), sizeof(buf));
	assert(buf.pv == (ADSP_FASTRPC_SID_HI | (0x10000u + offsets[3])));
	assert(buf.len == sizeof(previous));
	adsp_fastrpc_root.inflight_ctx = 42;
	assert(!adsp_fastrpc_build_invoke(&adsp_fastrpc_root, sc, args, offsets, &size));
	adsp_fastrpc_root.inflight_ctx = 0;
	args[3].len = sizeof(memory);
	assert(!adsp_fastrpc_build_invoke(&adsp_fastrpc_root, sc, args, offsets, &size));

	/* A maximal accepted continuation must fit the same slot and keep the
	 * original reverse context, with offset equal to next2's input capacity. */
	struct adsp_fastrpc_sess *session = &adsp_fastrpc_root;
	session->prev_rev_ctx = 0x12345678;
	session->reverse_prefix = ADSP_FASTRPC_IO_MAX_BYTES;
	session->reverse_size = ADSP_FASTRPC_REV_IN_MAX;
	assert(adsp_fastrpc_build_get_in_bufs2(session, &size));
	struct fastrpc_remote_buf continuation[3];
	memcpy(continuation, memory, sizeof(continuation));
	assert(continuation[0].len == 12 && continuation[1].len == 4);
	uint32_t input_off = (uint32_t)continuation[0].pv - (uint32_t)session->buf_iova;
	uint32_t input[3];
	memcpy(input, memory + input_off, sizeof(input));
	assert(input[0] == 0x12345678 && input[1] == ADSP_FASTRPC_IO_MAX_BYTES);
	assert(input[2] == ADSP_FASTRPC_REV_IN_MAX - ADSP_FASTRPC_IO_MAX_BYTES);
	assert(continuation[2].len == input[2] && session->next2_out1_off + input[2] == size);
	session->reverse_size++;
	assert(!adsp_fastrpc_build_get_in_bufs2(session, &size));
	session->reverse_size = session->reverse_prefix;
	assert(!adsp_fastrpc_build_get_in_bufs2(session, &size));

	uint32_t reply[6] = {42, 0, 0, 1, 0, 2};
	struct fastrpc_wire_rsp rsp;
	assert(!frpc_reply_decode(reply, sizeof(reply), &rsp));
	reply[3] = 2;
	assert(!frpc_reply_decode(reply, sizeof(reply), &rsp));
	reply[3] = 3;
	assert(frpc_reply_decode(reply, sizeof(reply), &rsp) && rsp.ctx == 42 && rsp.flags == 3);
	assert(frpc_reply_decode(reply, 16, &rsp) && rsp.flags == 0);
	assert(!frpc_reply_decode(reply, 20, &rsp));
}

static void
test_reverse(void)
{
	uint8_t out[32];
	uint32_t used;
	uint32_t req[] = { 4, UINT32_MAX, 0, 32 };
	uint32_t sc = ADSP_FASTRPC_SCALARS(0, 0, 2);
	assert(adsp_fastrpc_dispatch_rev(0, sc, (uint8_t *)req, 8, out, sizeof(out), &used) == EINVAL);
	assert(adsp_fastrpc_dispatch_rev(0, sc, (uint8_t *)req, 4, out, sizeof(out), &used) == EINVAL);
	assert(adsp_fastrpc_dispatch_rev(0, sc, (uint8_t *)(req + 2), 8, out, sizeof(out), &used) == ENOMEM);
	assert(adsp_fastrpc_dispatch_rev(0, ADSP_FASTRPC_SCALARS(0, 0, 0) | 1,
	    (uint8_t *)req, 0, out, sizeof(out), &used) == EINVAL);
}

static void
test_rfs(void)
{
	static const uint8_t malformed[] = "/hlos/sensors/sns_reg_config\0octet\0blksize\0" "4294967296";
	static const uint8_t request[] = "/readonly/hlos_rfs/shared/sensors/sns_reg_config\0octet\0"
	    "blksize\0" "512\0wsize\0" "4\0seek\0" "1\0rsize\0" "255\0tsize\0" "0";
	struct rfs_request req = { 0 };
	assert(!rfs_parse(malformed, sizeof(malformed), &req));
	memset(&req, 0, sizeof(req));
	assert(!rfs_parse(request, sizeof(request) - 1, &req));
	memset(&req, 0, sizeof(req));
	assert(rfs_parse(request, sizeof(request), &req));
	struct rfs_transfer s = { 0 };
	assert(rfs_begin(&s, 4, false, &req, 100) == 0);
	assert(s.bytes == 284 && s.cursor == 1 && s.end == 256 && s.window == 4 && s.block == 512);
	uint8_t ack[160];
	assert(rfs_oack(&s, ack) > 10 && ack[1] == RFS_OACK);
	rfs_read_ack(&s, 4);
	assert(s.next == 1 && s.window_end == 0);
	rfs_read_ack(&s, 0);
	assert(s.next == 1 && s.window_end == 4);
	s.final = s.sent = 1;
	rfs_read_ack(&s, 1);
	assert(s.finished);
	rfs_release(&s);
	char local[FRPC_REG_PATH_MAX];
	assert(rfs_path("/readonly/vendor/etc/sensors/sns_reg_config", true, local) == EROFS);
	assert(rfs_path("/readonly/firmware/other", false, local) == ENOENT);
	assert(rfs_path("/hlos/sensors/config/json.lst", false, local) == 0 &&
	    !strcmp(local, RFS_HLOS "/config/json.lst"));
	memset(&req, 0, sizeof(req));
	strlcpy(req.path, "/readwrite/sensors/registry/registry/test", sizeof(req.path));
	assert(rfs_begin(&s, 9, true, &req, 100) == 0);
	uint8_t block[512] = { 0 };
	assert(rfs_write_block(&s, 2, block, sizeof(block)) == 0 && s.ack == 0);
	assert(rfs_write_block(&s, 1, block, sizeof(block)) == 0 && s.ack == 1);
	assert(rfs_write_block(&s, 1, block, sizeof(block)) == 0 && s.bytes == sizeof(block));
	assert(!frpc_registry_find(s.request.path));
	assert(rfs_write_block(&s, 2, (const uint8_t *)"ok", 2) == 0 && s.finished);
	struct frpc_registry_entry *entry = frpc_registry_find(s.request.path);
	assert(entry && entry->size == 514 && !memcmp(entry->data + 512, "ok", 2));
	assert(frpc_registry_write(entry->path, block, sizeof(block), FRPC_REG_FILE_MAX, false, true, true) == EFBIG);
	assert(entry->size == 514 && !memcmp(entry->data + 512, "ok", 2));
	rfs_release(&s);
}

static void
test_real_registry(const char *path)
{
	FILE *input = fopen(path, "rb");
	assert(input);
	uint8_t *bundle = malloc(FRPC_REG_BUNDLE_MAX);
	assert(bundle);
	size_t bytes = fread(bundle, 1, FRPC_REG_BUNDLE_MAX, input);
	assert(!ferror(input) && fclose(input) == 0 && bytes < FRPC_REG_BUNDLE_MAX);
	assert(!frpc_registry_init(bundle, bytes - 1));
	frpc_registry_reset();
	assert(frpc_registry_init(bundle, bytes));
	if (frpc_registry_find(RFS_HLOS "/sns_reg_config")) test_rfs();
	struct apps_std_stat_wire stat;
	assert(frpc_registry_stat("/odm/etc/sensor/config/pakala_mtp_lsm6dsv_0.json", &stat) == 0 && stat.size);
	assert(frpc_registry_stat(FRPC_REG_ROOT "/registry/lsm6dsv_0", &stat) == 0 && stat.size);
	assert(frpc_registry_stat("/sys/devices/soc0/soc_id", &stat) == 0 && stat.size == 4);
	uint8_t *contents = NULL;
	uint32_t total = 0;
	assert(frpc_registry_listdir(FRPC_REG_ROOT "/registry", &contents, &total) == 0 && total > 1000);
	free(contents);

	const char *old = FRPC_REG_ROOT "/registry/DIR", *new = FRPC_REG_ROOT "/registry/DIR-test";
	int32_t fd = 0;
	assert(adsp_apps_std_fopen1(old, "w", &fd) == 0);
	struct adsp_fastrpc_fd *slot = adsp_fastrpc_fd_get(fd);
	assert(slot && adsp_apps_std_fwrite(slot, (const uint8_t *)"DIR", 3) == 0);
	apps_std_session = 1;
	assert(adsp_fastrpc_fd_get(fd) == NULL);
	uint32_t rename_fields[] = { APPS_STD_EXT_FRENAME, strlen(old) + 1, strlen(new) + 1 };
	struct adsp_fastrpc_rev_arg args[ADSP_FASTRPC_MAX_ARGS] = {
		{ (uint8_t *)rename_fields, sizeof(rename_fields) },
		{ (uint8_t *)old, rename_fields[1] }, { (uint8_t *)new, rename_fields[2] },
	};
	uint32_t sc = ADSP_FASTRPC_SCALARS(APPS_STD_OP_EXT, 3, 0);
	assert(adsp_fastrpc_handle_apps_std(ADSP_FASTRPC_REV_APPS_STD, sc, args) == EBUSY);
	assert(adsp_apps_std_flush(slot) == 0);
	adsp_fastrpc_fd_release(slot);
	assert(adsp_fastrpc_handle_apps_std(ADSP_FASTRPC_REV_APPS_STD, sc, args) == 0);
	assert(frpc_registry_stat(old, &stat) == ENOENT);
	assert(frpc_registry_stat(new, &stat) == 0 && stat.size == 3);
	assert(adsp_apps_std_fopen1("/vendor/etc/sensors/sns_reg_config", "w", &fd) == EROFS);
	assert(adsp_apps_std_fopen1(FRPC_REG_ROOT "/../registry/DIR", "w", &fd) == EACCES);
	assert(frpc_registry_unlink(new) == 0);
	adsp_fastrpc_close_all_fds();
	frpc_registry_reset();
	assert(!registry_count && !registry_owned);
	free(bundle);
}

int
main(int argc, char **argv)
{
	assert(argc == 2);
	test_invoke();
	test_reverse();
	test_real_registry(argv[1]);
	puts("FastRPC wire, DMA slot guard, reverse framing, PLQ110 registry, session handles, and ADSP RFS passed");
	return 0;
}
