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
INCLUDES  := -Iconfig -Isrc -Ithird_party/lvgl -Ithird_party/mqtt-c/include \
             -DLV_CONF_INCLUDE_SIMPLE

BUILD     := build
OBJDIR    := $(BUILD)/obj
APP       := $(BUILD)/lvgl_smoke
FBDUMP    := $(BUILD)/fbdump

REMOTE_DIR   := /data/local/tmp
REMOTE_APP   := $(REMOTE_DIR)/lvgl_smoke
REMOTE_DUMP  := $(REMOTE_DIR)/fbdump
REMOTE_PID   := $(REMOTE_DIR)/lvgl_smoke.pid
RUN_SECONDS  ?= 10

SRCS      := src/main.c src/fbdev_port.c src/evdev_port.c src/evdev_decode.c src/evdev_replay.c \
             src/viewport.c
LVGL_SRCS := $(shell find third_party/lvgl/src -name '*.c' 2>/dev/null)
ALL_SRCS  := $(SRCS) $(LVGL_SRCS)
OBJS      := $(patsubst %.c,$(OBJDIR)/%.o,$(ALL_SRCS))

# ---- relay HMI (TASK-006) -------------------------------------------------
HMI_SRCS   := apps/hmi/main.c apps/hmi/hmi_model.c apps/hmi/hmi_net.c apps/hmi/hmi_pal.c \
              apps/hmi/relay_view.c apps/hmi/relay_button.c apps/hmi/hmi_outputs.c \
              apps/hmi/hmi_config.c apps/hmi/hmi_lifecycle.c apps/hmi/screen_state.c
HMI_APP    := $(BUILD)/mqtt_hmi
HMI_OBJS   := $(patsubst %.c,$(OBJDIR)/%.o,$(HMI_SRCS))
SHARED_OBJS := $(OBJDIR)/src/fbdev_port.o $(OBJDIR)/src/evdev_port.o \
               $(OBJDIR)/src/evdev_decode.o $(OBJDIR)/src/evdev_replay.o \
               $(OBJDIR)/src/viewport.o
LVGL_OBJS  := $(patsubst %.c,$(OBJDIR)/%.o,$(LVGL_SRCS))
MQTT_OBJ   := $(OBJDIR)/third_party/mqtt-c/src/mqtt.o
SIM        := $(BUILD)/mqtt_relay_sim
REMOTE_HMI := $(REMOTE_DIR)/mqtt_hmi

# ---- display stabilization harness (TASK-007) -----------------------------
STAB_SRCS  := apps/display_stab/main.c
STAB_APP   := $(BUILD)/display_stab
STAB_OBJS  := $(patsubst %.c,$(OBJDIR)/%.o,$(STAB_SRCS))
PAGE_OBJ   := $(OBJDIR)/src/fbdev_page.o
REMOTE_STAB := $(REMOTE_DIR)/display_stab

# ---- MQTT control daemon (TASK-024) --------------------------------------
CTLD_SRCS  := apps/hmi_ctld/main.c apps/hmi_ctld/ctld_logic.c \
              apps/hmi_ctld/mqtt_pal_posix_nb.c apps/hmi/hmi_config.c
CTLD_APP   := $(BUILD)/hmi_ctld
CTLD_OBJS  := $(patsubst %.c,$(OBJDIR)/%.o,$(CTLD_SRCS))
MQTT_CLI   := $(BUILD)/mqtt_cli
REMOTE_CTLD      := $(REMOTE_DIR)/hmi_ctld
REMOTE_CTLD_LOG  := $(REMOTE_DIR)/hmi_ctld.log
CTLD_RECORD      := $(REMOTE_DIR)/hmi_ctld.run
CTLD_READY       := $(REMOTE_DIR)/hmi_ctld.ready
CTLD_LOCK        := $(REMOTE_DIR)/hmi_ctld.launch.lock
CTLD_PID         := $(REMOTE_DIR)/hmi_ctld.pid
CTLD_ARGS ?=
# Deferred assignment on purpose: REMOTE_LAUNCH/REMOTE_HMI_CONF are defined further
# down, and " := " here expanded them to nothing (found by `make -n`).
CTLD_START_CMD   = $(REMOTE_LAUNCH) start --bin $(REMOTE_CTLD) --config $(REMOTE_HMI_CONF) --log $(REMOTE_CTLD_LOG) --record $(CTLD_RECORD) --ready $(CTLD_READY) --lock $(CTLD_LOCK) --pidfile $(CTLD_PID) -- $(CTLD_ARGS)
CTLD_STATUS_CMD  = $(REMOTE_LAUNCH) status --record $(CTLD_RECORD) --ready $(CTLD_READY) --lock $(CTLD_LOCK)
CTLD_STOP_CMD    = $(REMOTE_LAUNCH) stop --record $(CTLD_RECORD) --ready $(CTLD_READY) --lock $(CTLD_LOCK)

