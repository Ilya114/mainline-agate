// SPDX-License-Identifier: GPL-2.0-only
/* Same-board cold MD platform cycle. Never issue the MD CPU boot SMC. */
#include <linux/arm-smccc.h>
#include <linux/bitops.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/mfd/syscon.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_domain.h>
#include <linux/pm_runtime.h>
#include <linux/regmap.h>
#include <linux/regulator/consumer.h>
#include <linux/slab.h>
#include <linux/soc/mediatek/mtk_sip_svc.h>
#include <linux/soc/mediatek/mt6893-md.h>

#include "ccci-nvram-cache.h"
#include "ccci-rtc32k.h"
#include "ccci-runtime.h"
#include "ccci-scp-ccism.h"
#include "ccci-smem-clear.h"

#include "ccci-ccif.h"
#include "ccci-legacy.h"
#include "ccci-md-at.h"
#include "ccci-dpmaif.h"
#include "ccci-md-platform.h"
#include "ccci-md-power.h"
#include "ccci-smem.h"

#define MD_FLIGHT_MODE	7
#define MD_POWER_CONFIG	6
#define MD_CHECK_DONE	3
#define MD_PROTECT2	(BIT(10) | BIT(21) | BIT(29))

struct ccci_md_platform {
	/* Serializes commands, state reporting and shutdown. */
	struct mutex lock;
	struct device *dev;
	struct ccci_md_power power;
	struct ccci_smem_layout smem;
	struct regmap *spm;
	struct regmap *infra;
	struct regulator *rails[2];
	int voltage[2];
	struct clk_bulk_data clocks[6];
	struct device *lookup;
	struct device *domain;
	struct ccci_ccif *ccif;
	struct ccci_legacy *legacy;
	struct ccci_nvram_cache *cache;
	struct ccci_scp_ccism *scp_ccism;
	struct ccci_md_at *at;
	struct ccci_dpmaif *dpmaif;
	struct delayed_work ccism_work;
	unsigned int ccism_ticks;
	bool ccism_smc13;
	struct ccci_runtime_offer offers[CCCI_RUNTIME_FEATURES];
	enum { MD_BOOT_IDLE, MD_BOOT_PREPARED, MD_BOOT_RELEASED, MD_BOOT_FAILED } boot_state;
	enum ccci_runtime_crystal crystal;
	u64 generation;
	u32 boot_ret;
	u32 boot_status0;
	u32 boot_status1;
	bool ccif_prepared;
};

/* Independent hardware check also catches a genpd power-off veto/failure. */
static int md_domain_check(struct ccci_md_platform *md, bool on)
{
	u32 status, control, iso, protect1, protect2, protect3;
	int ret;

	ret = regmap_read(md->spm, 0x16c, &status);
	if (ret)
		return ret;
	ret = regmap_read(md->spm, 0x300, &control);
	if (ret)
		return ret;
	ret = regmap_read(md->spm, 0x398, &iso);
	if (ret)
		return ret;
	ret = regmap_read(md->infra, 0x228, &protect1);
	if (ret)
		return ret;
	ret = regmap_read(md->infra, 0xb90, &protect2);
	if (ret)
		return ret;
	ret = regmap_read(md->infra, 0xbc4, &protect3);
	if (ret)
		return ret;
	if ((status & BIT(0)) != (on ? BIT(0) : 0) ||
	    (control & (BIT(0) | BIT(2))) != (on ? BIT(0) | BIT(2) : 0) ||
	    (iso & GENMASK(1, 0)) != (on ? 0 : GENMASK(1, 0)) ||
	    (protect1 & BIT(7)) != (on ? 0 : BIT(7)) ||
	    (protect2 & MD_PROTECT2) != (on ? 0 : MD_PROTECT2) ||
	    (protect3 & GENMASK(7, 6)) != (on ? 0 : GENMASK(7, 6)))
		return -EBUSY;
	return 0;
}

static int md_off_check(void *context)
{
	return md_domain_check(context, false);
}

/*
 * chopin does not own the buck enables: LK/ATF (or the modem's SRCLKEN
 * handshake) control them, so vmodem can read back as "disabled" while MD1
 * is already on.  Record the configured voltages as the baseline and only
 * require them to stay unchanged; enable state is diagnostic.
 */
