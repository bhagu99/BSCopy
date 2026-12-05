################################################################################
#
# bscopy
#
################################################################################

BSCOPY_VERSION = $(shell cat $(BR2_EXTERNAL_BSCOPY_PATH)/../VERSION)
BSCOPY_SITE = $(BR2_EXTERNAL_BSCOPY_PATH)/../src/bscopy
BSCOPY_SITE_METHOD = local
BSCOPY_LICENSE = MIT
BSCOPY_DEPENDENCIES = freetype host-pkgconf

define BSCOPY_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D) \
		CC="$(TARGET_CC)" \
		CFLAGS="$(TARGET_CFLAGS)" \
		LDFLAGS="$(TARGET_LDFLAGS)" \
		PKG_CONFIG="$(PKG_CONFIG_HOST_BINARY)" \
		VERSION="$(BSCOPY_VERSION)"
endef

define BSCOPY_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/bscopy $(TARGET_DIR)/usr/bin/bscopy
endef

$(eval $(generic-package))