# ---- standalone launcher (TASK-022) --------------------------------------
LAUNCH_SRCS := apps/hmi_launch/main.c apps/hmi_launch/launch_state.c
LAUNCH_APP  := $(BUILD)/hmi_launch
LAUNCH_OBJS := $(patsubst %.c,$(OBJDIR)/%.o,$(LAUNCH_SRCS))
REMOTE_LAUNCH := $(REMOTE_DIR)/hmi_launch
REMOTE_HMI_CONF := $(REMOTE_DIR)/hmi.conf
REMOTE_HMI_LOG  := $(REMOTE_DIR)/mqtt_hmi.log
HMI_ARGS ?=

.PHONY: all build test fetch-lvgl tools deploy run run-timed stop verify stats png clean distclean help \
        hmi sim deploy-hmi run-hmi stop-hmi stab deploy-stab run-stab stop-stab \
        launcher deploy-launcher start-hmi status-hmi log-hmi deploy-hmi-conf \
        ctld mqtt-cli deploy-ctld start-ctld status-ctld stop-ctld log-ctld fix-perms

all: build

help:
	@echo "make build        - fetch LVGL (if needed) and build the static ARM binary"
	@echo "make fetch-lvgl   - clone LVGL at the pinned commit into third_party/"
	@echo "make tools        - build the framebuffer read-back tool for the host and device"
	@echo "make deploy       - push binary and fbdump to $(REMOTE_DIR)"
	@echo "make run          - run interactively (Ctrl-C = clean SIGINT shutdown)"
	@echo "make run-timed    - run for $(RUN_SECONDS)s then exit (RUN_SECONDS=N to change)"
	@echo "make stop         - ADB emergency stop via the pid file"
	@echo "make test         - host unit tests (evdev decoder + HMI state model)"
	@echo "make hmi          - build the relay HMI (static ARM)"
	@echo "make sim          - build the host-side relay simulator"
	@echo "make deploy-hmi   - push the HMI to $(REMOTE_DIR)"
	@echo "make run-hmi      - run the HMI on the device (Ctrl-C = clean exit)"
	@echo "make stop-hmi     - ADB emergency stop of the HMI"
	@echo "make start-hmi    - start the HMI detached from the shell (TASK-022); HMI_ARGS=\"...\""
	@echo "make status-hmi   - is the detached HMI running? which pid, how long?"
	@echo "make log-hmi      - last LOG_LINES (default 30) lines of the detached log"
	@echo "make deploy-hmi-conf - push the example config only if none exists on the device"
	@echo "make ctld           - build the MQTT control daemon (static ARM, TASK-024)"
	@echo "make mqtt-cli       - build the host MQTT pub/sub tool used for bench tests"
	@echo "make start-ctld     - start the daemon detached; CTLD_ARGS=\"--prefix ypg70\""
	@echo "make status-ctld    - daemon RUNNING/STOPPED/STALE via the launcher record"
	@echo "make stop-ctld      - identity-checked SIGTERM to the daemon"
	@echo "make log-ctld       - last LOG_LINES (default 30) lines of the daemon log"
	@echo "make fix-perms      - chmod 600 the config/log/state files and print the modes"
	@echo "make stab         - build the display stabilization harness (static ARM)"
	@echo "make deploy-stab  - push the harness to $(REMOTE_DIR)"
	@echo "make run-stab     - run the harness (SHADOW=0 for direct mode, HZ=5 for 5 Hz)"
	@echo "make stop-stab    - ADB emergency stop of the harness"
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