static int md_read_rails(struct ccci_md_platform *md, int voltage[2])
{
	int ret;

	for (unsigned int i = 0; i < ARRAY_SIZE(md->rails); i++) {
		ret = regulator_get_voltage(md->rails[i]);
		if (ret <= 0)
			return ret ?: -ENODATA;
		voltage[i] = ret;
	}
	return 0;
}

static int md_rails_check(void *context)
{
	struct ccci_md_platform *md = context;
	int voltage[2], ret;

	ret = md_read_rails(md, voltage);
	if (ret)
		return ret;
	if (memcmp(voltage, md->voltage, sizeof(voltage)))
		return -ESTALE;
	return md_domain_check(md, md->power.state == CCCI_MD_INHERITED);
}

static int md_clocks(void *context, bool on)
{
	struct ccci_md_platform *md = context;

	if (on)
		return clk_bulk_prepare_enable(ARRAY_SIZE(md->clocks), md->clocks);
	clk_bulk_disable_unprepare(ARRAY_SIZE(md->clocks), md->clocks);
	return 0;
}

static int md_srcclk(void *context, bool on)
{
	struct ccci_md_platform *md = context;
	u32 value;
	int ret;

	ret = regmap_update_bits(md->infra, 0xf0c, 0xff, on ? 0x21 : 0);
	if (ret)
		return ret;
	ret = regmap_read(md->infra, 0xf0c, &value);
	if (ret)
		return ret;
	return (value & 0xff) == (on ? 0x21 : 0) ? 0 : -EIO;
}

static int md_srclken_o1(void *context)
{
	struct ccci_md_platform *md = context;
	u32 value;
	int ret;

	ret = regmap_write(md->spm, 0, 0xb160001);
	if (ret)
		return ret;
	ret = regmap_set_bits(md->spm, 8, BIT(21));
	if (ret)
		return ret;
	ret = regmap_read(md->spm, 8, &value);
	if (ret)
		return ret;
	/* Same-board vendor OFF does not clear this shared SPM bit. */
	return value & BIT(21) ? 0 : -EIO;
}

static int md_flight(void *context, bool flight)
{
	struct arm_smccc_res res;

	arm_smccc_smc(MTK_SIP_KERNEL_CCCI_CONTROL, MD_FLIGHT_MODE, flight, 0, 0, 0, 0, 0, &res);
	if (res.a0 == (unsigned long)SMCCC_RET_NOT_SUPPORTED)
		return -EOPNOTSUPP;
	/* No fallback function IDs or interpretation of diagnostic a1..a3. */
	return res.a0 ? -EIO : 0;
}

static int md_domain(void *context, bool on)
{
	struct ccci_md_platform *md = context;
	int ret;

	if (on)
		ret = pm_runtime_resume_and_get(md->domain);
	else
		ret = pm_runtime_put_sync_suspend(md->domain);
	if (ret < 0)
		return ret;
	return md_domain_check(md, on);
}

static int md_handoff_check(void *context)
{
	struct ccci_md_platform *md = context;
	struct arm_smccc_res res;
	int ret;

	ret = md_domain_check(md, true);
	if (ret)
		return ret;
	/* Same-board md_start_platform(): up to 100 CHECK_DONE requests at 20 ms. */
	for (unsigned int i = 0; i < 100; i++) {
		arm_smccc_smc(MTK_SIP_KERNEL_CCCI_CONTROL, MD_POWER_CONFIG, MD_CHECK_DONE,
			      0, 0, 0, 0, 0, &res);
		if (!res.a0)
			return md_domain_check(md, true);
		if (res.a0 == (unsigned long)SMCCC_RET_NOT_SUPPORTED)
			return -EOPNOTSUPP;
		msleep(20);
	}
	return -ETIMEDOUT;
}

static int md_handoff_acquire(void *context)
{
	struct ccci_md_platform *md = context;
	int ret;

	ret = md_domain_check(md, true);
	if (ret)
		return ret;
	ret = pm_runtime_resume_and_get(md->domain);
	if (ret < 0)
		return ret;
	/* Hold the runtime reference before lifting the inherited-domain OFF veto. */
	return mt6893_md_domain_allow_off(md->domain);
}

