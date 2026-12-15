# Samsung YP-G70 - LVGL smoke application
#
# Target: ARMv7-A Cortex-A8, Linux 2.6.35.7, Android 2.3.6, no root.
# Host:   Ubuntu 26.04, arm-linux-gnueabi-gcc 15.2.0, static glibc 2.43.
#
# Everything is cross-compiled and statically linked: the device has no
# ld-linux.so, only Android's linker and bionic libc, so a dynamically linked
# glibc binary cannot run there.

# Plain ":=" on purpose: the host environment may export CC=cc, and a
# cross-build that silently falls back to the native compiler is worse than a
# hard-to-type override. Command-line overrides still win: make CC=...
CC        := arm-linux-gnueabi-gcc
STRIP     := arm-linux-gnueabi-strip
ADB       := adb

ARCH      := -march=armv7-a -marm
OPT       := -Os
LINKFLAGS := -static -fno-pie -no-pie -fno-stack-protector

WARN      := -Wall -Wextra -Wno-unused-parameter
INCLUDES  := -Iconfig -Isrc -Ithird_party/lvgl -DLV_CONF_INCLUDE_SIMPLE

BUILD     := build
OBJDIR    := $(BUILD)/obj
APP       := $(BUILD)/lvgl_smoke
FBDUMP    := $(BUILD)/fbdump

REMOTE_DIR   := /data/local/tmp
REMOTE_APP   := $(REMOTE_DIR)/lvgl_smoke
REMOTE_DUMP  := $(REMOTE_DIR)/fbdump
REMOTE_PID   := $(REMOTE_DIR)/lvgl_smoke.pid
RUN_SECONDS  ?= 10

SRCS      := src/main.c src/fbdev_port.c src/evdev_port.c src/evdev_decode.c src/evdev_replay.c
LVGL_SRCS := $(shell find third_party/lvgl/src -name '*.c' 2>/dev/null)
ALL_SRCS  := $(SRCS) $(LVGL_SRCS)
OBJS      := $(patsubst %.c,$(OBJDIR)/%.o,$(ALL_SRCS))

.PHONY: all build test fetch-lvgl tools deploy run run-timed stop verify stats png clean distclean help

all: build

help:
	@echo "make build        - fetch LVGL (if needed) and build the static ARM binary"
	@echo "make fetch-lvgl   - clone LVGL at the pinned commit into third_party/"
	@echo "make tools        - build the framebuffer read-back tool for the host and device"
	@echo "make deploy       - push binary and fbdump to $(REMOTE_DIR)"
	@echo "make run          - run interactively (Ctrl-C = clean SIGINT shutdown)"
	@echo "make run-timed    - run for $(RUN_SECONDS)s then exit (RUN_SECONDS=N to change)"
	@echo "make stop         - ADB emergency stop via the pid file"
	@echo "make test         - host unit test of the evdev press/release decoder"
	@echo "make verify       - build, deploy, run $(RUN_SECONDS)s, read the framebuffer back,"
	@echo "                    print pixel statistics and write build/frame.png"
	@echo "make clean        - remove build artefacts (keeps third_party/)"
	@echo "make distclean    - also remove third_party/lvgl"

third_party/lvgl/lv_version.h:
	./scripts/fetch_lvgl.sh

fetch-lvgl:
	./scripts/fetch_lvgl.sh

# LVGL is downloaded, not vendored, so the source list is only known after the
# fetch. build/ therefore fetches first and then re-enters make for the actual
# targets (the sub-make parses a Makefile whose wildcard now sees the sources).
build:
	@./scripts/fetch_lvgl.sh
	@$(MAKE) --no-print-directory $(APP) $(FBDUMP)
	@echo "built: $(APP) ($$(stat -c%s $(APP)) bytes), $(FBDUMP)"

