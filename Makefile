# rtprobe - QNX 8.0 real-time behaviour probe
#
# Requires the QNX Software Development Platform 8.0 environment:
#   source ~/qnx800/qnxsdp-env.sh

QCC      ?= qcc
TARGET   ?= gcc_ntox86_64
CFLAGS   ?= -O2 -Wall -Wextra -static
LDFLAGS  ?=
BIN      := build/rtprobe
IFS      := build/rtprobe.ifs

.PHONY: all clean ifs run

all: $(BIN)

build:
	mkdir -p build

$(BIN): src/rtprobe.c | build
	$(QCC) -V$(TARGET) $(CFLAGS) -o $@ $< $(LDFLAGS)

ifs: $(BIN)
	mkifs -v target/rtprobe.build $(IFS)

run: ifs
	./scripts/run-qemu.sh

clean:
	rm -rf build