static const struct ccci_md_power_ops md_power_ops = {
	.off_check = md_off_check,
	.rails_check = md_rails_check,
	.clocks = md_clocks,
	.srcclk = md_srcclk,
	.srclken_o1 = md_srclken_o1,
	.flight = md_flight,
	.domain = md_domain,
	.handoff_check = md_handoff_check,
	.handoff_acquire = md_handoff_acquire,
};

static int md_port_dispatch(void *context, const struct ccci_ccif_event *event)
{
	struct ccci_md_platform *md = context;

	if (event->type != CCCI_CCIF_EVENT_RING)
		return ccci_legacy_receive(md->legacy, event);
	/* The handshake forwards the accepted HS2 event to this dispatcher. */
	if (ccci_ccif_hs2_seen(md->ccif))
		ccci_md_at_hs2(md->at);
	if (IS_ENABLED(CONFIG_MTK_CCCI_CCISM_SYNC) &&
	    (event->header.channel == 2 || event->header.channel == 3))
		return ccci_scp_ccism_receive(md->scp_ccism, event);
	if (IS_ENABLED(CONFIG_MTK_CCCI_AT) && event->header.channel == 10)
		return ccci_md_at_receive(md->at, event);
	return ccci_legacy_receive(md->legacy, event);
}

static void md_ccism_work(struct work_struct *work)
{
	struct ccci_md_platform *md = container_of(to_delayed_work(work),
						   struct ccci_md_platform, ccism_work);

	if (ccci_ccif_hs2_seen(md->ccif) && !md->ccism_smc13) {
		struct arm_smccc_res res;

		/* Vendor SCP_CLK_SET_DONE, right before the first 0x119. */
		arm_smccc_smc(MTK_SIP_KERNEL_CCCI_CONTROL, 13, 0,
			      0, 0, 0, 0, 0, &res);
		md->ccism_smc13 = true;
		dev_info(md->dev, "CCISM SMC13 ret=%lu status0=0x%lx\n",
			 res.a0, res.a1);
	}
	if (ccci_scp_ccism_poll(md->scp_ccism))
		return;
	/* Bound the post-release poll so a dead modem cannot spin forever. */
	if (++md->ccism_ticks > 3000)
		return;
	schedule_delayed_work(&md->ccism_work, msecs_to_jiffies(100));
}

static int md_boot_prepare(struct ccci_md_platform *md)
{
	struct ccci_runtime_boot info = {
		.booting_start_id = 0,
		.crystal = md->crystal,
	};
	int ret;

	if (md->boot_state != MD_BOOT_IDLE)
		return -EBUSY;
	if (md->power.state != CCCI_MD_POWERED || !md->power.clocks || !md->power.domain)
		return -EHOSTDOWN;
	if (!md->ccif_prepared) {
		ret = md_domain_check(md, true);
		if (ret)
			return ret;
		ret = ccci_ccif_prepare(md->ccif);
		if (ret)
			return ret;
		md->ccif_prepared = true;
	}
	md->generation++;
	ret = ccci_nvram_cache_prepare(md->cache);
	if (!ret)
		ret = ccci_smem_clear_first(md->dev, &md->smem);
	if (!ret)
		ret = ccci_runtime_bootstrap(&md->smem, &info, md->offers);
	if (ret) {
		md->boot_state = MD_BOOT_FAILED;
		return ret;
	}
	md->boot_state = MD_BOOT_PREPARED;
	return 0;
}

static int md_release_smc(void *data)
{
	struct ccci_md_platform *md = data;
	struct arm_smccc_res res;

	arm_smccc_smc(MTK_SIP_KERNEL_CCCI_CONTROL, 6, 0,
		      0, 0, 0, 0, 0, &res);
	md->boot_ret = res.a0;
	md->boot_status0 = res.a1;
	md->boot_status1 = res.a2;
	if (res.a0 == (unsigned long)SMCCC_RET_NOT_SUPPORTED)
		return -EOPNOTSUPP;
	return res.a0 ? -EIO : 0;
}

