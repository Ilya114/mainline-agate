/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __CCCI_SCP_CCISM_H
#define __CCCI_SCP_CCISM_H

#include <linux/types.h>
#include <linux/kconfig.h>

struct ccci_ccif;
struct ccci_ccif_event;
struct ccci_smem_layout;
struct device;
struct ccci_scp_ccism;

/*
 * Minimal CCISM boot sync with the already-running SCP:
 *   MD reports HS1 -> 0x119 to MD
 *   MD replies 0x11A -> clear CCISM_SCP and send SCP IPI SHM_INIT
 *   SCP reports RBREADY -> 0x11B to MD
 * The CCIF2/runtime CCISM protocol is not part of this step.
 */
struct ccci_scp_ccism *ccci_scp_ccism_create(struct device *dev,
					     struct ccci_ccif *ccif,
					     const struct ccci_smem_layout *smem);
/* Clear CCISM_SCP and tell the SCP its AP view before the MD release. */
int ccci_scp_ccism_scp_init(struct ccci_scp_ccism *ccism);
/* Queue CCISM_SHM_INIT before the MD CPU release; safe to retry. */
int ccci_scp_ccism_kick(struct ccci_scp_ccism *ccism);
/* Returns true once SHM_INIT was sent (or a permanent error was logged). */
bool ccci_scp_ccism_poll(struct ccci_scp_ccism *ccism);
/* Handshake port callback for channel 3 system messages. */
int ccci_scp_ccism_receive(void *context, const struct ccci_ccif_event *event);

#if !IS_ENABLED(CONFIG_MTK_CCCI_CCISM_SYNC)
static inline struct ccci_scp_ccism *
ccci_scp_ccism_create(struct device *dev, struct ccci_ccif *ccif,
		      const struct ccci_smem_layout *smem)
{
	return NULL;
}
static inline int ccci_scp_ccism_scp_init(struct ccci_scp_ccism *ccism) { return -EOPNOTSUPP; }
static inline int ccci_scp_ccism_kick(struct ccci_scp_ccism *ccism) { return -EOPNOTSUPP; }
static inline bool ccci_scp_ccism_poll(struct ccci_scp_ccism *ccism) { return true; }
static inline int ccci_scp_ccism_receive(void *context, const struct ccci_ccif_event *event)
{
	return 0;
}
#endif

#endif
