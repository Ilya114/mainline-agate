// SPDX-License-Identifier: GPL-2.0-only
/*
 * Legacy CCCI userspace endpoints: /dev/ccci_fs (RX 14 / TX 15) and
 * /dev/ccci_rpc (RX 32 / TX 33), matching the vendor packet ABI used by
 * mtk-ccci-fsd.  The MD sends requests on the RX channel, the daemon replies
 * on the TX channel; accepting only TX here silently dropped every NVRAM
 * request and kept the modem from reaching HS2.
 *
 *   struct { u32 data[2]; u16 channel; u16 seq; u32 reserved; } header;
 *
 * read() returns one complete packet (16-byte header + payload); write()
 * takes the same layout and lets the transport replace channel sequence.
 */
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/delay.h>
#include <linux/jiffies.h>
#include <linux/kernel.h>
#include <linux/list.h>
#include <linux/poll.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/uaccess.h>
#include <linux/unaligned.h>
#include <linux/wait.h>

#include "ccci-ccif.h"
#include "ccci-ccif-rx.h"
#include "ccci-legacy.h"

#define CCCI_LEGACY_FS_TX_CHANNEL	15
#define CCCI_LEGACY_FS_RX_CHANNEL	14
#define CCCI_LEGACY_RPC_TX_CHANNEL	33
#define CCCI_LEGACY_RPC_RX_CHANNEL	32
/* fsd fragments replies as 16B header + 4B op + 0xd80 payload. */
#define CCCI_LEGACY_FS_MAX		(20 + 0xd80)
#define CCCI_LEGACY_RPC_MAX		2048
#define CCCI_LEGACY_MAX_PACKETS		128
#define CCCI_LEGACY_MAX_BYTES		(1U << 20)

struct ccci_legacy_pkt {
	struct list_head node;
	u32 len;
	u8 data[];
};

struct ccci_legacy_ep {
	const char *name;
	u16 channel;
	u16 rx_channel;
	u32 max_len;
	spinlock_t lock;
	struct list_head pkts;
	u32 queued;
	u32 bytes;
	u32 dropped;
	wait_queue_head_t wq;
	atomic_t opened;
	bool present;
	bool created;
	dev_t devt;
	struct cdev cdev;
	struct device *dev;
	struct ccci_legacy *legacy;
};

struct ccci_legacy {
	struct device *dev;
	struct ccci_ccif *ccif;
	struct class *class;
	struct ccci_legacy_ep ep[2];
};

static int ccci_legacy_open(struct inode *inode, struct file *file)
{
	struct ccci_legacy_ep *ep = container_of(inode->i_cdev,
						 struct ccci_legacy_ep, cdev);

	file->private_data = ep;
	atomic_inc(&ep->opened);
	return 0;
}

static int ccci_legacy_release(struct inode *inode, struct file *file)
{
	struct ccci_legacy_ep *ep = file->private_data;

	atomic_dec(&ep->opened);
	return 0;
}

static struct ccci_legacy_pkt *ccci_legacy_pop(struct ccci_legacy_ep *ep)
{
	struct ccci_legacy_pkt *pkt;

	spin_lock_irq(&ep->lock);
	if (list_empty(&ep->pkts)) {
		spin_unlock_irq(&ep->lock);
		return NULL;
	}
	pkt = list_first_entry(&ep->pkts, struct ccci_legacy_pkt, node);
	list_del(&pkt->node);
	ep->queued--;
	ep->bytes -= pkt->len;
	spin_unlock_irq(&ep->lock);
	return pkt;
}

static ssize_t ccci_legacy_read(struct file *file, char __user *buf,
				size_t count, loff_t *ppos)
{
	struct ccci_legacy_ep *ep = file->private_data;
	struct ccci_legacy_pkt *pkt;
	ssize_t ret;

	for (;;) {
		ret = wait_event_interruptible(ep->wq, !READ_ONCE(ep->present) ||
					       !list_empty(&ep->pkts));
		if (ret)
			return -ERESTARTSYS;
		if (!READ_ONCE(ep->present))
			return -ENODEV;
		pkt = ccci_legacy_pop(ep);
		if (pkt)
			break;
	}
	if (count < pkt->len) {
		spin_lock_irq(&ep->lock);
		list_add(&pkt->node, &ep->pkts);
		ep->queued++;
		ep->bytes += pkt->len;
		spin_unlock_irq(&ep->lock);
		return -EMSGSIZE;
	}
	if (copy_to_user(buf, pkt->data, pkt->len)) {
		kfree(pkt);
		return -EFAULT;
	}
	ret = pkt->len;
	kfree(pkt);
	return ret;
}

