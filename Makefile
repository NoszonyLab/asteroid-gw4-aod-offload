CFLAGS ?= -O2 -g
override CFLAGS += -std=gnu11 -Wall -Wextra -Werror -fvisibility=default
SANITIZE ?=
LIB = libaodoffload.so.0

all: aod-offload $(LIB)

aod-offload: src/main.c src/face.c src/offload.c src/*.h
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ src/main.c src/face.c src/offload.c

$(LIB): src/face.c src/offload.c src/*.h
	$(CC) $(CFLAGS) $(LDFLAGS) -shared -fPIC -Wl,-soname,$(LIB) -o $@ src/face.c src/offload.c

check: all
	$(CC) $(CFLAGS) $(SANITIZE) -o tests/unit tests/unit.c src/face.c src/offload.c \
		-Wl,--wrap=ioctl -Wl,--wrap=open -Wl,--wrap=mmap
	tests/unit
	tests/kernel-abi.sh

clean:
	rm -f aod-offload $(LIB) tests/unit

.PHONY: all check clean