$(APP): $(OBJS) $(PAGE_OBJ)
	@printf "link: %s\n" "$@"
	@$(CC) $(ARCH) $(OPT) $(LINKFLAGS) -o $@ $(OBJS) $(PAGE_OBJ) -lm
	$(STRIP) --strip-unneeded $@ 2>/dev/null || true
	@echo "app: $$(stat -c%s $@) bytes"

# Relay HMI: own objects, shared ports, same LVGL objects, pinned MQTT-C.
third_party/mqtt-c/include/mqtt.h:
	./scripts/fetch_mqtt_c.sh

# Depend on the fetched header, not on the .c: in a fresh clone neither exists yet and
# a missing normal prerequisite is a hard error before the fetch rule can run.
$(MQTT_OBJ): third_party/mqtt-c/include/mqtt.h

# LVGL_OBJS is computed with $(shell find ...) at parse time, so in a fresh clone it
# is empty until the fetch has run. `build` already re-enters make for that reason;
# `hmi` and `stab` must do the same or the link fails with every LVGL symbol missing.
hmi:
	@./scripts/fetch_lvgl.sh
	@$(MAKE) --no-print-directory $(HMI_APP)

$(HMI_APP): $(HMI_OBJS) $(SHARED_OBJS) $(PAGE_OBJ) $(LVGL_OBJS) $(MQTT_OBJ)
	@printf "link: %s\n" "$@"
	@$(CC) $(ARCH) $(OPT) $(LINKFLAGS) -o $@ $(HMI_OBJS) $(SHARED_OBJS) $(PAGE_OBJ) \
	    $(LVGL_OBJS) $(MQTT_OBJ) -lpthread -lm
	$(STRIP) --strip-unneeded $@ 2>/dev/null || true
	@echo "hmi: $$(stat -c%s $@) bytes"

# Display stabilization harness: shares the ports and LVGL, no network, no input.
stab:
	@./scripts/fetch_lvgl.sh
	@$(MAKE) --no-print-directory $(STAB_APP)

$(STAB_APP): $(STAB_OBJS) $(SHARED_OBJS) $(LVGL_OBJS) $(PAGE_OBJ)
	@printf "link: %s\n" "$@"
	@$(CC) $(ARCH) $(OPT) $(LINKFLAGS) -o $@ $(STAB_OBJS) $(SHARED_OBJS) $(PAGE_OBJ) \
	    $(LVGL_OBJS) -lm
	$(STRIP) --strip-unneeded $@ 2>/dev/null || true
	@echo "stab: $$(stat -c%s $@) bytes"

$(OBJDIR)/apps/display_stab/%.o: apps/display_stab/%.c
	@mkdir -p $(dir $@)
	$(CC) $(ARCH) $(OPT) $(WARN) $(LINKFLAGS) $(INCLUDES) -c $< -o $@

$(PAGE_OBJ): src/fbdev_page.c src/fbdev_page.h
	@mkdir -p $(dir $@)
	$(CC) $(ARCH) $(OPT) $(WARN) $(LINKFLAGS) $(INCLUDES) -c $< -o $@

deploy-stab: stab
	$(ADB) push $(STAB_APP) $(REMOTE_STAB)
	$(ADB) shell chmod 755 $(REMOTE_STAB)

# SHADOW=0 -> legacy direct mode, HZ=5 -> 5 Hz presenter, SECONDS=N -> runtime.
run-stab: deploy-stab
	@args="--seconds $(SECONDS)"; \
	if [ "$(SHADOW)" = "0" ]; then args="$$args --mode direct"; fi; \
	if [ -n "$(HZ)" ]; then args="$$args --refresh $(HZ)"; fi; \
	echo "running: $(REMOTE_STAB) $$args"; \
	$(ADB) shell $(REMOTE_STAB) $$args

stop-stab:
	@pid=$$($(ADB) shell cat /data/local/tmp/display_stab.pid 2>/dev/null | tr -d '\r\n'); \
	if [ -n "$$pid" ]; then echo "stopping display_stab pid $$pid"; \
	    $(ADB) shell kill -15 $$pid || echo "stale pid file?"; \
	else echo "no display_stab pid file"; fi

$(OBJDIR)/apps/hmi/%.o: apps/hmi/%.c
	@mkdir -p $(dir $@)
	$(CC) $(ARCH) $(OPT) $(WARN) $(LINKFLAGS) $(INCLUDES) -Iapps/hmi \
	    -Ithird_party/mqtt-c/include -c $< -o $@

