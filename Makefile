# make                 build/fruitscape.elf (needs FruitBasket running on the console)
# make release         build/install-fruitscape.elf, the installer
# make test            the PC test: the app against FruitScape Host's stand-in window (host/fruitscape_host.py --fake)
# On Windows: build.ps1 runs these in Docker.
APP := fruitscape
# page 0 is the live page: its twelve textures are repainted, and the pad is read there
APP_CFLAGS := -DPHONE_LIVE_PAGE=0 -DPHONE_LIVE_PAD=1 -DPHONE_LIVE_TILES=1 -I.
APP_SRCS := link.c crypto.c draw.c bc7.c jpeg.c
APP_LIBS := -lSceNet -lSceRandom
APP_TEST := test-pc
# FruitBasket's source (its SDK builds the app): a clone next to this folder, or FRUITBASKET=/path/to/FruitBasket
FRUITBASKET ?= ../FruitBasket
ifeq ($(wildcard $(FRUITBASKET)/sdk/app.mk),)
$(error FruitBasket not found at $(FRUITBASKET): git clone --branch v0.3.0 https://github.com/hadobedo/FruitBasket next to this folder, or set FRUITBASKET=)
endif
export FRUITBASKET
include $(FRUITBASKET)/sdk/app.mk
$(B)/$(APP).elf: $(wildcard *.h) vendor/stb/stb_image.h icon.png

# The PC test: app.c and the link against the desktop phone and a real FruitScape Host showing its stand-in window.
# It pairs, checks the picture, moves the pointer, clicks, zooms, types, and saves what the phone would show
# (build/test-N.png).
SAN ?= -fsanitize=address,undefined -fno-omit-frame-pointer
test-pc: layout
	cc -std=gnu11 -g -O1 -Wall -Wno-unused-function $(SAN) -D_GNU_SOURCE -I$(RT) -I$(B) -I$(DESKTOP) $(APP_CFLAGS) \
	   -o $(B)/test_app tests/test_app.c app.c $(APP_SRCS) $(DESKTOP)/phone.c -lm -pthread
	tr -d '\r' < tests/run.sh | sh
.PHONY: test-pc
