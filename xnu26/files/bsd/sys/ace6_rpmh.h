/*
 * Shared SM8750 (annibale) RPMh CMD_DB lookup and Apps RSC DRV2 (0x16520000) active TCS helper.
 *
 * Serializes active TCS0..2 VRM regulator and ARC power-domain level transactions across
 * ADSP, audio smart amplifiers, CAMSS, and Iris VPU drivers.
 */
#ifndef _SYS_ANNIBALE_RPMH_H_
#define _SYS_ANNIBALE_RPMH_H_

#include <stdint.h>
#include <stdbool.h>

#ifdef KERNEL

/* RPMh VRM regulator modes (PMIC5 / PM8550 / PMH8550). */
#define ACE6_RPMH_MODE_NONE 0u
#define ACE6_RPMH_MODE_LPM  4u
#define ACE6_RPMH_MODE_AUTO 6u
#define ACE6_RPMH_MODE_HPM  7u

/* RPMh ARC power-domain corner levels (dt-bindings/power/qcom-rpmpd.h). */
#define ACE6_RPMPD_LEVEL_OFF        0u
#define ACE6_RPMPD_LEVEL_RETENTION  16u
#define ACE6_RPMPD_LEVEL_MIN_SVS    48u
#define ACE6_RPMPD_LEVEL_LOW_SVS    64u
#define ACE6_RPMPD_LEVEL_SVS        128u
#define ACE6_RPMPD_LEVEL_SVS_L1     192u
#define ACE6_RPMPD_LEVEL_NOM        256u
#define ACE6_RPMPD_LEVEL_NOM_L1     320u
#define ACE6_RPMPD_LEVEL_TURBO      384u

uint32_t ace6_cmd_db_lookup(const char *name, const uint8_t **data_out, uint32_t *len_out);
void ace6_rpmh_tcs_lock(void);
void ace6_rpmh_tcs_unlock(void);
/* Caller holds the DRV2 lock. A diagnostic owns the reservation until it verifies cleanup. */
bool ace6_rpmh_tcs_reserve_diagnostic_locked(unsigned slot, const uint32_t addresses[2]);
void ace6_rpmh_tcs_finish_diagnostic_locked(unsigned slot, uint32_t retained_address);
void ace6_rpmh_arc_record_diagnostic_floors(const uint32_t addresses[2], const uint32_t levels[2]);
bool ace6_rpmh_tcs_send(const uint32_t *addrs, const uint32_t *vals, unsigned count);
bool ace6_rpmh_tcs_send_fixed(unsigned slot, const uint32_t *addrs, const uint32_t *vals, unsigned count,
    bool wait_idle);
bool ace6_rpmh_regulator(const char *name, uint32_t mv, bool enable, uint32_t mode);
bool ace6_rpmh_arc_vote(const char *name, uint32_t min_level);
bool ace6_rpmh_bcm_vote(const char *name, uint64_t bw_bytes_per_sec, uint32_t raw_vote);

/*
 * Requests of one client; the APPS DRV2 request is their aggregate (ace6_rpmh.c). The two calls above are the
 * LEGACY client's. A level or vote of 0 withdraws the client's request.
 */
#define ACE6_RPMH_CLIENT_LEGACY     0u
#define ACE6_RPMH_CLIENT_MODEM      1u
#define ACE6_RPMH_CLIENT_UFS        2u
#define ACE6_RPMH_CLIENT_ADSP       3u
#define ACE6_RPMH_CLIENT_ADSP_CRYPTO 4u
#define ACE6_RPMH_CLIENT_SN28       5u
#define ACE6_RPMH_CLIENTS           6u
bool ace6_rpmh_arc_request(uint32_t client, const char *name, uint32_t min_level);
bool ace6_rpmh_bcm_request(uint32_t client, const char *name, uint32_t vote_x, uint32_t vote_y, bool keepalive);
struct ace6_rpmh_bcm_vote {
 const char *name;
 uint32_t x, y;
 bool keepalive;
 uint32_t keepalive_mask;  /* BCMs with an enable mask keep this floor in Y only. */
};
enum ace6_rpmh_bcm_result {
 ACE6_RPMH_BCM_NOT_SUBMITTED,
 ACE6_RPMH_BCM_COMPLETED,
 ACE6_RPMH_BCM_UNCONFIRMED,
};
enum ace6_rpmh_bcm_result ace6_rpmh_bcm_batch(uint32_t client,
    const struct ace6_rpmh_bcm_vote *votes, unsigned count);

/* icc-rpmh bcm_aggregate() for one node of BCM `name`: kbps * width / divisor * 1000 / unit, with the BCM's width and
 * unit from CMD_DB. The divisor is the node's buswidth for a peak (times its channels for an average); 0 leaves the
 * width out. */
uint32_t ace6_rpmh_bcm_kbps(const char *name, uint64_t kbps, uint32_t divisor);

enum ace6_rpmh_ipa_icc_result {
	ACE6_RPMH_IPA_ICC_NOT_SUBMITTED,
	ACE6_RPMH_IPA_ICC_COMPLETED,
	ACE6_RPMH_IPA_ICC_UNCONFIRMED,
};
/* The caller serializes the IPA lifetime. A completion covers only the SVS2 active-set ICC request. */
enum ace6_rpmh_ipa_icc_result ace6_rpmh_ipa_icc_active(bool acquire);

#endif /* KERNEL */

#endif /* _SYS_ANNIBALE_RPMH_H_ */