# Host-side relay simulator (x86): same pinned MQTT-C, non-blocking PAL from
# the MQTT probe, so the host and the device run the same client library.
sim: $(SIM)

$(SIM): tools/mqtt_relay_sim.c tests/probes/mqtt_probe/mqtt_pal_posix_nb.c
	@./scripts/fetch_mqtt_c.sh
	@mkdir -p $(BUILD)
	@printf "build (host): %s\n" "$@"
	@$(HOSTCC) -std=gnu99 -O1 -Wall -Ithird_party/mqtt-c/include -o $@ \
	    tools/mqtt_relay_sim.c tests/probes/mqtt_probe/mqtt_pal_posix_nb.c \
	    third_party/mqtt-c/src/mqtt.c

deploy-hmi: hmi
	@# toolbox rm has no -f, and adb silently skips a push whose size matches the
	@# remote file - so delete first (plain rm), push, then show the remote size.
	-@$(ADB) shell rm $(REMOTE_HMI) 2>/dev/null || true
	$(ADB) push $(HMI_APP) $(REMOTE_HMI)
	$(ADB) shell chmod 755 $(REMOTE_HMI)
	@$(ADB) shell ls -l $(REMOTE_HMI)

run-hmi: deploy-hmi
	$(ADB) shell $(REMOTE_HMI)

# `adb shell` on this image always returns 0, whatever the command did, and the
# device shell has no `test`/`[` builtin. So the launcher's exit code is echoed
# from inside the device shell and parsed here; anything else turns a failed start
# into a green make target, which is worse than no target at all.
LAUNCH_RC = '$(REMOTE_LAUNCH) $(1); echo "hmi_launch_rc=$$?"'

stop-hmi: launcher
	@# The launcher's record identifies the process by pid + birth time + argv[0],
	@# so a stale record can never become a signal for an unrelated pid. If no
	@# launcher record exists (an HMI started the old way), fall back to the pid
	@# file the HMI writes itself.
	@out=$$($(ADB) shell $(call LAUNCH_RC,stop) 2>&1); \
	echo "$$out" | grep -v '^hmi_launch_rc='; \
	rc=$$(echo "$$out" | sed -n 's/^hmi_launch_rc=//p' | tr -d '\r'); \
	if [ "$$rc" = "1" ]; then \
	    pid=$$($(ADB) shell cat /data/local/tmp/mqtt_hmi.pid 2>/dev/null | tr -cd '0-9'); \
	    if [ -n "$$pid" ]; then \
	        echo "legacy instance pid $$pid: sending SIGTERM (numeric -15)"; \
	        $(ADB) shell kill -15 $$pid || echo "kill failed: stale pid file?"; \
	    else \
	        echo "no pid file at /data/local/tmp/mqtt_hmi.pid"; \
	    fi; \
	elif [ "$$rc" != "0" ]; then \
	    echo "stop-hmi: launcher refused (exit $$rc); nothing was signalled"; \
	    exit 1; \
	fi

# ---- standalone HMI: start detached from the ADB shell (TASK-022) ----------
# `make run-hmi` ties the HMI to the session you ran it in; this does not. The
# launcher confirms the startup (ready file), records the owner (pid + start time
# + argv[0]) and refuses a second instance through a kernel flock held by the HMI.
deploy-hmi-conf:
	@if $(ADB) shell ls $(REMOTE_HMI_CONF) 2>/dev/null | grep -q 'hmi\.conf'; then \
	    echo "$(REMOTE_HMI_CONF) exists - not overwriting an owner-edited config"; \
	else \
	    $(ADB) push config/hmi.conf.example $(REMOTE_HMI_CONF); \
	fi

launcher: $(LAUNCH_APP)

$(LAUNCH_APP): $(LAUNCH_OBJS)
	@printf "link: %s\n" "$@"
	@$(CC) $(ARCH) $(OPT) $(LINKFLAGS) -o $@ $(LAUNCH_OBJS)
	$(STRIP) --strip-unneeded $@ 2>/dev/null || true
	@echo "launcher: $$(stat -c%s $@) bytes"

