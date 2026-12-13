/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __CCCI_MD_AT_H
#define __CCCI_MD_AT_H

#include <linux/errno.h>
#include <linux/kconfig.h>
#include <linux/types.h>

struct device;
struct ccci_ccif;
struct ccci_ccif_event;
struct ccci_md_at;

/* Root-only exclusive byte pipe for the CCCI UART2 AT/MUX port. */
struct ccci_md_at *ccci_md_at_create(struct device *dev, struct ccci_ccif *ccif);
/* MD -> AP AT/MUX payload (channel 10). RX worker context: no sleeping. */
int ccci_md_at_receive(struct ccci_md_at *at, const struct ccci_ccif_event *event);
/* Accepted HS2: the channel may now transmit. */
int ccci_md_at_hs2(struct ccci_md_at *at);
/* Latched fault: readers and writers see this error from now on. */
void ccci_md_at_abort(struct ccci_md_at *at, int error);
int ccci_md_at_offline(struct ccci_md_at *at);
ssize_t ccci_md_at_status(struct ccci_md_at *at, char *buf, size_t size);

#endif
