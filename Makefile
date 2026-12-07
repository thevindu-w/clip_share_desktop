# Makefile - makefile
# Copyright (C) 2024-2025 H. Thevindu J. Wijesekera

# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.

# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.

# You should have received a copy of the GNU General Public License
# along with this program. If not, see <https://www.gnu.org/licenses/>.

MAKEFLAGS+= -j4 --warn-undefined-variables --no-builtin-rules

SHELL:=bash
.SHELLFLAGS:=-eu -o pipefail -c
.ONESHELL:
.DELETE_ON_ERROR:

PROGRAM_NAME=clip-share-client
PROGRAM_NAME_NO_SSL:=$(PROGRAM_NAME)-no-ssl

SRC_DIR=src
BUILD_DIR=build

MIN_PROTO=1
MAX_PROTO=4

CC=gcc
CPP=cpp
CFLAGS=-c -pipe --std=gnu11 -fstack-protector -fstack-protector-all -Wall -Wextra -Wdouble-promotion -Wformat=2 -Wformat-nonliteral -Wformat-security -Wnull-dereference -Winit-self -Wmissing-include-dirs -Wswitch-default -Wstrict-overflow=4 -Wconversion -Wfloat-equal -Wshadow -Wpointer-arith -Wundef -Wbad-function-cast -Wcast-qual -Wcast-align -Wwrite-strings -Waggregate-return -Wstrict-prototypes -Wold-style-definition -Wmissing-prototypes -Wredundant-decls -Wnested-externs -Woverlength-strings
CFLAGS_DEBUG=-g -DDEBUG_MODE
CPPFLAGS?=
override CPPFLAGS:=-I$(SRC_DIR) $(CPPFLAGS)
LDFLAGS?=
VPATH=$(SRC_DIR)

OBJS_C=main.o clients/cli_client.o clients/udp_scan.o clients/common.o proto/selector.o proto/versions.o proto/methods.o utils/utils.o utils/net_utils.o utils/list_utils.o utils/config.o utils/kill_others.o utils/background_sync.o
OBJS_C_WEB=clients/gui_client.o
OBJS_S=
OBJS_M=
OBJS_BIN=

OTHER_DEPENDENCIES=
LINK_FLAGS=$(LDFLAGS)

ifeq ($(OS),Windows_NT)
    detected_OS := Windows
	ARCH?=x86_64
else
    detected_OS := $(shell sh -c 'uname 2>/dev/null || echo Unknown')
	ARCH?=$(shell sh -c 'uname -m 2>/dev/null || echo Unknown')
	ifeq ($(ARCH),aarch64)
		ARCH:=arm64
	endif
endif

NO_WEB?=0
NO_STATUS_ICON?=0
CLI_ONLY?=0
ifeq ($(CLI_ONLY),1)
	override NO_WEB=1
	override NO_STATUS_ICON=1
endif

ifeq ($(ARCH),x86)
	BUILD_DIR:=$(BUILD_DIR)_x86
	CFLAGS+= -m32
	LDLIBS+= -m32
	PROGRAM_NAME:=$(PROGRAM_NAME)32
	PROGRAM_NAME_NO_SSL:=$(PROGRAM_NAME_NO_SSL)32
endif

ifeq ($(detected_OS),Linux)
	OBJS_C+= utils/listener_linux.o xclip/xclip.o xclip/xclib.o
	CFLAGS+= -ftree-vrp -Wformat-signedness -Wshift-overflow=2 -Wstringop-overflow=4 -Walloc-zero -Wduplicated-branches -Wduplicated-cond -Wtrampolines -Wjump-misses-init -Wlogical-op -Wvla-larger-than=65536
	ifneq ($(NO_STATUS_ICON),1)
		OBJS_C+= utils/linux_status_icon.o
		OBJS_S+= res/linux/icon_blob.o
		CFLAGS+= $(shell pkg-config --cflags gtk+-3.0 ayatana-appindicator3-0.1)
	endif
	CFLAGS_OPTIM=-Os
	LDLIBS_NO_SSL=-lunistring -lX11 -lXmu -lXt -lXfixes -lpthread -ldl
	LDLIBS_MHD=-lmicrohttpd
	LDLIBS_SSL=-lssl -lcrypto
	LINK_FLAGS+= -no-pie -Wl,-s,--gc-sections
