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
         net_dns/net_dns

TARGETS := $(addprefix $(OUTDIR)/,$(notdir $(PROGS)))

.PHONY: all clean $(PROGS)

all: $(TARGETS)
	@echo "probes built in $(OUTDIR)"

define probe_rule
$(OUTDIR)/$(notdir $(1)): $(1).c
	@mkdir -p $(OUTDIR)
	$(CC) $(FLAGS) -o $$@ $$<
endef

$(foreach p,$(PROGS),$(eval $(call probe_rule,$(p))))

clean:
	rm -rf $(OUTDIR)
