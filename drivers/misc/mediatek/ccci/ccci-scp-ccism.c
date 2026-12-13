// SPDX-License-Identifier: GPL-2.0-only
/*
 * Minimal AP<->SCP CCISM boot sync for the vendor CCCI system port.
 *
 * The SCP firmware is already running (started by LK/scp-chopin); this file
 * registers the APCCCI IPI receive pin and runs the same-board sequence:
 *
 *   MD READY (HS2)          -> CCISM_SHM_INIT (0x119) to MD, channel 3
 *   MD CCISM_SHM_INIT_ACK   -> clear CCISM_SCP, IPI SHM_INIT(ap_phys) to SCP
 *   SCP CCCI_OP_SCP_STATE   -> CCISM_SHM_INIT_DONE (0x11b) to MD
 *   DONE                    -> CCCI_OP_MD_STATE(READY) to SCP
 *
 * It never resets or boots the SCP and never touches the CCIF2 runtime rings.
 */
#include <linux/device.h>
#include <linux/io.h>
#include <linux/jiffies.h>
#include <linux/kernel.h>
#include <linux/notifier.h>
#include <linux/slab.h>
#include <linux/soc/mediatek/mtk_tinysys_ipi.h>
#include <linux/unaligned.h>

#include "scp_rv.h"

#include "ccci-ccif.h"
#include "ccci-ccif-rx.h"
#include "ccci-scp-ccism.h"
#include "ccci-smem.h"

#define CCCI_SYS_CCISM_SHM_INIT		0x119
#define CCCI_SYS_CCISM_SHM_INIT_ACK	0x11a
#define CCCI_SYS_CCISM_SHM_INIT_DONE	0x11b

#define CCCI_OP_SCP_STATE	0
#define CCCI_OP_MD_STATE	1
#define CCCI_OP_SHM_INIT	2

#define SCP_CCCI_STATE_BOOTING	1
#define SCP_CCCI_STATE_RBREADY	2

/* enum MD_STATE_FOR_USER: INVALID/BOOTING/READY/EXCEPTION. */
#define CCCI_MD_STATE_READY	2

struct ccci_ipi_msg {
	u16 md_id;
	u16 op_id;
	u32 data;
} __packed;

struct ccci_scp_ccism {
	struct device *dev;
	struct ccci_ccif *ccif;
	void __iomem *shm;
	u32 shm_phys;
	u32 shm_size;
	struct ccci_ipi_msg rx_msg;
	struct notifier_block scp_nb;
	unsigned int init_tries;
	unsigned long last_init;
	bool scp_ready;
	atomic_t scp_state;
	bool ipi_registered;
	bool scp_init_sent;
	bool ack_seen;
	bool rbready;
	bool init_sent;
	bool done_sent;
	bool state_sent;
	bool failed;
};

static int ccci_scp_notify(struct notifier_block *nb, unsigned long event, void *data)
{
	struct ccci_scp_ccism *ccism = container_of(nb, struct ccci_scp_ccism, scp_nb);

	if (event != SCP_EVENT_READY && event != SCP_EVENT_STOP)
		return NOTIFY_OK;
	dev_info(ccism->dev, "SCP notifier event=%lu ready=%u\n", event,
		 is_scp_ready(SCP_A_ID));
	if (event == SCP_EVENT_READY) {
		ccism->scp_ready = true;
		ccism->last_init = 0;
	} else {
		ccism->scp_ready = false;
	}
	return NOTIFY_OK;
}

static int ccci_scp_ipi_send(struct ccci_scp_ccism *ccism, u16 op_id, u32 data)
{
	struct ccci_ipi_msg msg = { .md_id = 0, .op_id = op_id, .data = data };
	int ret, tries;

	for (tries = 0; tries < 10; tries++) {
		ret = mtk_ipi_send(&scp_ipidev, IPI_OUT_APCCCI_0, 0, &msg,
				   sizeof(msg) / 4, 1);
		if (ret != IPI_PIN_BUSY)
			break;
	}
	if (ret != IPI_ACTION_DONE) {
		dev_err(ccism->dev, "SCP APCCCI IPI op=%u failed: %d\n", op_id, ret);
		return -EIO;
	}
	return 0;
}