else ifeq ($(detected_OS),Windows)
	OBJS_C+= utils/listener_windows.o utils/win_image.o
	CFLAGS+= -Wformat-signedness
	CFLAGS_OPTIM=-O3
	OTHER_DEPENDENCIES+= res/win/app.coff
	LDLIBS_NO_SSL=-l:libunistring.a -l:libpng16.a -l:libz.a -lws2_32 -lgdi32 -lIphlpapi
	LDLIBS_MHD=-l:libmicrohttpd.a
	LDLIBS_SSL=-l:libssl.a -l:libcrypto.a -lcrypt32
	ifeq ($(ARCH),x86_64)
		CC=clang
		OBJS_C+= utils/win_load_lib.o
	else
		CFLAGS+= -ftree-vrp -Wshift-overflow=2 -Wstringop-overflow=4 -Walloc-zero -Wduplicated-branches -Wduplicated-cond -Wtrampolines -Wjump-misses-init -Wlogical-op -Wvla-larger-than=65536
		CFLAGS+= -D__USE_MINGW_ANSI_STDIO
		LDLIBS_NO_SSL+= -lShcore -lUserenv -lBcrypt
		LINK_FLAGS+= -no-pie
	endif
	PROGRAM_NAME:=$(PROGRAM_NAME).exe
	PROGRAM_NAME_NO_SSL:=$(PROGRAM_NAME_NO_SSL).exe
else ifeq ($(detected_OS),Darwin)
	override CPPFLAGS+= -I$(shell brew --prefix openssl@3)/include -I$(shell brew --prefix)/include
	LINK_FLAGS+= -L$(shell brew --prefix openssl@3)/lib -L$(shell brew --prefix)/lib
	OBJS_M=utils/listener_macos.o utils/mac_utils.o
	ifneq ($(NO_STATUS_ICON),1)
		OBJS_M+= utils/mac_menu.o
		OBJS_BIN+= res/mac/icon.o
	endif
	CFLAGS+= -fobjc-arc
	CFLAGS_OPTIM=-O3
	LDLIBS_NO_SSL=-framework AppKit -lunistring -lobjc
	LDLIBS_MHD=-lmicrohttpd
	LDLIBS_SSL=-lssl -lcrypto
else
$(error ClipShare is not supported on this platform!)
endif

ifeq ($(NO_WEB),1)
	CFLAGS+= -DNO_WEB=1
else
	OBJS_C:=$(OBJS_C) $(OBJS_C_WEB)
	OBJS_BIN:=res/page.o $(OBJS_BIN)
	LDLIBS_NO_SSL:=$(LDLIBS_MHD) $(LDLIBS_NO_SSL)
endif
ifeq ($(NO_STATUS_ICON),1)
	CFLAGS+= -DNO_STATUS_ICON=1
endif
LDLIBS=$(LDLIBS_SSL) $(LDLIBS_NO_SSL)
CFLAGS+= -DINFO_NAME=\"clip_share\" -DPROTOCOL_MIN=$(MIN_PROTO) -DPROTOCOL_MAX=$(MAX_PROTO)
CFLAGS_OPTIM+= -Werror
CFLAGS:=$(CPPFLAGS) $(CFLAGS)

VERSION_FILE=$(SRC_DIR)/res/version
ifeq (4.2,$(firstword $(sort $(MAKE_VERSION) 4.2)))
	VERSION_INFO=$(file < $(VERSION_FILE))
else
	VERSION_INFO=$(shell cat $(VERSION_FILE))