deploy-launcher: launcher
	@# toolbox rm has no -f, and adb skips a push whose size matches the remote file
	-@$(ADB) shell rm $(REMOTE_LAUNCH) 2>/dev/null || true
	$(ADB) push $(LAUNCH_APP) $(REMOTE_LAUNCH)
	$(ADB) shell chmod 755 $(REMOTE_LAUNCH)
	@$(ADB) shell ls -l $(REMOTE_LAUNCH)

start-hmi: deploy-hmi deploy-launcher deploy-hmi-conf
	@out=$$($(ADB) shell $(call LAUNCH_RC,start -- $(HMI_ARGS)) 2>&1); \
	echo "$$out" | grep -v '^hmi_launch_rc='; \
	rc=$$(echo "$$out" | sed -n 's/^hmi_launch_rc=//p' | tr -d '\r'); \
	if [ "$$rc" != "0" ]; then echo "start-hmi: launcher exit $$rc"; exit 1; fi

status-hmi: deploy-launcher
	@out=$$($(ADB) shell $(call LAUNCH_RC,status) 2>&1); \
	echo "$$out" | grep -v '^hmi_launch_rc='; \
	rc=$$(echo "$$out" | sed -n 's/^hmi_launch_rc=//p' | tr -d '\r'); \
	if [ "$$rc" != "0" ]; then echo "status-hmi: launcher exit $$rc (1=stopped, 3=stale/unverified)"; fi

log-hmi:
	@$(ADB) shell cat $(REMOTE_HMI_LOG) 2>/dev/null | tail -n $${LOG_LINES:-30}

# ---- MQTT control daemon (TASK-024) ---------------------------------------
# The daemon is started through the same launcher as the HMI, so it inherits the
# detachment, the duplicate lock, the record and the ready file. Its own args are
# appended after "--"; its MQTT topics come from --prefix (default "ypg70").
ctld:
	@./scripts/fetch_mqtt_c.sh
	@$(MAKE) --no-print-directory $(CTLD_APP)

$(OBJDIR)/apps/hmi_ctld/%.o: apps/hmi_ctld/%.c
	@mkdir -p $(dir $@)
	$(CC) $(ARCH) $(OPT) $(WARN) $(LINKFLAGS) $(INCLUDES) -Iapps/hmi \
	    -Ithird_party/mqtt-c/include -c $< -o $@

$(CTLD_APP): $(CTLD_OBJS) $(MQTT_OBJ)
	@printf "link: %s\n" "$@"
	@$(CC) $(ARCH) $(OPT) $(LINKFLAGS) -o $@ $(CTLD_OBJS) $(MQTT_OBJ)
	$(STRIP) --strip-unneeded $@ 2>/dev/null || true
	@echo "ctld: $$(stat -c%s $@) bytes"

mqtt-cli: $(MQTT_CLI)

$(MQTT_CLI): tools/mqtt_cli.c tests/probes/mqtt_probe/mqtt_pal_posix_nb.c
	@./scripts/fetch_mqtt_c.sh
	@mkdir -p $(BUILD)
	@printf "build (host): %s\n" "$@"
	@$(HOSTCC) -std=gnu99 -O1 -Wall -Ithird_party/mqtt-c/include -o $@ \
	    tools/mqtt_cli.c tests/probes/mqtt_probe/mqtt_pal_posix_nb.c \
	    third_party/mqtt-c/src/mqtt.c

deploy-ctld: ctld deploy-launcher
	-@$(ADB) shell rm $(REMOTE_CTLD) 2>/dev/null || true
	$(ADB) push $(CTLD_APP) $(REMOTE_CTLD)
	$(ADB) shell chmod 755 $(REMOTE_CTLD)
	@$(ADB) shell ls -l $(REMOTE_CTLD)

start-ctld: deploy-ctld deploy-hmi-conf
	@out=$$($(ADB) shell '$(CTLD_START_CMD); echo "hmi_launch_rc=$$?"' 2>&1); \
	echo "$$out" | grep -v '^hmi_launch_rc='; \
	rc=$$(echo "$$out" | sed -n 's/^hmi_launch_rc=//p' | tr -d '\r'); \
	if [ "$$rc" != "0" ]; then echo "start-ctld: launcher exit $$rc"; exit 1; fi

