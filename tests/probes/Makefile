# TASK-001 capability probes
#
# Small static programs whose purpose is to *measure* the platform rather than
# to show anything on the panel. Their recorded output is quoted in
# reports/TASK-001_initial_assessment.md.
#
# Build: make -C tests/probes        (artefacts land in build/probes/)
# Run:   adb push build/probes/<name> /data/local/tmp/ && adb shell /data/local/tmp/<name>

CC     := arm-linux-gnueabi-gcc
FLAGS  := -march=armv7-a -marm -Os -Wall -static \
          -fno-pie -no-pie -fno-stack-protector
OUTDIR := ../../build/probes

PROGS := glibc_matrix/glibc_matrix \
         fb_map/fb_map \
         proc_scan/proc_scan \
         fb_dump_half/fb_dump_half \
         fb_ioctl/fb_ioctl \
         fb_ioctl/fb_row_read \
         evdev_caps/evdev_caps \
         evdev_caps/btn_touch_caps \
         net_dns/net_dns \
         sleep_state/sleep_probe

TARGETS := $(addprefix $(OUTDIR)/,$(notdir $(PROGS)))

# SSH prerequisites (TASK-023): openpty lives in libutil, so this one links it.
SSH_PRECHECK := $(OUTDIR)/ssh_precheck
$(SSH_PRECHECK): ssh_precheck/ssh_precheck.c
	@mkdir -p $(OUTDIR)
	$(CC) $(FLAGS) -o $@ $< -lutil

MQTT_C_DIR := ../../third_party/mqtt-c

.PHONY: all clean mqtt $(PROGS)

all: $(TARGETS) $(SSH_PRECHECK)
	@echo "probes built in $(OUTDIR)"

define probe_rule
$(OUTDIR)/$(notdir $(1)): $(1).c
	@mkdir -p $(OUTDIR)
	$(CC) $(FLAGS) -o $$@ $$<
endef

$(foreach p,$(PROGS),$(eval $(call probe_rule,$(p))))

# MQTT probe: needs the pinned MQTT-C tree plus its own non-blocking PAL.
# Fetched on demand; nothing is vendored.
mqtt: $(OUTDIR)/mqtt_probe

$(OUTDIR)/mqtt_probe: mqtt_probe/mqtt_probe.c mqtt_probe/mqtt_pal_posix_nb.c
	@../../scripts/fetch_mqtt_c.sh
	@mkdir -p $(OUTDIR)
	$(CC) $(FLAGS) -I$(MQTT_C_DIR)/include -o $@ \
	    mqtt_probe/mqtt_probe.c mqtt_probe/mqtt_pal_posix_nb.c $(MQTT_C_DIR)/src/mqtt.c

clean:
	rm -rf $(OUTDIR)
