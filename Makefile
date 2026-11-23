# ecgmon - ECG monitor for QNX SDP 8.0 / Raspberry Pi 4
#
#   make                      build for the machine you're on:
#                               QNX (Developer Desktop on the Pi) -> Screen backend
#                               Linux                             -> SDL2 if found, + null
#   make CROSS=1              cross-build from a Linux/Windows host with the SDP
#                             (source ~/qnx800/qnxsdp-env.sh first)
#   make SDL=1 / SDL=0        force the SDL2 backend on/off
#   make SCREEN=0             leave out the Screen backend
#   make test                 run the DSP self-test and render test scenes (host)
#   make demo                 10 s headless run on simulated ECG -> demo.ppm
#   make deploy PI=<ip>       scp binary + scripts + config to the Pi
#   make check-qnx            compile QNX-only files against API stubs (dev aid)

TARGET  := ecgmon
SRCS    := src/main.c src/acq.c src/dsp.c src/render.c src/display.c \
           src/display_screen.c src/display_sdl.c \
           src/adc_mcp3008.c src/adc_ads1115.c src/adc_sim.c src/leadoff_bcm2711.c
OBJS    := $(SRCS:src/%.c=build/%.o)

UNAME   := $(shell uname -s)
CFLAGS  ?= -O2 -g
CFLAGS  += -std=gnu11 -Wall -Wextra -Wno-unused-parameter -MMD -MP
LDLIBS  := -lm

ifeq ($(CROSS),1)
  CC      := qcc
  CFLAGS  += -Vgcc_ntoaarch64le -D_QNX_SOURCE
  LDFLAGS += -Vgcc_ntoaarch64le
  QNX     := 1
else ifeq ($(UNAME),QNX)
  CFLAGS  += -D_QNX_SOURCE
  QNX     := 1
else
  CFLAGS  += -D_GNU_SOURCE -pthread
  LDLIBS  += -pthread
endif

ifeq ($(QNX),1)
  SCREEN  ?= 1
  SDL     ?= 0
else
  SCREEN  := 0
  SDL     ?= $(shell pkg-config --exists sdl2 2>/dev/null && echo 1 || echo 0)
endif

ifeq ($(SCREEN),1)
  CFLAGS  += -DHAVE_SCREEN
  LDLIBS  += -lscreen
endif
ifeq ($(SDL),1)
  CFLAGS  += -DHAVE_SDL $(shell pkg-config --cflags sdl2)
  LDLIBS  += $(shell pkg-config --libs sdl2)
endif

PI      ?= raspberrypi
PI_USER ?= qnxuser
PI_DIR  ?= ecgmon

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)
	@echo "built $@ (screen=$(SCREEN) sdl=$(SDL))"

build/%.o: src/%.c | build
	$(CC) $(CFLAGS) -c -o $@ $<

build:
	mkdir -p build

# Fonts are pre-generated and committed; regenerate with `make fonts`
# (the SDF font needs python3 with numpy, scipy and Pillow).
fonts:
	python3 tools/gen_font.py > src/font5x7.h
	python3 tools/gen_sdf_font.py > src/font_sdf.h

test: build/test_dsp build/test_render
	./build/test_dsp
	./build/test_render

build/test_dsp: test/test_dsp.c src/dsp.c src/adc_sim.c | build
	cc -std=gnu11 -O2 -Wall -o $@ $^ -lm

build/test_render: test/test_render.c src/render.c src/dsp.c src/adc_sim.c | build
	cc -std=gnu11 -O2 -Wall -o $@ $^ -lm

demo: $(TARGET)
	./$(TARGET) -a sim -D null -W 1280x720 -t 10 -x demo.ppm

deploy: $(TARGET)
	ssh $(PI_USER)@$(PI) "mkdir -p $(PI_DIR)"
	scp $(TARGET) scripts/setup-ecg-io.sh config/spi-ecg.conf $(PI_USER)@$(PI):$(PI_DIR)/

check-qnx: | build
	cc -std=gnu11 -Wall -Wextra -Wno-unused-parameter -fsyntax-only \
	   -D__QNX__ -D_GNU_SOURCE -DHAVE_SCREEN -Itest/qnx_stubs \
	   src/adc_mcp3008.c src/adc_ads1115.c src/leadoff_bcm2711.c src/display_screen.c src/acq.c
	@echo "QNX-only sources compile against the API stubs"

clean:
	rm -rf build $(TARGET) demo.ppm

-include $(OBJS:.o=.d)

.PHONY: all test demo deploy check-qnx clean fonts