static ssize_t ccci_legacy_write(struct file *file, const char __user *buf,
				 size_t count, loff_t *ppos)
{
	struct ccci_legacy_ep *ep = file->private_data;
	struct ccci_legacy *legacy = ep->legacy;
	u8 *copy;
	u32 channel;
	int ret;

	if (count < 20 || count > ep->max_len)
		return -EINVAL;
	copy = kmalloc(count, GFP_KERNEL);
	if (!copy)
		return -ENOMEM;
	if (copy_from_user(copy, buf, count)) {
		kfree(copy);
		return -EFAULT;
	}
	channel = get_unaligned_le32(copy + 8) & 0xffff;
	if (channel != ep->channel) {
		kfree(copy);
		return -EINVAL;
	}
	/*
	 * The MD services one doorbell per queue at a time, so a multi-fragment
	 * reply would otherwise race its ACK and fail fast.  The vendor char port
	 * blocks here; do the same for up to five seconds instead of making the
	 * userspace daemon burn its retries in a tenth of a second.
	 */
	for (unsigned int tries = 0; ; tries++) {
		ret = ccci_ccif_service_send(legacy->ccif, copy, count,
					     ccci_ccif_hs2_seen(legacy->ccif));
		if (ret != -EBUSY && ret != -ENOSPC)
			break;
		if (tries >= 30000) {
			ret = -EBUSY;
			break;
		}
		/*
		 * The MD acknowledges a queue in microseconds.  A 10 ms sleep
		 * here stretched the 3600-item NVRAM pass to ~32 s and tripped
		 * the modem's NVRAM-security deadline; spin first, then poll at
		 * a few hundred microseconds for the remaining five seconds.
		 */
		if (tries < 50)
			cpu_relax();
		else
			usleep_range(200, 400);
	}
	kfree(copy);
	return ret ?: count;
}

static __poll_t ccci_legacy_poll(struct file *file, poll_table *wait)
{
	struct ccci_legacy_ep *ep = file->private_data;
	__poll_t mask = 0;

	poll_wait(file, &ep->wq, wait);
	if (!READ_ONCE(ep->present))
		return EPOLLERR | EPOLLHUP;
	if (!list_empty(&ep->pkts))
		mask |= EPOLLIN | EPOLLRDNORM;
	return mask;
}

static const struct file_operations ccci_legacy_fops = {
	.owner = THIS_MODULE,
	.open = ccci_legacy_open,
	.release = ccci_legacy_release,
	.read = ccci_legacy_read,
	.write = ccci_legacy_write,
	.poll = ccci_legacy_poll,
	.llseek = noop_llseek,
};

static void ccci_legacy_flush(struct ccci_legacy_ep *ep)
{
	struct ccci_legacy_pkt *pkt;
	LIST_HEAD(drop);
	unsigned long flags;

	spin_lock_irqsave(&ep->lock, flags);
	list_splice_init(&ep->pkts, &drop);
	ep->queued = 0;
	ep->bytes = 0;
	spin_unlock_irqrestore(&ep->lock, flags);
	while (!list_empty(&drop)) {
		pkt = list_first_entry(&drop, struct ccci_legacy_pkt, node);
		list_del(&pkt->node);
		kfree(pkt);
	}
}

void ccci_legacy_destroy(struct ccci_legacy *legacy)
{
	if (!legacy)
		return;
	for (unsigned int i = 0; i < ARRAY_SIZE(legacy->ep); i++) {
		struct ccci_legacy_ep *ep = &legacy->ep[i];

		WRITE_ONCE(ep->present, false);
		wake_up_all(&ep->wq);
		ccci_legacy_flush(ep);
		if (!ep->created)
			continue;
		device_destroy(legacy->class, ep->devt);
		cdev_del(&ep->cdev);
		unregister_chrdev_region(ep->devt, 1);
		ep->created = false;
	}
	if (legacy->class)
		class_destroy(legacy->class);
	legacy->class = NULL;
}

