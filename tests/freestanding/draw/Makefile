# TASK-001 freestanding probe - "draw" (interactive touchscreen drawing).
#
# Source: unchanged original at the repository root, via symlink.
# Expected artefact: 1724 bytes, md5 24c3e8c040e1007ea4c5bad559abca71.
#
# Writing to /dev/graphics/fb0 from this probe paints over whatever the panel
# shows; run it only when a human is present to read the result.

CC    := arm-linux-gnueabi-gcc
SRC   := draw.c
OUT   := ../../../build/freestanding/draw
FLAGS := -march=armv7-a -marm -Os -static -nostdlib \
         -fno-pie -no-pie -fno-stack-protector

.PHONY: all deploy clean

all: $(OUT)

$(OUT): $(SRC)
	@mkdir -p $(dir $(OUT))
	$(CC) $(FLAGS) -o $@ $<
	@echo "built $@ ($$(stat -c%s $@) bytes)"
	@md5sum $@

deploy: $(OUT)
	adb push $(OUT) /data/local/tmp/draw
	adb shell chmod 755 /data/local/tmp/draw

clean:
	rm -f $(OUT)