status-ctld: deploy-launcher
	@out=$$($(ADB) shell '$(CTLD_STATUS_CMD); echo "hmi_launch_rc=$$?"' 2>&1); \
	echo "$$out" | grep -v '^hmi_launch_rc='; \
	rc=$$(echo "$$out" | sed -n 's/^hmi_launch_rc=//p' | tr -d '\r'); \
	if [ "$$rc" != "0" ]; then echo "status-ctld: launcher exit $$rc (1=stopped, 3=stale)"; fi

stop-ctld: deploy-launcher
	@out=$$($(ADB) shell '$(CTLD_STOP_CMD); echo "hmi_launch_rc=$$?"' 2>&1); \
	echo "$$out" | grep -v '^hmi_launch_rc='; \
	rc=$$(echo "$$out" | sed -n 's/^hmi_launch_rc=//p' | tr -d '\r'); \
	if [ "$$rc" != "0" ]; then echo "stop-ctld: launcher exit $$rc"; exit 1; fi

log-ctld:
	@$(ADB) shell cat $(REMOTE_CTLD_LOG) 2>/dev/null | tail -n $${LOG_LINES:-30}

# TASK-024: files this project deploys are the shell's, not the world's. The
# launcher/daemon set umask 077 for everything they create; this fixes what an
# earlier deployment left behind and proves the result.
fix-perms:
	@$(ADB) shell chmod 600 $(REMOTE_HMI_CONF)
	@$(ADB) shell chmod 600 $(REMOTE_DIR)/mqtt_hmi.log $(REMOTE_DIR)/mqtt_hmi.log.1 2>/dev/null; true
	@$(ADB) shell chmod 600 $(REMOTE_DIR)/mqtt_hmi.pid $(REMOTE_DIR)/mqtt_hmi.ready $(REMOTE_DIR)/mqtt_hmi.run $(REMOTE_DIR)/mqtt_hmi.lock 2>/dev/null; true
	@$(ADB) shell chmod 600 $(REMOTE_CTLD_LOG) $(CTLD_PID) $(CTLD_READY) $(CTLD_RECORD) $(CTLD_LOCK) 2>/dev/null; true
	@$(ADB) shell ls -l $(REMOTE_HMI_CONF) $(REMOTE_DIR)/mqtt_hmi.log $(REMOTE_CTLD_LOG) 2>/dev/null; true

