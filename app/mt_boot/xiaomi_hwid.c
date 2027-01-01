/*
 * Xiaomi mi_hwid boot tag handling.
 *
 * The stock (Xiaomi) preloader computes the device hardware identity and hands
 * it over to the next stage through the "mi_hwid" pl_boottag (id 0x88611029).
 * The stock LK consumes that tag and appends the information to the kernel
 * command line, e.g.
 *
 *   androidboot.hwc=CN androidboot.hwlevel=MP androidboot.hwversion=3.9.0
 *   androidboot.product.hardware.sku=xaga hwid.sku=xaga
 *    hwid.country=CN hwid.level=MP hwid.version=3.9.0 hwid.project_adc=.. hwid.build_adc=..
 *
 * Android's kernel module loader turns "hwid.*" cmdline entries into module
 * parameters for hwid.ko (sku/version/level/country/project_adc/build_adc).
 * Without them get_hw_sku() returns NULL and drivers calling it (bq28z610,
 * sc8561, ...) dereference NULL during probe.
 */
#include <debug.h>
#include <lib/kcmdline.h>
#include <lib/pl_boottags.h>
#include <lk/init.h>
#include <platform.h>
#include <platform/memory_layout.h>
#include <stdio.h>
#include <string.h>
#include <trace.h>

#define LOCAL_TRACE 0

#define XIAOMI_BOOT_TAG_MI_HWID 0x88611029

/* "sku" of this product; the stock LK derives it from the project id, which
 * is board specific, so it is fixed here for xaga. */
#define XIAOMI_PRODUCT_SKU "xaga"

/* values reported by the stock preloader for xaga (see its "[pl] pl hw_level
 * = MP, hw_version = 3.9.0, country = CN" log); used when the mi_hwid boot tag
 * is not available */
#define XIAOMI_FALLBACK_LEVEL   "MP"
#define XIAOMI_FALLBACK_VERSION "3.9.0"
#define XIAOMI_FALLBACK_COUNTRY "CN"

/* payload layout produced by the stock preloader (88 bytes) */
struct xiaomi_hwid_info {
	char hw_level[16];   /* +0x00 e.g. "MP"        */
	char hw_version[16]; /* +0x10 e.g. "3.9.0"     */
	char hwc[16];        /* +0x20 e.g. "CN"        */
	u8 unknown[32];      /* +0x30                  */
	u32 project_adc;     /* +0x50                  */
	u32 build_adc;       /* +0x54                  */
};

static struct xiaomi_hwid_info xh;
static int xh_valid;

#define boot_tag_next(t)    ((void *)(t) + (t)->hdr.size)

/* Dump the pl_boottag list so it is visible what the previous stages left. */
static void xiaomi_hwid_dump_tags(uint level)
{
	struct boot_tag *tag;
	struct boot_tag *start = (struct boot_tag *)PL_BOOTTAGS_BASE;
	int n = 0;

	for (tag = start; tag->hdr.size; tag = boot_tag_next(tag)) {
		dprintf(INFO, "XHWTAG[%d] id=0x%x size=0x%x\n", n, tag->hdr.tag, tag->hdr.size);
		if (++n >= 64)
			break;
	}
	dprintf(INFO, "XHWTAG total=%d\n", n);
}
LK_INIT_HOOK(xiaomi_hwid_dump_tags, xiaomi_hwid_dump_tags, LK_INIT_LEVEL_PLATFORM_EARLY);

static void pl_boottags_mi_hwid_hook(struct boot_tag *tag)
{
	size_t len = tag->hdr.size - sizeof(struct boot_tag_header);

	dprintf(INFO, "[mi_hwid] tag found, size=%u\n", tag->hdr.size);

	if (len < sizeof(xh)) {
		dprintf(CRITICAL, "[mi_hwid] unexpected tag size %zu\n", len);
		return;
	}

	memcpy(&xh, &tag->data, sizeof(xh));
	/* make sure the strings are terminated */
	xh.hw_level[sizeof(xh.hw_level) - 1] = '\0';
	xh.hw_version[sizeof(xh.hw_version) - 1] = '\0';
	xh.hwc[sizeof(xh.hwc) - 1] = '\0';
	xh_valid = 1;

	dprintf(INFO, "[mi_hwid] level=%s version=%s country=%s project_adc=%u build_adc=%u\n",
		xh.hw_level, xh.hw_version, xh.hwc, xh.project_adc, xh.build_adc);
}
PL_BOOTTAGS_INIT_HOOK(mi_hwid, XIAOMI_BOOT_TAG_MI_HWID, pl_boottags_mi_hwid_hook);

void xiaomi_hwid_append_cmdline(void)
{
	const char *level;
	const char *version;
	const char *country;
	char buf[256];
	int n;

	if (xh_valid) {
		level   = xh.hw_level;
		version = xh.hw_version;
		country = xh.hwc;
		n = snprintf(buf, sizeof(buf),
			" hwid.country=%s hwid.level=%s hwid.version=%s hwid.project_adc=%d hwid.build_adc=%d",
			xh.hwc, xh.hw_level, xh.hw_version, xh.project_adc, xh.build_adc);
		if (n > 0 && n < (int)sizeof(buf))
			kcmdline_append(buf);
	} else {
		/* mi_hwid boot tag not provided; fall back to the values this
		 * product reports */
		level   = XIAOMI_FALLBACK_LEVEL;
		version = XIAOMI_FALLBACK_VERSION;
		country = XIAOMI_FALLBACK_COUNTRY;
		kcmdline_append(" hwid.country=" XIAOMI_FALLBACK_COUNTRY
				" hwid.level=" XIAOMI_FALLBACK_LEVEL
				" hwid.version=" XIAOMI_FALLBACK_VERSION);
		dprintf(INFO, "[mi_hwid] tag not found, use fallback values\n");
	}

	n = snprintf(buf, sizeof(buf),
		"androidboot.hwc=%s androidboot.hwlevel=%s androidboot.hwversion=%s",
		country, level, version);
	if (n > 0 && n < (int)sizeof(buf))
		kcmdline_append(buf);

	kcmdline_append("androidboot.product.hardware.sku=" XIAOMI_PRODUCT_SKU
			" hwid.sku=" XIAOMI_PRODUCT_SKU);
}
