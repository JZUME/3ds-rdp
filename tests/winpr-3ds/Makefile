#---------------------------------------------------------------------------------
# WinPR primitives test for 3DS (T04). Built by scripts/winpr-3ds-build.sh,
# which passes WINPR_PREFIX, OPENSSL_PREFIX and COMPAT_INCLUDE.
#
# Reuses the app's platform (console, SOC init, T02 bounded connect) and diag
# (SD log, heap figures) code. include/app_version.h shadows the app's one so
# the log banner names this binary, and the log goes to its own file.
#---------------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

ifeq ($(strip $(WINPR_PREFIX)),)
$(error "Run scripts/winpr-3ds-build.sh, or set WINPR_PREFIX, OPENSSL_PREFIX and COMPAT_INCLUDE")
endif
include $(TOPDIR)/../../ports/winpr/winpr-3ds.mk

TARGET		:=	winpr-test
BUILD		:=	build
SOURCES		:=	source ../../source/platform ../../source/diag
INCLUDES	:=	include ../../include

APP_TITLE		:=	3DS RDP WinPR test
APP_DESCRIPTION	:=	WinPR primitives test (T04)
APP_AUTHOR		:=	soup-bowl

ARCH	:=	-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft

CFLAGS	:=	-g -Wall -Wextra -O2 -mword-relocations \
			-ffunction-sections -fdata-sections \
			$(ARCH)

# WinPR's compat headers must be found before libctru's (they #include_next it).
CFLAGS	+=	$(WINPR_3DS_CFLAGS) $(INCLUDE) -D__3DS__ \
			-DDIAG_LOG_PATH='DIAG_DIR "/winpr-test.log"'

ASFLAGS	:=	-g $(ARCH)
LDFLAGS	=	-specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(OUTPUT).map $(WINPR_3DS_LDFLAGS)

LIBS	:=	$(WINPR_3DS_LIBS) -lctru -lm

LIBDIRS	:=	$(CTRULIB)

#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

export OUTPUT	:=	$(CURDIR)/$(TARGET)
export TOPDIR	:=	$(CURDIR)

export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir))

export DEPSDIR	:=	$(CURDIR)/$(BUILD)

# The T02 harness UI is not part of this binary.
CFILES		:=	$(filter-out net_harness.c,$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c))))

export LD	:=	$(CC)

export OFILES	:=	$(CFILES:.c=.o)

export INCLUDE	:=	$(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
			$(foreach dir,$(LIBDIRS),-I$(dir)/include) \
			-I$(CURDIR)/$(BUILD)

export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L$(dir)/lib)

export _3DSXDEPS	:=	$(OUTPUT).smdh
export _3DSXFLAGS	+=	--smdh=$(CURDIR)/$(TARGET).smdh

.PHONY: all clean

all: $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

$(BUILD):
	@mkdir -p $@

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).3dsx $(OUTPUT).smdh $(TARGET).elf $(TARGET).map

#---------------------------------------------------------------------------------
else

$(OUTPUT).3dsx	:	$(OUTPUT).elf $(_3DSXDEPS)

$(OUTPUT).elf	:	$(OFILES)

-include $(DEPSDIR)/*.d

#---------------------------------------------------------------------------------
endif