$(OBJDIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(ARCH) $(OPT) $(WARN) $(LINKFLAGS) $(INCLUDES) -c $< -o $@

HOSTCC   := gcc
TEST_BIN := $(BUILD)/test_evdev_decode
HMI_TEST := $(BUILD)/test_hmi_model
PAGE_TEST := $(BUILD)/test_fbdev_page
VP_TEST   := $(BUILD)/test_viewport
RELAY_TEST := $(BUILD)/test_relay_view
OUT_TEST   := $(BUILD)/test_outputs
CFG_TEST   := $(BUILD)/test_config
LC_TEST    := $(BUILD)/test_lifecycle
NETQ_TEST  := $(BUILD)/test_netqueue
LST_TEST   := $(BUILD)/test_launch_state
CTLD_TEST  := $(BUILD)/test_ctld
PREVIEW   := $(BUILD)/relay_button_preview
HOSTLVGL_OBJS := $(patsubst third_party/lvgl/src/%.c,$(BUILD)/hostlvgl/%.o,$(LVGL_SRCS))

$(TEST_BIN): tests/host/test_evdev_decode.c src/evdev_decode.c src/evdev_decode.h
	@mkdir -p $(BUILD)
	@printf "host test build: %s\n" "$@"
	@$(HOSTCC) -std=c99 -Wall -Wextra -O1 -Isrc -o $@ tests/host/test_evdev_decode.c src/evdev_decode.c

test: $(TEST_BIN) $(HMI_TEST) $(PAGE_TEST) $(VP_TEST) $(RELAY_TEST) $(OUT_TEST) $(CFG_TEST) $(LC_TEST) $(NETQ_TEST) $(LST_TEST) $(CTLD_TEST)
	@$(TEST_BIN)
	@echo
	@$(HMI_TEST)
	@echo
	@$(PAGE_TEST)
	@echo
	@$(VP_TEST)
	@echo
	@$(RELAY_TEST)
	@echo
	@$(OUT_TEST)
	@echo
	@$(CFG_TEST)
	@echo
	@$(LC_TEST)
	@echo
	@$(NETQ_TEST)
	@echo
	@$(LST_TEST)
	@echo
	@$(CTLD_TEST)

# Host-only visual preview of the relay button (no device, no HMI run).
# Builds LVGL for the host once into build/hostlvgl, then renders one 480x762
# frame per state. Frames are BGRA; tools/raw_to_png.py turns them into PNGs.
.PHONY: preview
preview: $(PREVIEW)
	@mkdir -p $(BUILD)
	@for st in off on wait unknown timeout; do $(PREVIEW) $(BUILD) $$st; done
	@printf "preview: frames in $(BUILD)/preview_*.raw (convert with tools/raw_to_png.py --height 762)\n"

$(PREVIEW): tools/relay_button_preview.c apps/hmi/relay_view.c apps/hmi/relay_view.h \
             apps/hmi/relay_button.c apps/hmi/relay_button.h \
             apps/hmi/hmi_outputs.c apps/hmi/hmi_outputs.h \
             apps/hmi/hmi_config.c apps/hmi/hmi_config.h $(HOSTLVGL_OBJS)
	@printf "host preview build: %s\n" "$@"
	@$(HOSTCC) -std=gnu99 -O1 -w -Ithird_party/lvgl -Iconfig -Ithird_party/lvgl/src -Iapps/hmi \
	    -DLV_CONF_INCLUDE_SIMPLE -o $@ tools/relay_button_preview.c apps/hmi/relay_view.c \
	    apps/hmi/relay_button.c apps/hmi/hmi_outputs.c apps/hmi/hmi_model.c \
	    apps/hmi/hmi_config.c $(HOSTLVGL_OBJS) -lm

$(BUILD)/hostlvgl/%.o: third_party/lvgl/src/%.c
	@mkdir -p $(dir $@)
	@$(HOSTCC) -std=gnu99 -O1 -w -Ithird_party/lvgl -Iconfig -Ithird_party/lvgl/src \
	    -DLV_CONF_INCLUDE_SIMPLE -c $< -o $@

# Command queue: pending accessor and the cancellation window the lifecycle relies on
# (TASK-021).
$(NETQ_TEST): tests/host/test_netqueue.c apps/hmi/hmi_net.c apps/hmi/hmi_net.h \
              apps/hmi/hmi_config.c apps/hmi/hmi_config.h \
              third_party/mqtt-c/include/mqtt.h \
              tests/probes/mqtt_probe/mqtt_pal_posix_nb.c
	@mkdir -p $(BUILD)
	@printf "host test build: %s\n" "$@"
	@$(HOSTCC) -std=gnu99 -O1 -Wall -Wextra -Iapps/hmi -Ithird_party/mqtt-c/include \
	    -o $@ tests/host/test_netqueue.c apps/hmi/hmi_net.c apps/hmi/hmi_config.c \
	    third_party/mqtt-c/src/mqtt.c tests/probes/mqtt_probe/mqtt_pal_posix_nb.c -lpthread

# Control daemon: command allow-list, retained-command refusal, topic layout,
# state formatting (TASK-024).
$(CTLD_TEST): tests/host/test_ctld.c apps/hmi_ctld/ctld_logic.c apps/hmi_ctld/ctld_logic.h
	@mkdir -p $(BUILD)
	@printf "host test build: %s\n" "$@"
	@$(HOSTCC) -std=c99 -Wall -Wextra -O1 -Iapps/hmi_ctld -o $@ \
	    tests/host/test_ctld.c apps/hmi_ctld/ctld_logic.c

# Launcher ownership/liveness: the pid-identity decision before any signal
# (TASK-022).
$(LST_TEST): tests/host/test_launch_state.c apps/hmi_launch/launch_state.c apps/hmi_launch/launch_state.h
	@mkdir -p $(BUILD)
	@printf "host test build: %s\n" "$@"
	@$(HOSTCC) -std=c99 -Wall -Wextra -O1 -Iapps/hmi_launch -o $@ \
	    tests/host/test_launch_state.c apps/hmi_launch/launch_state.c

# Sleep/lock lifecycle: the state machine that gates drawing, grab and commands
# (TASK-018).
$(LC_TEST): tests/host/test_lifecycle.c apps/hmi/hmi_lifecycle.c apps/hmi/hmi_lifecycle.h
	@mkdir -p $(BUILD)
	@printf "host test build: %s\n" "$@"
	@$(HOSTCC) -std=c99 -Wall -Wextra -O1 -Iapps/hmi -o $@ tests/host/test_lifecycle.c \
	    apps/hmi/hmi_lifecycle.c

# Runtime configuration: fail-closed parsing and exact routing (TASK-017).
$(CFG_TEST): tests/host/test_config.c apps/hmi/hmi_config.c apps/hmi/hmi_config.h
	@mkdir -p $(BUILD)
	@printf "host test build: %s\n" "$@"
	@$(HOSTCC) -std=c99 -Wall -Wextra -O1 -Iapps/hmi -o $@ tests/host/test_config.c apps/hmi/hmi_config.c

# Sixteen-output isolation: per-output models, wired-only routing (TASK-016).
$(OUT_TEST): tests/host/test_outputs.c apps/hmi/hmi_outputs.c apps/hmi/hmi_outputs.h \
             apps/hmi/hmi_model.c apps/hmi/hmi_model.h \
             apps/hmi/hmi_config.c apps/hmi/hmi_config.h
	@mkdir -p $(BUILD)
	@printf "host test build: %s\n" "$@"
	@$(HOSTCC) -std=c99 -Wall -Wextra -O1 -Iapps/hmi -o $@ tests/host/test_outputs.c \
	    apps/hmi/hmi_outputs.c apps/hmi/hmi_model.c apps/hmi/hmi_config.c

# Relay button view model: state->view mapping and command gating (TASK-015).
$(RELAY_TEST): tests/host/test_relay_view.c apps/hmi/relay_view.c apps/hmi/relay_view.h
	@mkdir -p $(BUILD)
	@printf "host test build: %s\n" "$@"
	@$(HOSTCC) -std=c99 -Wall -Wextra -O1 -Iapps/hmi -o $@ tests/host/test_relay_view.c apps/hmi/relay_view.c

# Viewport: clipping, coordinate mapping and boundary release (TASK-014).
$(VP_TEST): tests/host/test_viewport.c src/viewport.c src/viewport.h
	@mkdir -p $(BUILD)
	@printf "host test build: %s\n" "$@"
	@$(HOSTCC) -std=c99 -Wall -Wextra -O1 -Isrc -o $@ tests/host/test_viewport.c src/viewport.c

# Framebuffer page arithmetic: pure functions, real device geometry.
$(PAGE_TEST): tests/host/test_fbdev_page.c src/fbdev_page.c src/fbdev_page.h
	@mkdir -p $(BUILD)
	@printf "host test build: %s\n" "$@"
	@$(HOSTCC) -std=c99 -Wall -Wextra -O1 -Isrc -o $@ tests/host/test_fbdev_page.c src/fbdev_page.c

# HMI state model: pure logic, no LVGL, no sockets.
$(HMI_TEST): tests/host/test_hmi_model.c apps/hmi/hmi_model.c apps/hmi/hmi_model.h
	@mkdir -p $(BUILD)
	@printf "host test build: %s\n" "$@"
	@$(HOSTCC) -std=c99 -Wall -Wextra -O1 -Iapps/hmi -o $@ tests/host/test_hmi_model.c apps/hmi/hmi_model.c

$(FBDUMP): tools/fbdump.c
	@mkdir -p $(BUILD)
	@printf "build: %s\n" "$@"
	@$(CC) $(ARCH) $(OPT) $(WARN) $(LINKFLAGS) -o $@ $<
	$(STRIP) --strip-unneeded $@ 2>/dev/null || true

# force a rebuild of LVGL objects when the configuration changes
$(OBJDIR)/src/main.o $(OBJDIR)/src/fbdev_port.o $(OBJDIR)/src/evdev_port.o \
$(OBJDIR)/src/evdev_decode.o $(OBJDIR)/src/evdev_replay.o $(OBJDIR)/src/viewport.o: \
    config/lv_conf.h third_party/lvgl/lv_version.h

$(HMI_OBJS): config/lv_conf.h third_party/lvgl/lv_version.h \
             third_party/mqtt-c/include/mqtt.h apps/hmi/hmi_model.h apps/hmi/hmi_net.h
$(LAUNCH_OBJS): apps/hmi_launch/launch_state.h
$(STAB_OBJS): config/lv_conf.h third_party/lvgl/lv_version.h src/fbdev_port.h src/fbdev_page.h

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
