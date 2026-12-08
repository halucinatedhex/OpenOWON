# One entry point. `make` on its own lists the targets.
.DEFAULT_GOAL := help

# OWON's stock images are committed in firmware/ (firmware/README.md).
STOCK_IMAGE  = firmware/XDM1041_OS_V2.1.2_20210525.bin
STOCK_SHA256 = 16e2706a0f3160d5efd742969f1defe2131c2886c779f17a996111568da67224
FONTS_H      = lib/ui/stock_fonts.h

help:                ## show this list
	@grep -hE '^[a-z-]+:.*##' $(MAKEFILE_LIST) | sed 's/:.*##/\t/' | expand -t22

setup: $(FONTS_H)     ## once after cloning: check the stock image, generate what derives from it
	@echo "setup done: $(FONTS_H) generated from $(STOCK_IMAGE)"

$(FONTS_H): $(STOCK_IMAGE)
	@echo "$(STOCK_SHA256)  $(STOCK_IMAGE)" | shasum -a 256 -c --quiet - \
	 || { echo "$(STOCK_IMAGE) is not the expected v2.1.2 image (firmware/README.md)"; exit 1; }
	@python3 scripts/extract-fonts.py $(STOCK_IMAGE) --emit $@ >/dev/null
	@echo "generated $@"

$(STOCK_IMAGE):
	@echo "Missing $@ - download it as described in firmware/README.md, then run make setup"; exit 1

ui: $(FONTS_H)                  ## render every screen x theme to build/*.bmp, then open them
	@$(MAKE) -s -C tools
	@cd build && for f in ui-*.bmp; do sips -s format png "$$f" --out "$${f%.bmp}.png" >/dev/null 2>&1; done
	@echo "PNGs in build/ - open with: open build/ui-*.png"

sim: $(FONTS_H)                 ## run the whole meter on the host: scenarios/*.sim, screenshots in build/
	@$(MAKE) -s -C tools sim
	@fail=0; for f in scenarios/*.sim; do echo "$$f"; ./build/meter-sim $$f || fail=1; done; \
	 (cd build && for f in sim-*.bmp; do sips -s format png "$$f" --out "$${f%.bmp}.png" >/dev/null 2>&1; done); \
	 exit $$fail

# The README's screenshots, from the simulator run (sim-NN -> docs/screens).
SCREENS = 01-dcv:measure 12-graph:graph 15-record:record 11-stats:stats 14-utility:utility 16-dual:dual \
          30-bargraph-dcv:bargraph 33-autohold:autohold 34-beep-settings:beeper \
          35-browse-recording:log-browse 10-thermocouple:thermocouple \
          reel-04-diode-led:diode reel-13-theme-dark:theme-dark reel-14-theme-amber:theme-amber \
          reel-15-theme-paper:theme-paper reel-15s-theme-synthwave:theme-synthwave reel-16-theme-stock:theme-stock \
          reel-17-mini-trend:mini-trend 39-power:power 40-saved:saved
# histogram, mini-hist, the hero-* shots and the GIFs come from scripts/readme-media.py.
screens: sim                    ## refresh docs/screens/ (the README's pictures and GIFs) from the simulator
	@for s in $(SCREENS); do cp "build/sim-$${s%%:*}.png" "docs/screens/$${s##*:}.png"; done
	@echo "docs/screens/ refreshed: $(foreach s,$(SCREENS),$(lastword $(subst :, ,$(s))))"
	@python3 scripts/readme-media.py

storyboard: sim                 ## the highlight reel's storyboard and 9:16 frame guide (docs/video/)
	@python3 scripts/storyboard.py

reel: sim                       ## render the highlight reel from docs/video/edit.toml and footage/ (stand-ins where unfilmed; needs ffmpeg)
	@python3 scripts/reel.py

test: $(FONTS_H)                ## host unit tests, no hardware
	pio test -e native

# The layers that will run on the meter, compiled for the Cortex-M4 with
# warnings as errors. Catches host-only code creeping into portable layers.
ARM_CC  = $(HOME)/.platformio/packages/toolchain-gccarmnoneeabi/bin/arm-none-eabi-gcc
PORTABLE = lib/app/app.c lib/app/acquire.c lib/app/sound.c lib/app/ucal.c lib/app/readout.c lib/app/settings.c lib/app/menu.c lib/datalog/datalog.c lib/savelist/savelist.c \
           lib/app/app_scpi.c lib/app/clock.c lib/app/power.c lib/app/link.c lib/app/setreg.c lib/app/wifipage.c lib/scpi/scpi.c \
           lib/store/store.c lib/measure/meas.c \
           lib/measure/meas_temp.c lib/ui/ui.c lib/afe/hy3131.c lib/display/lcd.c \
           lib/console/flashdump.c lib/console/txq.c lib/keypad/keypad.c
portable: $(FONTS_H)            ## compile the on-meter layers for Cortex-M4, -Werror
	@test -x $(ARM_CC) || { echo "fetching the ARM toolchain (first run on this machine)"; pio pkg install -e xdm1241 >/dev/null; }
	@mkdir -p build/portable
	@for f in $(PORTABLE); do \
	  $(ARM_CC) -mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16 -Os -std=c11 \
	    -Wall -Wextra -Werror -Ilib/app -Ilib/store -Ilib/datalog -Ilib/savelist -Ilib/scpi -Ilib/measure -Ilib/ui -Ilib/afe -Ilib/display -Ilib/console -Ilib/keypad \
	    -c $$f -o build/portable/$$(basename $$f .c).o || exit 1; done
	@echo "portable layers build clean for Cortex-M4"

fw-all: $(FONTS_H)              ## build the target images (pin-free, serial console, panel test, UI with simulated AFE, dumper, bench)
	pio run -e xdm1241 -e xdm1241-serial -e xdm1241-panel -e xdm1241-ui -e xdm1241-dumper -e xdm1241-bench

test-scripts:        ## tests for the analysis and bench scripts
	@for t in scripts/test_*.py; do python3 $$t || exit 1; done

check: test fw-all test-scripts sim portable link-web-test  ## everything that runs without hardware

fw: $(FONTS_H)                  ## build the target firmware
	pio run

triage:              ## analyse the stock firmware image
	python3 scripts/fw-triage.py firmware/XDM1041_OS_V2.1.2_20210525.bin

probe:               ## identify probe + target, show backup status
	./scripts/probe-info.sh

clean:               ## remove build artefacts
	rm -rf build .pio

.PHONY: link-release help ui sim screens storyboard reel test test-scripts portable fw-all check fw triage probe clean

# ---- OpenOWON Link: the ESP32-C3 front end (docs/link.md) -------------------
link-bundle:                    ## gzip the page into esp32/data/web.bin
	python3 scripts/web-bundle.py esp32/web esp32/data/web.bin

link-fw: link-bundle            ## build the ESP32-C3 firmware (first run downloads ESP-IDF, ~6 GB)
	cd esp32 && pio run -e c3

link-release:                   ## Link release images: build/link/OpenOWON-Link-<ver>-c3-{full,update}.bin + .sha256
	@scripts/link-release.sh

link-web-test:                  ## the page's pure JS (stats, scales, frames) under JavaScriptCore
	@sh scripts/test-web.sh

link-bridge:                    ## try the page on this Mac against the meter: make link-bridge PORT=/dev/cu.usbserial-XXXX
	python3 scripts/link-bridge.py $(if $(PORT),--port $(PORT),--sim)