static int md_boot_release(struct ccci_md_platform *md)
{
	int ret;

	if (md->boot_state != MD_BOOT_PREPARED)
		return -EINVAL;
	if (!ccci_legacy_fs_connected(md->legacy))
		return -EHOSTDOWN;
	ret = ccci_ccif_handshake_start(md->ccif, md->offers, md_port_dispatch, md);
	if (ret) {
		md->boot_state = MD_BOOT_FAILED;
		return ret;
	}
	/* CCISM starts only after HS2, in md_ccism_work(). */
	md->ccism_ticks = 0;
	md->ccism_smc13 = false;
	if (IS_ENABLED(CONFIG_MTK_CCCI_DPMAIF) && md->dpmaif) {
		ret = ccci_dpmaif_release_with_dl(md->dpmaif, md_release_smc, md);
	} else {
		ret = md_release_smc(md);
	}
	if (ret)
		goto fail;
	md->boot_state = MD_BOOT_RELEASED;
	if (IS_ENABLED(CONFIG_MTK_CCCI_CCISM_SYNC))
		schedule_delayed_work(&md->ccism_work, msecs_to_jiffies(100));
	return 0;
fail:
	ccci_md_at_abort(md->at, ret);
	ccci_ccif_quiesce_rx(md->ccif);
	ccci_ccif_stop(md->ccif);
	md->ccif_prepared = false;
	md->boot_state = MD_BOOT_FAILED;
	return ret;
}

static ssize_t md_power_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	static const char * const states[] = { "cold", "powered", "stopped", "lk-on", "fault" };
	struct ccci_md_platform *md = dev_get_drvdata(dev);
	ssize_t ret;

	mutex_lock(&md->lock);
	ret = sysfs_emit(buf,
			 "state=%s step=%s error=%d attempted=%u clocks=%u domain=%u cpu_release_issued=0 rails_uv=%d,%d smem_users=%u\n",
			 states[md->power.state], md->power.step, md->power.error,
			 md->power.attempted, md->power.clocks, md->power.domain,
			 md->voltage[0], md->voltage[1], md->smem.count);
	mutex_unlock(&md->lock);
	return ret;
}

static ssize_t md_power_store(struct device *dev, struct device_attribute *attr,
			      const char *buf, size_t count)
{
	struct ccci_md_platform *md = dev_get_drvdata(dev);
	int ret;

	mutex_lock(&md->lock);
	if (sysfs_streq(buf, "on")) {
		ret = ccci_md_power_on(&md->power);
		if (!ret)
			ccci_dpmaif_allow_start(md->dpmaif);
	}
	else if (sysfs_streq(buf, "takeover"))
		ret = ccci_md_power_takeover(&md->power);
	else if (sysfs_streq(buf, "off")) {
		cancel_delayed_work_sync(&md->ccism_work);
		if (md->boot_state == MD_BOOT_RELEASED) {
			ret = -EBUSY;
			goto out;
		}
		if (md->ccif_prepared) {
			ret = ccci_ccif_stop(md->ccif);
			if (ret)
				goto out;
			md->ccif_prepared = false;
		}
		ret = ccci_md_power_off(&md->power);
		if (!ret && md->boot_state != MD_BOOT_IDLE) {
			ccci_nvram_cache_stop(md->cache);
			md->boot_state = MD_BOOT_IDLE;
		}
	}
	else
		ret = -EINVAL;
	if (ret)
		dev_err(dev, "MD platform request failed at %s: %d\n", md->power.step, ret);
out:
	mutex_unlock(&md->lock);
	return ret ?: count;
}
static DEVICE_ATTR_RW(md_power);

static ssize_t md_boot_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	static const char * const states[] = { "idle", "prepared", "released", "failed" };
	struct ccci_md_platform *md = dev_get_drvdata(dev);
	const char *crystal = "unknown";
	unsigned int supported = 0;
	ssize_t ret;

	for (unsigned int i = 0; i < CCCI_RUNTIME_FEATURES; i++)
		if (md->offers[i].supported)
			supported++;
	if (md->crystal == CCCI_RUNTIME_CRYSTAL_PRESENT)
		crystal = "present";
	else if (md->crystal == CCCI_RUNTIME_CRYSTAL_ABSENT)
		crystal = "absent";
	mutex_lock(&md->lock);
	ret = sysfs_emit(buf,
			 "state=%s generation=%llu crystal=%s fs_connected=%u offers=%u boot_ret=%u status0=0x%x status1=0x%x cpu_release_issued=%u\n",
			 states[md->boot_state], md->generation, crystal,
			 ccci_legacy_fs_connected(md->legacy), supported,
			 md->boot_ret, md->boot_status0, md->boot_status1,
			 md->boot_state == MD_BOOT_RELEASED);
	mutex_unlock(&md->lock);
	return ret;
}

