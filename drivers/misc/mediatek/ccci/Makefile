ccflags-y += -I$(srctree)/drivers/misc/mediatek/scp/include
# SPDX-License-Identifier: GPL-2.0-only
obj-$(CONFIG_MTK_CCCI_LK_INSPECT) += mt6893-ccci-lk.o
mt6893-ccci-lk-y := ccci-lk.o ccci-lk-inspect.o
mt6893-ccci-lk-$(CONFIG_MTK_CCCI_SMEM) += ccci-smem.o
mt6893-ccci-lk-$(CONFIG_MTK_CCCI_MD_PLATFORM) += ccci-md-power.o ccci-md-platform.o
mt6893-ccci-lk-$(CONFIG_MTK_CCCI_CCIF) += ccci-ccif.o ccci-ccif-ring.o \
	ccci-ccif-hw.o ccci-ccif-protocol.o ccci-ccif-rx.o
mt6893-ccci-lk-$(CONFIG_MTK_CCCI_HANDSHAKE) += ccci-runtime.o ccci-runtime-profile.o \
	ccci-ccif-tx.o ccci-handshake.o ccci-ccif-control.o
mt6893-ccci-lk-$(CONFIG_MTK_CCCI_LEGACY) += ccci-legacy.o
mt6893-ccci-lk-$(CONFIG_MTK_CCCI_NVRAM_CACHE) += ccci-nvram-cache.o
mt6893-ccci-lk-$(CONFIG_MTK_CCCI_MD_BOOT) += ccci-smem-clear.o ccci-rtc32k.o
mt6893-ccci-lk-$(CONFIG_MTK_CCCI_CCISM_SYNC) += ccci-scp-ccism.o
mt6893-ccci-lk-$(CONFIG_MTK_CCCI_AT) += ccci-md-at.o
mt6893-ccci-lk-$(CONFIG_MTK_CCCI_DPMAIF) += ccci-dpmaif.o ccci-dpmaif-format.o
