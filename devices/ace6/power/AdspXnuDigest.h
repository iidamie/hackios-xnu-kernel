// SPDX-License-Identifier: MIT
#ifndef ACE6_ADSP_XNU_DIGEST_H
#define ACE6_ADSP_XNU_DIGEST_H
#include <corecrypto/ccdigest.h>
#include <corecrypto/ccsha2.h>

/* Use the kernel's software SHA-256 directly during early firmware bring-up. */
#define af_digest_decl(ctx) ccdigest_ctx_decl(CCSHA256_STATE_SIZE, CCSHA256_BLOCK_SIZE, ctx)
extern void ccdigest_final_64be(const struct ccdigest_info *, ccdigest_ctx_t, unsigned char *);

static void af_digest_init(ccdigest_ctx_t ctx)
{
	ccdigest_init(&ccsha256_ltc_di, ctx);
}

static void af_digest_update(ccdigest_ctx_t ctx, const void *data, size_t size)
{
	ccdigest_update(&ccsha256_ltc_di, ctx, size, data);
}

static void af_digest_final(ccdigest_ctx_t ctx, uint8_t out[32])
{
	ccdigest_final_64be(&ccsha256_ltc_di, ctx, out);
}

static void af_xnu_digest(const void *data, size_t size, uint8_t out[32])
{
	af_digest_decl(ctx);
	af_digest_init(ctx);
	af_digest_update(ctx, data, size);
	af_digest_final(ctx, out);
}
#endif