static ssize_t md_boot_store(struct device *dev, struct device_attribute *attr,
			     const char *buf, size_t count)
{
	struct ccci_md_platform *md = dev_get_drvdata(dev);
	int ret;

	mutex_lock(&md->lock);
	if (sysfs_streq(buf, "prepare"))
		ret = md_boot_prepare(md);
	else if (sysfs_streq(buf, "release"))
		ret = md_boot_release(md);
	else
		ret = -EINVAL;
	if (ret)
		dev_err(dev, "MD boot request failed: %d\n", ret);
	mutex_unlock(&md->lock);
	return ret ?: count;
}
static DEVICE_ATTR_RW(md_boot);

static ssize_t ccif_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct ccci_md_platform *md = dev_get_drvdata(dev);
	ssize_t ret;

	if (!md->ccif)
		return -EOPNOTSUPP;
	mutex_lock(&md->lock);
	ret = ccci_ccif_status(md->ccif, buf);
	mutex_unlock(&md->lock);
	return ret;
}

static ssize_t ccif_store(struct device *dev, struct device_attribute *attr,
			  const char *buf, size_t count)
{
	struct ccci_md_platform *md = dev_get_drvdata(dev);
	int ret;

	if (!md->ccif)
		return -EOPNOTSUPP;
	mutex_lock(&md->lock);
	if (sysfs_streq(buf, "prepare")) {
		if (md->power.state != CCCI_MD_POWERED || !md->power.clocks ||
		    !md->power.domain) {
			ret = -EHOSTDOWN;
		} else {
			ret = md_domain_check(md, true);
			if (!ret)
				ret = ccci_ccif_prepare(md->ccif);
			if (!ret)
				md->ccif_prepared = true;
		}
	} else if (sysfs_streq(buf, "stop")) {
		ret = md->ccif_prepared ? ccci_ccif_stop(md->ccif) : 0;
		if (!ret)
			md->ccif_prepared = false;
	} else {
		ret = -EINVAL;
	}
	mutex_unlock(&md->lock);
	return ret ?: count;
}
static DEVICE_ATTR_RW(ccif);

static ssize_t at_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct ccci_md_platform *md = dev_get_drvdata(dev);

	if (!md->at)
		return -EOPNOTSUPP;
	return ccci_md_at_status(md->at, buf, PAGE_SIZE);
}
static DEVICE_ATTR_RO(at);

static struct attribute *md_attrs[] = {
	&dev_attr_md_power.attr, &dev_attr_ccif.attr, &dev_attr_md_boot.attr,
	&dev_attr_at.attr, NULL
};
static const struct attribute_group md_group = { .attrs = md_attrs };

static void md_lookup_release(struct device *dev)
{
	of_node_put(dev->of_node);
	kfree(dev);
}

static int md_attach_domain(struct device *dev, struct ccci_md_platform *md)
{
	struct device_node *node;
	struct device *lookup;
	int ret;

	/* A domain on the platform node would be powered before probe runs. */
	if (of_property_present(dev->of_node, "power-domains"))
		return -EINVAL;
	node = of_get_child_by_name(dev->of_node, "power");
	if (!node)
		return -EINVAL;
	if (!of_device_is_available(node) ||
	    of_count_phandle_with_args(node, "power-domains", "#power-domain-cells") != 1) {
		of_node_put(node);
		return -EINVAL;
	}
	lookup = kzalloc_obj(*lookup);
	if (!lookup) {
		of_node_put(node);
		return -ENOMEM;
	}
	lookup->parent = dev;
	lookup->of_node = node;
	lookup->release = md_lookup_release;
	device_initialize(lookup);
	ret = dev_set_name(lookup, "%s-power", dev_name(dev));
	if (ret)
		goto put;
	ret = device_add(lookup);
	if (ret)
		goto put;
	/* attach_by_id creates a runtime-suspended device WITHOUT powering on. */
	md->domain = dev_pm_domain_attach_by_id(lookup, 0);
	if (IS_ERR_OR_NULL(md->domain)) {
		ret = md->domain ? PTR_ERR(md->domain) : -ENODEV;
		device_unregister(lookup);
		return ret;
	}
	md->lookup = lookup;
	return 0;
put:
	put_device(lookup);
	return ret;
}

