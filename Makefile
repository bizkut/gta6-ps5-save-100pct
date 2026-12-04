PS5_PAYLOAD_SDK ?= /opt/ps5-payload-sdk
PS5_CC := $(PS5_PAYLOAD_SDK)/bin/prospero-clang
PS5_INCDIR := $(PS5_PAYLOAD_SDK)/target/include
PS5_LIBDIR := $(PS5_PAYLOAD_SDK)/target/lib
AUTO100_TIME ?= 946684800
CFLAGS := -O2 -Wall -D_BSD_SOURCE -std=gnu11 -Isrc -I$(PS5_INCDIR) -DAUTO100_HEADER_TIME=$(AUTO100_TIME)
LDFLAGS := -L$(PS5_LIBDIR)
LIBS := -lkernel_sys -lkernel -lSceUserService -lSceNet

all: gta6-save-100pct.elf

.DELETE_ON_ERROR:

src/blob.h: tools/mkblob.py assets/final_100pct_SARC.asav assets/keys.json assets/param.sfo assets/keystone assets/icon0.png
	python3 tools/mkblob.py

gta6-save-100pct.elf: src/main.c src/sha256.c src/sha256.h src/blob.h
	$(PS5_CC) $(CFLAGS) $(LDFLAGS) -o $@ src/main.c src/sha256.c $(LIBS)

clean:
	rm -f gta6-save-100pct.elf src/blob.h
