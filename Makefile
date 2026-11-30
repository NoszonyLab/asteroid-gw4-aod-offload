CFLAGS ?= -O2 -g
override CFLAGS += -std=gnu11 -Wall -Wextra -Werror -fvisibility=default
SANITIZE ?=
FUZZ_SECONDS ?= 60
LIB = libaodoffload.so.0
SRC = src/face.c src/picture.c src/check.c src/offload.c
WRAP = -Wl,--wrap=ioctl -Wl,--wrap=open -Wl,--wrap=mmap -Wl,--wrap=lpd_check

all: aod-offload $(LIB)

aod-offload: src/main.c $(SRC) src/*.h
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ src/main.c $(SRC)

$(LIB): $(SRC) src/*.h
	$(CC) $(CFLAGS) $(LDFLAGS) -shared -fPIC -Wl,-soname,$(LIB) -o $@ $(SRC)

check: all
	$(CC) $(CFLAGS) $(SANITIZE) -o tests/unit tests/unit.c $(SRC) $(WRAP)
	tests/unit
	$(CC) $(CFLAGS) $(SANITIZE) -DSELF -o tests/fuzz-self tests/fuzz.c $(SRC) $(WRAP)
	tests/fuzz-self 500
	tests/kernel-abi.sh

mutants:
	tests/mutate.py

# needs clang
fuzz:
	clang $(CFLAGS) -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all -o tests/fuzz tests/fuzz.c $(SRC) $(WRAP)
	mkdir -p out/corpus
	AOD_OFFLOAD_STATE=$$(mktemp -d out/state-XXXXXX) tests/fuzz -max_len=256 -max_total_time=$(FUZZ_SECONDS) out/corpus

clean:
	rm -f aod-offload $(LIB) tests/unit tests/fuzz tests/fuzz-self

.PHONY: all check mutants fuzz clean