static int ccci_legacy_ep_init(struct ccci_legacy *legacy,
			       struct ccci_legacy_ep *ep, const char *name,
			       u16 channel, u16 rx_channel, u32 max_len)
{
	dev_t devt;
	int ret;

	ep->name = name;
	ep->channel = channel;
	ep->rx_channel = rx_channel;
	ep->max_len = max_len;
	ep->legacy = legacy;
	spin_lock_init(&ep->lock);
	INIT_LIST_HEAD(&ep->pkts);
	init_waitqueue_head(&ep->wq);
	atomic_set(&ep->opened, 0);
	WRITE_ONCE(ep->present, true);
	ret = alloc_chrdev_region(&devt, 0, 1, name);
	if (ret)
		return ret;
	cdev_init(&ep->cdev, &ccci_legacy_fops);
	ep->cdev.owner = THIS_MODULE;
	ret = cdev_add(&ep->cdev, devt, 1);
	if (ret)
		goto err_region;
	ep->devt = devt;
	ep->dev = device_create(legacy->class, legacy->dev, devt, ep, "%s", name);
	if (IS_ERR(ep->dev)) {
		ret = PTR_ERR(ep->dev);
		ep->dev = NULL;
		goto err_cdev;
	}
	ep->created = true;
	return 0;
err_cdev:
	cdev_del(&ep->cdev);
err_region:
	unregister_chrdev_region(devt, 1);
	return ret;
}

int ccci_legacy_receive(void *context, const struct ccci_ccif_event *event)
{
	struct ccci_legacy *legacy = context;
	struct ccci_legacy_ep *ep;
	struct ccci_legacy_pkt *pkt;
	unsigned long flags;
	u16 channel;

	if (!legacy || !event || event->type != CCCI_CCIF_EVENT_RING)
		return 0;
	channel = event->header.channel;
	if (channel == legacy->ep[0].rx_channel)
		ep = &legacy->ep[0];
	else if (channel == legacy->ep[1].rx_channel)
		ep = &legacy->ep[1];
	else {
		/* AT/net ports are not exposed yet; keep the first ones visible. */
		pr_info_ratelimited("ccci: legacy drop ch%u size=%u data=%#x,%#x resv=%#x\n",
				    channel, event->size,
				    get_unaligned_le32(event->data),
				    get_unaligned_le32(event->data + 4),
				    get_unaligned_le32(event->data + 12));
		return 0;
	}
	if (event->size < 16 || event->size > ep->max_len) {
		ep->dropped++;
		return 0;
	}
	if (ep->queued >= CCCI_LEGACY_MAX_PACKETS ||
	    ep->bytes + event->size > CCCI_LEGACY_MAX_BYTES) {
		ep->dropped++;
		return 0;
	}
	pkt = kmalloc(sizeof(*pkt) + event->size, GFP_ATOMIC);
	if (!pkt) {
		ep->dropped++;
		return 0;
	}
	pkt->len = event->size;
	memcpy(pkt->data, event->data, event->size);
	spin_lock_irqsave(&ep->lock, flags);
	list_add_tail(&pkt->node, &ep->pkts);
	ep->queued++;
	ep->bytes += pkt->len;
	spin_unlock_irqrestore(&ep->lock, flags);
	wake_up_interruptible(&ep->wq);
	return 0;
}

bool ccci_legacy_fs_connected(struct ccci_legacy *legacy)
{
	return legacy && atomic_read(&legacy->ep[0].opened) > 0;
}

struct ccci_legacy *ccci_legacy_create(struct device *dev, struct ccci_ccif *ccif)
{
	struct ccci_legacy *legacy;
	int ret;

	legacy = devm_kzalloc(dev, sizeof(*legacy), GFP_KERNEL);
	if (!legacy)
		return ERR_PTR(-ENOMEM);
	legacy->dev = dev;
	legacy->ccif = ccif;
	legacy->class = class_create("ccci");
	if (IS_ERR(legacy->class))
		return ERR_CAST(legacy->class);
	ret = ccci_legacy_ep_init(legacy, &legacy->ep[0], "ccci_fs",
				  CCCI_LEGACY_FS_TX_CHANNEL,
				  CCCI_LEGACY_FS_RX_CHANNEL, CCCI_LEGACY_FS_MAX);
	if (ret)
		goto err;
	ret = ccci_legacy_ep_init(legacy, &legacy->ep[1], "ccci_rpc",
				  CCCI_LEGACY_RPC_TX_CHANNEL,
				  CCCI_LEGACY_RPC_RX_CHANNEL, CCCI_LEGACY_RPC_MAX);
	if (ret)
		goto err;
	return legacy;
err:
	ccci_legacy_destroy(legacy);
	return ERR_PTR(ret);
}