$(APP): $(OBJS)
	@printf "link: %s\n" "$@"
	@$(CC) $(ARCH) $(OPT) $(LINKFLAGS) -o $@ $(OBJS) -lm
	$(STRIP) --strip-unneeded $@ 2>/dev/null || true
	@echo "app: $$(stat -c%s $@) bytes"

$(OBJDIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(ARCH) $(OPT) $(WARN) $(LINKFLAGS) $(INCLUDES) -c $< -o $@

HOSTCC   := gcc
TEST_BIN := $(BUILD)/test_evdev_decode

$(TEST_BIN): tests/host/test_evdev_decode.c src/evdev_decode.c src/evdev_decode.h
	@mkdir -p $(BUILD)
	@printf "host test build: %s\n" "$@"
	@$(HOSTCC) -std=c99 -Wall -Wextra -O1 -Isrc -o $@ tests/host/test_evdev_decode.c src/evdev_decode.c

test: $(TEST_BIN)
	@$(TEST_BIN)

$(FBDUMP): tools/fbdump.c
	@mkdir -p $(BUILD)
	@printf "build: %s\n" "$@"
	@$(CC) $(ARCH) $(OPT) $(WARN) $(LINKFLAGS) -o $@ $<
	$(STRIP) --strip-unneeded $@ 2>/dev/null || true

# force a rebuild of LVGL objects when the configuration changes
$(OBJDIR)/src/main.o $(OBJDIR)/src/fbdev_port.o $(OBJDIR)/src/evdev_port.o \
$(OBJDIR)/src/evdev_decode.o $(OBJDIR)/src/evdev_replay.o: config/lv_conf.h third_party/lvgl/lv_version.h

deploy: build
	$(ADB) push $(APP) $(REMOTE_APP)
	$(ADB) push $(FBDUMP) $(REMOTE_DUMP)
	$(ADB) shell chmod 755 $(REMOTE_APP) $(REMOTE_DUMP)

run: deploy
	@echo "Running on the device. Ctrl-C stops it (SIGINT -> grab released)."
	$(ADB) shell $(REMOTE_APP)

run-timed: deploy
	$(ADB) shell $(REMOTE_APP) --seconds $(RUN_SECONDS)

# Emergency stop without a working terminal on the device. Two steps because
# the Android 2.3 shell has no $( ) substitution.
#
# The signal must be numeric: Android 2.3's kill does not understand -TERM and
# silently does nothing, which looks exactly like a hung process. -15 does not
# have that problem (measured, see reports/TASK-002_lvgl_smoke_test.md).
stop:
	@pid=$$($(ADB) shell cat $(REMOTE_PID) 2>/dev/null | tr -d '\r\n'); \
	if [ -n "$$pid" ]; then \
	    echo "stopping pid $$pid (SIGTERM = -15)"; \
	    $(ADB) shell kill -15 $$pid || echo "kill failed: stale pid file?"; \
	else \
	    echo "no pid file at $(REMOTE_PID) - process may already be gone"; \
	fi

verify: deploy
	@mkdir -p $(BUILD)
	@echo "== run $(RUN_SECONDS)s on the device =="
	$(ADB) shell $(REMOTE_APP) --seconds $(RUN_SECONDS)
	@echo "== frame statistics =="
	$(ADB) shell $(REMOTE_DUMP) --stats
	@echo "== read back visible frame =="
	$(ADB) shell $(REMOTE_DUMP) > $(BUILD)/frame.raw
	@python3 tools/raw_to_png.py $(BUILD)/frame.raw $(BUILD)/frame.png --width 480 --height 800
	@echo "artefacts: $(BUILD)/frame.raw $(BUILD)/frame.png"

stats: deploy
	$(ADB) shell $(REMOTE_DUMP) --stats

png:
	@python3 tools/raw_to_png.py $(BUILD)/frame.raw $(BUILD)/frame.png --width 480 --height 800

clean:
	rm -rf $(BUILD)

distclean: clean
	rm -rf third_party/lvgl
