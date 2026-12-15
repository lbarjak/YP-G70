# TASK-001 freestanding probe - "mmap_test" (memory-mapped framebuffer, RGB).
#
# Source: unchanged original at the repository root, via symlink.
# Expected artefact: 1372 bytes, md5 6e775986fb7695782f75d069ce874c7b.

CC    := arm-linux-gnueabi-gcc
SRC   := mmap_test.c
OUT   := ../../../build/freestanding/mmap_test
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
	adb push $(OUT) /data/local/tmp/mmap_test
	adb shell chmod 755 /data/local/tmp/mmap_test

clean:
	rm -f $(OUT)
