/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __CCCI_LEGACY_H
#define __CCCI_LEGACY_H

#include <linux/types.h>

struct ccci_ccif;
struct ccci_ccif_event;
struct device;
struct ccci_legacy;

/*
 * Userspace compatibility endpoints for the vendor CCCI ABI: /dev/ccci_fs
 * (FAT-style FS TLVs, channel 15) and /dev/ccci_rpc (RPC queries, channel 33).
 * read() returns one complete CCCI packet including its 16-byte header.
 * write() transmits the packet's payload with the header the caller supplied;
 * the transport replaces the channel sequence/assert bits.
 */
struct ccci_legacy *ccci_legacy_create(struct device *dev, struct ccci_ccif *ccif);
void ccci_legacy_destroy(struct ccci_legacy *legacy);

/* Handshake port callback: routes normal-queue packets by channel. */
int ccci_legacy_receive(void *context, const struct ccci_ccif_event *event);

/* True once userspace opened /dev/ccci_fs (the FS daemon is serving). */
bool ccci_legacy_fs_connected(struct ccci_legacy *legacy);

#endif
