LOCAL_DIR := $(GET_LOCAL_DIR)

WITH_DISABLE_AVB_VERIFICATION := 1

TARGET := k6895v1_64
DROIDBOOT_PLATFORM := GX4

# Toolchain compatibility (GCC 14+ turns these into hard errors by default,
# and Ubuntu GCC enables stack protector by default)
GLOBAL_COMPILEFLAGS += -Wno-error=incompatible-pointer-types -Wno-error=implicit-function-declaration -Wno-error=int-conversion
GLOBAL_COMPILEFLAGS += -fno-stack-protector
# GCC's loop-distribute-patterns pass rewrites byte loops in libc into calls to
# memset()/strlen() themselves (self-recursion -> stack overflow). Disable it.
GLOBAL_COMPILEFLAGS += -fno-tree-loop-distribute-patterns

ifeq ($(LK_AS), BL2_EXT)
BOOT_APP ?= bl2_ext
else ifeq ($(LK_AS), AEE)
BOOT_APP ?= aee

MODULE_DEPS += app/fastboot \
	app/fastboot/device_lock \
	app/fastboot/flash \
	app/fastboot/usb
else
BOOT_APP ?= mt_boot

MODULE_DEPS += app/fastboot \
	app/fastboot/device_lock \
	app/fastboot/flash \
        app/fastboot/usb
# app/droidboot_gui intentionally NOT linked: stock LK has no ABM/LVGL GUI
# here, and LVGL renders its empty dark screen over the boot logo (grey
# screen at boot).
endif

MODULE_DEPS += app/$(BOOT_APP)

MTK_LCM_COMMON_DRIVER_SUPPORT := no
# xaga panel: l16-42-02-0a dsc vdo (1080x2460)
MTK_LCM_LIST_SUPPORT="l16_42_02_0a_dsc_vdo"
MTK_LCM_PHYSICAL_ROTATION = 0
# TEE solution on this platform is Microtrust teei; needs TEE=teei passed to make
# (same as k6789v1_64.mk). Without it platform_load_tee() is the __WEAK stub and
# BL32 is never loaded -> BL31 crashes with TFA_CRASH.
MTK_TEE_DRAM_SIZE = 0x6000000
MICROTRUST_TEE_SUPPORT = yes
# Match stock LK flags (verified in stock bl2_ext): hardware RPMB secure
# storage (bit8=0), RPMB key program status flag (bit26 from
# ufs_rpmb_get_setkey_flag), log crypto enabled (bit29=1).
MICROTRUST_TEE_LOG_ENC_DISABLE = no
MICROTRUST_TEE_RPMB_SET_KEY = yes
MICROTRUST_TEE_RPMB_SET_KEY_DELAY = yes
MTK_RT4831A_SUPPORT = 1
MTK_SECURITY_SW_SUPPORT := yes
MTK_SECURITY_ANTI_ROLLBACK := no