endif
VERSION_MAJOR=$(word 2 ,$(subst =, ,$(filter VERSION_MAJOR=%,$(VERSION_INFO))))
VERSION_MINOR=$(word 2 ,$(subst =, ,$(filter VERSION_MINOR=%,$(VERSION_INFO))))
VERSION_PATCH=$(word 2 ,$(subst =, ,$(filter VERSION_PATCH=%,$(VERSION_INFO))))
VERSION=$(VERSION_MAJOR).$(VERSION_MINOR).$(VERSION_PATCH)
CFLAGS+= -DVERSION=\"$(VERSION)\"

OBJS_C:=$(addprefix $(BUILD_DIR)/,$(OBJS_C))
OBJS_S:=$(addprefix $(BUILD_DIR)/,$(OBJS_S))
OBJS_M:=$(addprefix $(BUILD_DIR)/,$(OBJS_M))
OBJS_BIN:=$(addprefix $(BUILD_DIR)/,$(OBJS_BIN))
OTHER_DEPENDENCIES:=$(addprefix $(BUILD_DIR)/,$(OTHER_DEPENDENCIES))

# append '_debug' to objects for debug executable to prevent overwriting objects for main build
DEBUG_OBJS_C=$(OBJS_C:.o=_debug.o)
DEBUG_OBJS_S=$(OBJS_S:.o=_debug.o)
DEBUG_OBJS_M=$(OBJS_M:.o=_debug.o)
DEBUG_OBJS_BIN=$(OBJS_BIN:.o=_debug.o)
DEBUG_OBJS=$(DEBUG_OBJS_C) $(DEBUG_OBJS_S) $(DEBUG_OBJS_M) $(DEBUG_OBJS_BIN)

# append '_no_ssl' to objects for clip-share-client-no-ssl executable to prevent overwriting objects for clip-share-client
NO_SSL_OBJS_C=$(OBJS_C:.o=_no_ssl.o)
NO_SSL_OBJS_S=$(OBJS_S:.o=_no_ssl.o)
NO_SSL_OBJS_M=$(OBJS_M:.o=_no_ssl.o)
NO_SSL_OBJS_BIN=$(OBJS_BIN:.o=_no_ssl.o)
NO_SSL_OBJS=$(NO_SSL_OBJS_C) $(NO_SSL_OBJS_S) $(NO_SSL_OBJS_M) $(NO_SSL_OBJS_BIN)

OBJS=$(OBJS_C) $(OBJS_S) $(OBJS_M) $(OBJS_BIN)
ALL_DEPENDENCIES=$(OBJS) $(DEBUG_OBJS) $(NO_SSL_OBJS) $(OTHER_DEPENDENCIES) $(OBJS_BIN:$(BUILD_DIR)/%.o=$(SRC_DIR)/%_.c)
DIRS=$(foreach file,$(ALL_DEPENDENCIES),$(dir $(file)))
DIRS:=$(sort $(DIRS))

$(PROGRAM_NAME): $(OBJS) $(OTHER_DEPENDENCIES)
	@echo CCLD $$'\t' $@
	@$(CC) $^ $(LINK_FLAGS) $(LDLIBS) -o $@
	@if [ "${detected_OS}" = 'Windows' ] && [ "${ARCH}" = 'x86_64' ]; then\
		echo PatchPE $$'\t' $@;\
		MSYS2_ARG_CONV_EXCL='/DependentLoadFlags' PatchPE.exe $@ /DependentLoadFlags 0x800 >/dev/null;\
	fi

$(PROGRAM_NAME_NO_SSL): $(NO_SSL_OBJS) $(OTHER_DEPENDENCIES)
	@echo CCLD $$'\t' $@
	@$(CC) $^ $(LINK_FLAGS) $(LDLIBS_NO_SSL) -o $@
	@if [ "${detected_OS}" = 'Windows' ] && [ "${ARCH}" = 'x86_64' ]; then\
		echo PatchPE $$'\t' $@;\
		MSYS2_ARG_CONV_EXCL='/DependentLoadFlags' PatchPE.exe $@ /DependentLoadFlags 0x800 >/dev/null;\
	fi

.SECONDEXPANSION:
$(ALL_DEPENDENCIES): %: | $$(dir %)