static int ccci_scp_ipi_handler(unsigned int id, void *prdata, void *data,
				unsigned int len)
{
	struct ccci_scp_ccism *ccism = prdata;
	struct ccci_ipi_msg *msg = data;
	int state;

	if (!ccism || !data || len * 4 < sizeof(*msg))
		return -EINVAL;
	dev_info(ccism->dev, "APCCCI IPI op=%u data=0x%x\n", msg->op_id, msg->data);
	if (msg->op_id != CCCI_OP_SCP_STATE)
		return 0;
	state = msg->data;
	atomic_set(&ccism->scp_state, state);
	dev_info(ccism->dev, "SCP CCCI state=%d\n", state);
	/* The IPI callback may not sleep; the poll worker sends DONE. */
	if (state == SCP_CCCI_STATE_RBREADY)
		ccism->rbready = true;
	return 0;
}

int ccci_scp_ccism_receive(void *context, const struct ccci_ccif_event *event)
{
	struct ccci_scp_ccism *ccism = context;
	const u8 *data;
	u32 message;

	if (!ccism || !event || event->type != CCCI_CCIF_EVENT_RING ||
	    (event->header.channel != 2 && event->header.channel != 3) ||
	    event->size < 16)
		return 0;
	data = event->data;
	message = get_unaligned_le32(data + 4);
	dev_info(ccism->dev, "system ch%u message=0x%x size=%u\n",
		 event->header.channel, message, event->size);
	if (message == CCCI_SYS_CCISM_SHM_INIT_DONE) {
		dev_info(ccism->dev, "MD CCISM SHM_INIT_DONE\n");
		/* 6.6 order: report READY only after the MD confirms DONE. */
		if (ccism->done_sent && !ccism->state_sent &&
		    !ccci_scp_ipi_send(ccism, CCCI_OP_MD_STATE, CCCI_MD_STATE_READY))
			ccism->state_sent = true;
		return 0;
	}
	if (message != CCCI_SYS_CCISM_SHM_INIT_ACK)
		return 0;
	if (!ccism->init_sent) {
		dev_warn(ccism->dev, "ACK before initializing CCISM\n");
		return 0;
	}
	ccism->ack_seen = true;
	if (!ccism->shm) {
		dev_err(ccism->dev, "CCISM_SCP window unavailable\n");
		ccism->failed = true;
		return 0;
	}
	if (!ccism->scp_init_sent)
		ccci_scp_ccism_scp_init(ccism);
	return 0;
}

int ccci_scp_ccism_scp_init(struct ccci_scp_ccism *ccism)
{
	int ret;

	if (!ccism)
		return -EINVAL;
	if (ccism->scp_init_sent || ccism->rbready)
		return 0;
	if (!ccism->shm)
		return -ENODEV;
	/* Only clear the AP-owned window when entering SHM_INIT, not on retry. */
	if (!ccism->init_tries)
		memset_io(ccism->shm, 0, ccism->shm_size);
	ccism->init_tries++;
	ret = ccci_scp_ipi_send(ccism, CCCI_OP_SHM_INIT, ccism->shm_phys);
	dev_info(ccism->dev, "SCP SHM_INIT try=%u ap=0x%x ready=%u ret=%d\n",
		 ccism->init_tries, ccism->shm_phys, is_scp_ready(SCP_A_ID), ret);
	if (ret) {
		/* Transport busy/timeout is retried by the poll worker. */
		dev_err(ccism->dev, "SCP SHM_INIT failed: %d\n", ret);
		return ret;
	}
	ccism->scp_init_sent = true;
	return 0;
}

