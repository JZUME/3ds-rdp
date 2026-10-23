#---------------------------------------------------------------------------------
.SUFFIXES:
#---------------------------------------------------------------------------------

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

#---------------------------------------------------------------------------------
# FreeRDP backend (T05). The app is only built with it (T26):
# scripts/freerdp-3ds-build.sh cross-builds FreeRDP, WinPR and OpenSSL and
# passes FREERDP_PREFIX, WINPR_PREFIX, OPENSSL_PREFIX and COMPAT_INCLUDE.
# Without them only `make clean` and `make toolchain-info` run.
#---------------------------------------------------------------------------------
ifneq ($(strip $(FREERDP_PREFIX)),)
include $(TOPDIR)/ports/freerdp/freerdp-3ds.mk
else ifneq ($(filter-out clean toolchain-info,$(or $(MAKECMDGOALS),all)),)
$(error The app needs FreeRDP: build it with scripts/freerdp-3ds-build.sh (BUILD_CIA=1 for the .cia))
endif

#---------------------------------------------------------------------------------
# `make PROFILE=1` (T25): the T08/T09 measurements, left out by default. Times
# FreeRDP's pixel copies and colour conversion by wrapping them at link time,
# runs the bitmap cache trace and logs the profile every 10 s (rdp_graphics.c).
#---------------------------------------------------------------------------------
ifeq ($(strip $(PROFILE)),1)
PROFILE_CFLAGS	:=	-DRDP_PROFILE
RDP_LDFLAGS	:=	-Wl,--wrap=freerdp_image_copy,--wrap=freerdp_image_copy_no_overlap
endif

# T19: the system keyboard's shared memory is cleared before it is freed after a password (secret_input.c).
SECRET_LDFLAGS	:=	-Wl,--wrap=memalign,--wrap=free

#---------------------------------------------------------------------------------
# TARGET is the name of the output
# BUILD is the directory where object files & intermediate files will be placed
# SOURCES is a list of directories containing source code
# DATA is a list of directories containing data files
# INCLUDES is a list of directories containing header files
# GRAPHICS is a list of directories containing graphics files
# GFXBUILD is the directory where converted graphics files will be placed
# If set to $(BUILD), it will statically link in the converted
# files as if they were data files.
#
# NO_SMDH: if set to anything, no SMDH file is generated.
# ROMFS is the directory which contains the RomFS, relative to the Makefile (Optional)
# APP_TITLE is the name of the app stored in the SMDH file (Optional)
# APP_DESCRIPTION is the description of the app stored in the SMDH file (Optional)
# APP_AUTHOR is the author of the app stored in the SMDH file (Optional)
# ICON is the filename of the icon (.png), relative to the project folder.
# If not set, it attempts to use one of the following (in this order):
# - $(TARGET).png
# - icon.png
# - $(DEVKITPRO)/libctru/default_icon.png
#---------------------------------------------------------------------------------
TARGET		:=	3ds-rdp
BUILD		:=	build
SOURCES		:=	source source/platform source/graphics source/diag source/config source/ui source/rdp
DATA		:=	data
INCLUDES	:=	include
GRAPHICS	:=	gfx
GFXBUILD	:=	$(BUILD)

APP_TITLE		:=	3DS RDP
APP_DESCRIPTION	:=	Native RDP client for Nintendo 3DS
APP_AUTHOR		:=	soup-bowl
ICON			:=	icon.png

#---------------------------------------------------------------------------------
# `make cia` (needs makerom and bannertool: scripts/cia-tools.sh installs them)
# CIA_RSF is the makerom settings, BANNER_IMAGE (256x128) and BANNER_AUDIO (wav)
# the HOME Menu banner. The title ID is 00040000-000<APP_UNIQUE_ID>00.
#---------------------------------------------------------------------------------
APP_PRODUCT_CODE	:=	CTR-H-3RDP
APP_UNIQUE_ID		:=	0xF3D52
CIA_RSF			:=	cia/3ds-rdp.rsf
BANNER_IMAGE		:=	cia/banner.png
BANNER_AUDIO		:=	cia/banner.wav

#---------------------------------------------------------------------------------
# options for code generation
#---------------------------------------------------------------------------------
ARCH	:=	-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft

CFLAGS	:=	-g -Wall -Wextra -O2 -mword-relocations \
			-ffunction-sections -fdata-sections \
			$(ARCH)

# FreeRDP's flags first: its compat headers must precede libctru's (they #include_next it).
CFLAGS	+=	$(FREERDP_3DS_CFLAGS) $(INCLUDE) -D__3DS__ $(PROFILE_CFLAGS)

CXXFLAGS	:= $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++11