$(OBJS_C): $(BUILD_DIR)/%.o: %.c
$(OBJS_M): $(BUILD_DIR)/%.o: %.m
$(OBJS_S): $(BUILD_DIR)/%.o: %.S
$(OBJS_BIN): $(BUILD_DIR)/%.o: %_.c
$(BUILD_DIR)/main.o: $(VERSION_FILE)
$(OBJS):
	@echo CC $$'\t' $@
	@$(CC) $(CFLAGS_OPTIM) $(CFLAGS) -fno-pie $< -o $@

$(DEBUG_OBJS_C): $(BUILD_DIR)/%_debug.o: %.c
$(DEBUG_OBJS_M): $(BUILD_DIR)/%_debug.o: %.m
$(DEBUG_OBJS_S): $(BUILD_DIR)/%_debug.o: %.S
$(DEBUG_OBJS_BIN): $(BUILD_DIR)/%_debug.o: %_.c
$(BUILD_DIR)/main_debug.o: $(VERSION_FILE)
$(DEBUG_OBJS):
	@echo CC $$'\t' $@
	@$(CC) $(CFLAGS) $(CFLAGS_DEBUG) $< -o $@

$(NO_SSL_OBJS_C): $(BUILD_DIR)/%_no_ssl.o: %.c
$(NO_SSL_OBJS_M): $(BUILD_DIR)/%_no_ssl.o: %.m
$(NO_SSL_OBJS_S): $(BUILD_DIR)/%_no_ssl.o: %.S
$(NO_SSL_OBJS_BIN): $(BUILD_DIR)/%_no_ssl.o: %_.c
$(BUILD_DIR)/main_no_ssl.o: $(VERSION_FILE)
$(NO_SSL_OBJS):
	@echo CC $$'\t' $@
	@$(CC) $(CFLAGS_OPTIM) $(CFLAGS) -DNO_SSL -fno-pie $< -o $@

$(SRC_DIR)/res/page_.c: res/page.html
	@echo generate $$'\t' $@
	@cd $(dir $@) && \
	xxd -i $(notdir $<) >$(notdir $@)

$(BUILD_DIR)/res/win/app.coff: res/win/app_.rc res/win/resource.h
	@echo windres $$'\t' $@
	@windres -I$(SRC_DIR) $< -O coff -o $@

$(SRC_DIR)/res/win/app_.rc: res/win/app.rc $(VERSION_FILE)
	@echo CPP $$'\t' $@
	@$(CPP) -I$(SRC_DIR) -P -DVERSION_MAJOR=$(VERSION_MAJOR) -DVERSION_MINOR=$(VERSION_MINOR) -DVERSION_PATCH=$(VERSION_PATCH) -DVERSION=\"$(VERSION)\" $< -o $@

$(SRC_DIR)/res/mac/icon_.c: res/mac/icon.png
	@echo generate $$'\t' $@
	@cd $(dir $@) && \
	xxd -i $(notdir $<) >$(notdir $@)

$(DIRS):
	@echo create directory $@
	@mkdir -p $@

.PHONY: all clean debug no_ssl test check

all: $(PROGRAM_NAME) $(PROGRAM_NAME_NO_SSL)

debug: $(DEBUG_OBJS) $(OTHER_DEPENDENCIES)
	@echo CCLD $$'\t' $@ $(PROGRAM_NAME)
	@$(CC) $^ $(LDLIBS) -o $(PROGRAM_NAME)

no_ssl: $(PROGRAM_NAME_NO_SSL)

test: $(PROGRAM_NAME)
	@chmod +x tests/run.sh && cd tests && ./run.sh $(PROGRAM_NAME)

check: test

install: $(PROGRAM_NAME) helper_tools/install.sh
	@echo
	@chmod +x helper_tools/install.sh && helper_tools/install.sh

clean:
	@echo RM
	@$(RM) -r $(BUILD_DIR) $(ALL_DEPENDENCIES) $(SRC_DIR)/res/win/app_.rc
	@$(RM) $(PROGRAM_NAME) $(PROGRAM_NAME_NO_SSL)