/* Send 0x119 only after the control wire reported HS2 (vendor READY). */
static int ccci_scp_ccism_md_ready(struct ccci_scp_ccism *ccism)
{
	int ret;

	if (!ccism)
		return -EINVAL;
	if (ccism->failed)
		return -EIO;
	if (ccism->init_sent)
		return 0;
	ret = ccci_ccif_system_send(ccism->ccif, CCCI_SYS_CCISM_SHM_INIT, 0);
	if (ret)
		return ret;
	ccism->init_sent = true;
	dev_info(ccism->dev, "CCISM SHM_INIT sent to MD after HS2\n");
	return 0;
}

bool ccci_scp_ccism_poll(struct ccci_scp_ccism *ccism)
{
	int ret;

	if (!ccism)
		return true;
	if (ccism->failed)
		return true;
	/* Vendor gates the whole CCISM exchange on the MD being READY (HS2). */
	if (!ccci_ccif_hs2_seen(ccism->ccif))
		return false;
	if (!ccism->init_sent) {
		ret = ccci_scp_ccism_md_ready(ccism);
		return ret && ret != -EBUSY;
	}
	if (!ccism->ack_seen)
		return false;
	/* Keep asking the SCP until it reports RBREADY, at most twice a second. */
	if (!ccism->rbready && ccism->init_tries < 40 &&
	    (!ccism->last_init || time_after(jiffies, ccism->last_init + HZ / 2))) {
		ccism->last_init = jiffies;
		ccism->scp_init_sent = false;
		ccci_scp_ccism_scp_init(ccism);
	}
	if (ccism->rbready && !ccism->done_sent) {
		ret = ccci_ccif_system_send(ccism->ccif, CCCI_SYS_CCISM_SHM_INIT_DONE, 0);
		if (ret == -EBUSY)
			return false;
		if (ret) {
			dev_err(ccism->dev, "CCISM SHM_INIT_DONE failed: %d\n", ret);
			ccism->failed = true;
			return true;
		}
		ccism->done_sent = true;
		dev_info(ccism->dev, "CCISM SHM_INIT_DONE sent to MD\n");
		/* 4.19 order: report the READY MD state to the SCP after DONE. */
		if (!ccism->state_sent &&
		    !ccci_scp_ipi_send(ccism, CCCI_OP_MD_STATE, CCCI_MD_STATE_READY))
			ccism->state_sent = true;
	}
	return ccism->done_sent || (ccism->rbready && ccism->init_tries >= 40);
}

struct ccci_scp_ccism *ccci_scp_ccism_create(struct device *dev,
					     struct ccci_ccif *ccif,
					     const struct ccci_smem_layout *smem)
{
	const struct ccci_smem_region *region;
	struct ccci_scp_ccism *ccism;
	int ret;

	if (!dev || !ccif || !smem)
		return ERR_PTR(-EINVAL);
	region = &smem->users[CCCI_SMEM_CCISM_SCP];
	if (!region->present || region->size < 32 * 1024) {
		return ERR_PTR(-ENODATA);
	}
	ccism = devm_kzalloc(dev, sizeof(*ccism), GFP_KERNEL);
	if (!ccism)
		return ERR_PTR(-ENOMEM);
	ccism->dev = dev;
	ccism->ccif = ccif;
	ccism->shm_phys = region->ap;
	ccism->shm_size = region->size;
	ccism->shm = devm_ioremap(dev, region->ap, region->size);
	if (!ccism->shm)
		return ERR_PTR(-ENOMEM);
	atomic_set(&ccism->scp_state, 0);
	ret = mtk_ipi_register(&scp_ipidev, IPI_IN_APCCCI_0,
			       ccci_scp_ipi_handler, ccism, &ccism->rx_msg);
	if (ret != IPI_ACTION_DONE) {
		dev_err(dev, "APCCCI IPI register failed: %d\n", ret);
		return ERR_PTR(-EIO);
	}
	ccism->ipi_registered = true;
	ccism->scp_nb.notifier_call = ccci_scp_notify;
	scp_A_register_notify(&ccism->scp_nb);
	ccism->scp_ready = is_scp_ready(SCP_A_ID);
	dev_info(dev, "CCISM sync ready: ap=0x%x size=0x%x scp_ready=%u\n",
		 ccism->shm_phys, ccism->shm_size, ccism->scp_ready);
	return ccism;
}
