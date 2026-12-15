# TASK-001 freestanding probe - "hello" (native ARM execution, no libc).
#
# The source is the untouched original at the repository root, reached through
# the symlink in this directory: there is exactly one copy of the code, so a
# divergence between "the documented probe" and "the probe tests/ builds" is
# impossible.
#
# Expected artefact: 1212 bytes, md5 159f0768d986f322e4272b6b3c3c0dfd
# (recorded in reports/TASK-001_initial_assessment.md, section 3).

CC    := arm-linux-gnueabi-gcc
SRC   := hello.c
OUT   := ../../../build/freestanding/hello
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
	adb push $(OUT) /data/local/tmp/hello
	adb shell chmod 755 /data/local/tmp/hello

clean:
	rm -f $(OUT)