ASFLAGS	:=	-g $(ARCH)
LDFLAGS	=	-specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map) $(FREERDP_3DS_LDFLAGS) $(RDP_LDFLAGS) $(SECRET_LDFLAGS)

LIBS	:= $(FREERDP_3DS_LIBS) -lctru -lm

#---------------------------------------------------------------------------------
# list of directories containing libraries, this must be the top level containing
# include and lib
#---------------------------------------------------------------------------------
LIBDIRS	:= $(CTRULIB)

#---------------------------------------------------------------------------------
# no real need to edit anything past this point unless you need to add additional
# rules for different file extensions
#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

export OUTPUT	:=	$(CURDIR)/$(TARGET)
export TOPDIR	:=	$(CURDIR)

export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) \
			$(foreach dir,$(GRAPHICS),$(CURDIR)/$(dir)) \
			$(foreach dir,$(DATA),$(CURDIR)/$(dir))

export DEPSDIR	:=	$(CURDIR)/$(BUILD)

CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
PICAFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.v.pica)))
SHLISTFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.shlist)))
GFXFILES	:=	$(foreach dir,$(GRAPHICS),$(notdir $(wildcard $(dir)/*.t3s)))
BINFILES	:=	$(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*)))

#---------------------------------------------------------------------------------
# use CXX for linking C++ projects, CC for standard C
#---------------------------------------------------------------------------------
ifeq ($(strip $(CPPFILES)),)
#---------------------------------------------------------------------------------
	export LD	:=	$(CC)
#---------------------------------------------------------------------------------
else
#---------------------------------------------------------------------------------
	export LD	:=	$(CXX)
#---------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------

#---------------------------------------------------------------------------------
ifeq ($(GFXBUILD),$(BUILD))
#---------------------------------------------------------------------------------
export T3XFILES := $(GFXFILES:.t3s=.t3x)
#---------------------------------------------------------------------------------
else
#---------------------------------------------------------------------------------
export ROMFS_T3XFILES	:=	$(patsubst %.t3s, $(GFXBUILD)/%.t3x, $(GFXFILES))
export T3XHFILES		:=	$(patsubst %.t3s, $(BUILD)/%.h, $(GFXFILES))
#---------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------

export OFILES_SOURCES 	:=	$(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)

export OFILES_BIN	:=	$(addsuffix .o,$(BINFILES)) \
			$(PICAFILES:.v.pica=.shbin.o) $(SHLISTFILES:.shlist=.shbin.o) \
			$(addsuffix .o,$(T3XFILES))

export OFILES := $(OFILES_BIN) $(OFILES_SOURCES)

export HFILES	:=	$(PICAFILES:.v.pica=_shbin.h) $(SHLISTFILES:.shlist=_shbin.h) \
			$(addsuffix .h,$(subst .,_,$(BINFILES))) \
			$(GFXFILES:.t3s=.h)

export INCLUDE	:=	$(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
			$(foreach dir,$(LIBDIRS),-I$(dir)/include) \
			-I$(CURDIR)/$(BUILD)

export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L$(dir)/lib)

export _3DSXDEPS	:=	$(if $(NO_SMDH),,$(OUTPUT).smdh)

ifeq ($(strip $(ICON)),)
	icons := $(wildcard *.png)

	ifneq (,$(findstring $(TARGET).png,$(icons)))
		export APP_ICON := $(TOPDIR)/$(TARGET).png
	else
		ifneq (,$(findstring icon.png,$(icons)))
			export APP_ICON := $(TOPDIR)/icon.png
		endif
	endif
else
	export APP_ICON := $(TOPDIR)/$(ICON)
endif

ifeq ($(strip $(NO_SMDH)),)
	export _3DSXFLAGS += --smdh=$(CURDIR)/$(TARGET).smdh
endif

ifneq ($(ROMFS),)
	export _3DSXFLAGS += --romfs=$(CURDIR)/$(ROMFS)
endif

#---------------------------------------------------------------------------------
# Version the app reports (include/app_version.h). The release workflow passes
# APP_VERSION from the release tag; otherwise it is the short commit hash, or
# "dev" outside a git checkout. The header is only rewritten when the value
# changes, so the files that include it rebuild then and only then.
#---------------------------------------------------------------------------------
APP_VERSION	?=	$(shell git -C $(CURDIR) rev-parse --short HEAD 2>/dev/null)
ifeq ($(strip $(APP_VERSION)),)
APP_VERSION	:=	dev
endif
VERSION_H	:=	$(CURDIR)/$(BUILD)/app_version_gen.h

ifneq ($(MAKECMDGOALS),clean)
$(shell mkdir -p $(BUILD) && printf '\043define APP_VERSION "%s"\n' '$(APP_VERSION)' > $(VERSION_H).tmp && \
	{ cmp -s $(VERSION_H).tmp $(VERSION_H) && rm -f $(VERSION_H).tmp || mv -f $(VERSION_H).tmp $(VERSION_H); })
endif

.PHONY: all cia clean toolchain-info

#---------------------------------------------------------------------------------
all: $(BUILD) $(GFXBUILD) $(DEPSDIR) $(ROMFS_T3XFILES) $(T3XHFILES)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

$(BUILD):
	@mkdir -p $@

ifneq ($(GFXBUILD),$(BUILD))
$(GFXBUILD):
	@mkdir -p $@
endif

ifneq ($(DEPSDIR),$(BUILD))
$(DEPSDIR):
	@mkdir -p $@
endif

#---------------------------------------------------------------------------------
clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).3dsx $(TARGET).cia $(OUTPUT).smdh $(TARGET).elf $(GFXBUILD)

#---------------------------------------------------------------------------------
# The CIA is made from the same .elf and .smdh as the .3dsx. Its version is
# APP_VERSION when that is a release number (1.2.3, or 1.2 for 1.2.0), else 0.0.0.
#---------------------------------------------------------------------------------
CIA_VERSION	:=	$(subst ., ,$(shell printf '%s' '$(APP_VERSION)' | sed -nE 's/^([0-9]+)\.([0-9]+)(\.([0-9]+))?([^0-9].*)?$$/\1.\2.\4/p' | sed 's/\.$$/.0/'))
ifeq ($(words $(CIA_VERSION)),3)
CIA_MAJOR	:=	$(word 1,$(CIA_VERSION))
CIA_MINOR	:=	$(word 2,$(CIA_VERSION))
CIA_MICRO	:=	$(word 3,$(CIA_VERSION))
else
CIA_MAJOR	:=	0
CIA_MINOR	:=	0
CIA_MICRO	:=	0
endif

cia: all
	@command -v bannertool >/dev/null && command -v makerom >/dev/null || \
		{ echo "make cia needs bannertool and makerom on PATH: run scripts/cia-tools.sh" >&2; exit 1; }
	@bannertool makebanner -i $(BANNER_IMAGE) -a $(BANNER_AUDIO) -o $(BUILD)/banner.bnr
	@makerom -f cia -o $(OUTPUT).cia -target t -exefslogo -rsf $(CIA_RSF) \
		-elf $(OUTPUT).elf -icon $(OUTPUT).smdh -banner $(BUILD)/banner.bnr \
		-major $(CIA_MAJOR) -minor $(CIA_MINOR) -micro $(CIA_MICRO) \
		-DAPP_PRODUCT_CODE=$(APP_PRODUCT_CODE) -DAPP_UNIQUE_ID=$(APP_UNIQUE_ID)
	@echo built ... $(TARGET).cia "(version $(CIA_MAJOR).$(CIA_MINOR).$(CIA_MICRO))"

#---------------------------------------------------------------------------------
toolchain-info:
	@./scripts/print-toolchain.sh

#---------------------------------------------------------------------------------
$(GFXBUILD)/%.t3x	$(BUILD)/%.h	: %.t3s
#---------------------------------------------------------------------------------
	@echo $(notdir $<)
	@tex3ds -i $< -H $(BUILD)/$*.h -d $(DEPSDIR)/$*.d -o $(GFXBUILD)/$*.t3x

#---------------------------------------------------------------------------------
else

#---------------------------------------------------------------------------------
# main targets
#---------------------------------------------------------------------------------
$(OUTPUT).3dsx	:	$(OUTPUT).elf $(_3DSXDEPS)

$(OFILES_SOURCES) : $(HFILES)

$(OUTPUT).elf	:	$(OFILES)

#---------------------------------------------------------------------------------
# you need a rule like this for each extension you use as binary data
#---------------------------------------------------------------------------------
%.bin.o	%_bin.h :	%.bin
#---------------------------------------------------------------------------------
	@echo $(notdir $<)
	@$(bin2o)

#---------------------------------------------------------------------------------
.PRECIOUS	:	%.t3x %.shbin
#---------------------------------------------------------------------------------
%.t3x.o	%_t3x.h :	%.t3x
#---------------------------------------------------------------------------------
	$(SILENTMSG) $(notdir $<)
	$(bin2o)

#---------------------------------------------------------------------------------
%.shbin.o %_shbin.h : %.shbin
#---------------------------------------------------------------------------------
	$(SILENTMSG) $(notdir $<)
	$(bin2o)

-include $(DEPSDIR)/*.d

#---------------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------------