static void md_domain_detach(void *data)
{
	struct ccci_md_platform *md = data;

	if (!IS_ERR_OR_NULL(md->domain)) {
		dev_pm_domain_detach(md->domain, false);
		md->domain = NULL;
	}
	if (md->lookup) {
		device_unregister(md->lookup);
		md->lookup = NULL;
	}
}

int ccci_md_platform_create(struct platform_device *pdev, const struct ccci_smem_layout *layout)
{
	static const char * const supplies[] = { "md-vmodem", "md-vsram" };
	static const char * const clocks[] = { "ccif-ap", "ccif-md", "ccif1-ap",
					      "ccif1-md", "ccif2-ap", "ccif2-md" };
	struct device *dev = &pdev->dev;
	struct ccci_md_platform *md;
	int ret;

	md = devm_kzalloc(dev, sizeof(*md), GFP_KERNEL);
	if (!md)
		return -ENOMEM;
	mutex_init(&md->lock);
	md->dev = dev;
	md->smem = *layout;
	md->spm = syscon_regmap_lookup_by_phandle(dev->of_node, "mediatek,spm");
	if (IS_ERR(md->spm))
		return PTR_ERR(md->spm);
	md->infra = syscon_regmap_lookup_by_phandle(dev->of_node, "mediatek,infracfg");
	if (IS_ERR(md->infra))
		return PTR_ERR(md->infra);
	for (unsigned int i = 0; i < ARRAY_SIZE(md->rails); i++) {
		md->rails[i] = devm_regulator_get_optional(dev, supplies[i]);
		if (IS_ERR(md->rails[i]))
			return dev_err_probe(dev, PTR_ERR(md->rails[i]),
					     "%s unavailable\n", supplies[i]);
		md->clocks[i].id = clocks[i];
	}
	ret = devm_clk_bulk_get(dev, ARRAY_SIZE(md->clocks), md->clocks);
	if (ret)
		return dev_err_probe(dev, ret, "ordinary CCIF clocks unavailable\n");
	ret = ccci_md_power_init(&md->power, &md_power_ops, md);
	if (ret)
		return ret;
	ret = md_off_check(md);
	if (ret == -EBUSY) {
		ret = md_domain_check(md, true);
		if (!ret) {
			md->power.state = CCCI_MD_INHERITED;
			md->power.step = "lk-on-held";
		}
	}
	if (ret)
		return dev_err_probe(dev, ret, "MD initial state is incomplete\n");
	ret = md_read_rails(md, md->voltage);
	if (!ret)
		ret = md_rails_check(md);
	if (ret)
		return dev_err_probe(dev, ret, "cold rail baseline unavailable/unstable\n");
	for (unsigned int i = 0; i < ARRAY_SIZE(md->rails); i++)
		dev_info(dev, "MD rail %s: %d uV, enabled=%d (not owned by AP)\n",
			 supplies[i], md->voltage[i],
			 regulator_is_enabled(md->rails[i]));
	/*
	 * Attach the power domain before creating any char devices or classes:
	 * dev_pm_domain_attach_by_id() can return -EPROBE_DEFER while the
	 * power-domain driver is still probing, and leaking the global ccci
	 * class would make the retried probe fail with -EEXIST.
	 */
	ret = md_attach_domain(dev, md);
	if (ret)
		return dev_err_probe(dev, ret, "MD1 domain attachment failed\n");
	ret = devm_add_action_or_reset(dev, md_domain_detach, md);
	if (ret)
		return ret;
	if (IS_ENABLED(CONFIG_MTK_CCCI_CCIF)) {
		md->ccif = ccci_ccif_create(pdev, &md->smem, md->infra);
		if (IS_ERR(md->ccif))
			return dev_err_probe(dev, PTR_ERR(md->ccif),
					     "CCIF reservation failed\n");
	}
	if (IS_ENABLED(CONFIG_MTK_CCCI_DPMAIF)) {
		md->dpmaif = ccci_dpmaif_find(dev);
		if (IS_ERR(md->dpmaif))
			return dev_err_probe(dev, PTR_ERR(md->dpmaif),
					     "DPMAIF unavailable\n");
		if (md->dpmaif) {
			ccci_dpmaif_set_md_base(md->dpmaif, md->smem.bank0.base);
			dev_info(dev, "DPMAIF MD bank0 base 0x%llx\n",
				 (unsigned long long)md->smem.bank0.base);
			ret = ccci_dpmaif_quiesce(md->dpmaif);
			if (ret)
				return dev_err_probe(dev, ret, "DPMAIF not quiescent\n");
		}
	}
	if (IS_ENABLED(CONFIG_MTK_CCCI_AT)) {
		md->at = ccci_md_at_create(dev, md->ccif);
		if (IS_ERR(md->at))
			return dev_err_probe(dev, PTR_ERR(md->at),
					     "AT/MUX byte pipe unavailable\n");
	}
	if (IS_ENABLED(CONFIG_MTK_CCCI_NVRAM_CACHE)) {
		md->cache = ccci_nvram_cache_create(dev, &md->smem);
		if (IS_ERR(md->cache))
			return dev_err_probe(dev, PTR_ERR(md->cache),
					     "NVRAM cache geometry unavailable\n");
	}
	if (IS_ENABLED(CONFIG_MTK_CCCI_MD_BOOT)) {
		enum ccci_rtc32k_source source;

		ret = ccci_rtc32k_read(dev, &md->crystal, &source);
		if (ret)
			return dev_err_probe(dev, ret, "32 kHz crystal fact unavailable\n");
	}
	if (IS_ENABLED(CONFIG_MTK_CCCI_CCISM_SYNC)) {
		md->scp_ccism = ccci_scp_ccism_create(dev, md->ccif, &md->smem);
		if (IS_ERR(md->scp_ccism))
			return dev_err_probe(dev, PTR_ERR(md->scp_ccism),
					     "CCISM SCP sync unavailable\n");
		INIT_DELAYED_WORK(&md->ccism_work, md_ccism_work);
	}
	platform_set_drvdata(pdev, md);
	ret = devm_device_add_group(dev, &md_group);
	if (ret) {
		platform_set_drvdata(pdev, NULL);
		return ret;
	}
	if (IS_ENABLED(CONFIG_MTK_CCCI_LEGACY)) {
		md->legacy = ccci_legacy_create(dev, md->ccif);
		if (IS_ERR(md->legacy)) {
			platform_set_drvdata(pdev, NULL);
			return dev_err_probe(dev, PTR_ERR(md->legacy),
					     "legacy CCCI endpoints unavailable\n");
		}
	}
	dev_info(dev, "MD owner ready: step=%s, SMEM retained, two rails, six CCIF clocks and MD1 attached; CPU release not issued\n",
		 md->power.step);
	return 0;
}

void ccci_md_platform_shutdown(struct platform_device *pdev)
{
	struct ccci_md_platform *md = platform_get_drvdata(pdev);
	int ret;

	if (!md)
		return;
	cancel_delayed_work_sync(&md->ccism_work);
	mutex_lock(&md->lock);
	if (md->boot_state == MD_BOOT_RELEASED) {
		dev_info(&pdev->dev, "MD CPU was released; leaving it running across shutdown\n");
		mutex_unlock(&md->lock);
		return;
	}
	if (md->ccif_prepared) {
		ret = ccci_ccif_stop(md->ccif);
		if (ret)
			goto out;
		md->ccif_prepared = false;
	}
	ret = md->power.state == CCCI_MD_INHERITED ? 0 : ccci_md_power_off(&md->power);
out:
	if (ret)
		dev_warn(&pdev->dev, "MD shutdown held at %s: %d\n", md->power.step, ret);
	mutex_unlock(&md->lock);
}
