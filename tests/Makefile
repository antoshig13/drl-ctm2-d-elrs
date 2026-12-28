# Runs the hardware-independent code on this computer.
#
#   make                        everything that needs nothing else
#   make ELRS=<path>            also compares with the original ExpressLRS code,
#                               <path> is a clone of github.com/ExpressLRS/ExpressLRS
CC      ?= gcc
CXX     ?= g++
BUILD   := build
ROOT    := ..
CFLAGS  := -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all \
           -DHOST_TEST -I$(ROOT) -I$(ROOT)/source -I.
LIBS    := -fsanitize=address,undefined

PROTOCOL_SOURCES := $(wildcard $(ROOT)/source/elrs/*.c)
LINK_SOURCES     := $(PROTOCOL_SOURCES) $(wildcard $(ROOT)/source/link/*.c)

STANDALONE := $(BUILD)/test_crsf $(BUILD)/test_storage $(BUILD)/test_ec $(BUILD)/test_vtx
COMPARISON := $(BUILD)/test_protocol $(BUILD)/test_link

ifdef ELRS
TESTS := $(STANDALONE) $(COMPARISON)
ELRS_LIB := $(ELRS)/src/lib
UPSTREAM_FLAGS := -std=c++11 -O1 -w -DUNIT_TEST=1 -DTARGET_NATIVE -DRADIO_SX127X -DPROGMEM="" \
                  -I$(ELRS)/src/include $(addprefix -I,$(wildcard $(ELRS_LIB)/*/)) -Iupstream
UPSTREAM_SOURCES := $(ELRS_LIB)/OTA/OTA.cpp $(ELRS_LIB)/FHSS/FHSS.cpp $(ELRS_LIB)/FHSS/random.cpp \
                    $(ELRS_LIB)/CRC/crc.cpp $(ELRS_LIB)/StubbornSender/stubborn_sender.cpp \
                    $(ELRS_LIB)/StubbornReceiver/stubborn_receiver.cpp upstream/elrs_upstream.cpp
UPSTREAM_OBJECTS := $(addprefix $(BUILD)/upstream/,$(notdir $(UPSTREAM_SOURCES:.cpp=.o)))
vpath %.cpp $(sort $(dir $(UPSTREAM_SOURCES)))
else
TESTS := $(STANDALONE)
endif

run: $(TESTS)
	@for test in $(TESTS); do echo "== $$test"; ASAN_OPTIONS=detect_leaks=0 $$test || exit 1; done
ifndef ELRS
	@echo "Skipped the comparison with ExpressLRS. Run: make test ELRS=<path to an ExpressLRS clone>"
endif

$(BUILD)/upstream/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(UPSTREAM_FLAGS) -c $< -o $@

$(BUILD)/test_protocol: test_protocol.c $(PROTOCOL_SOURCES) $(UPSTREAM_OBJECTS)
	$(CC) $(CFLAGS) $^ -o $@ $(LIBS) -lstdc++

$(BUILD)/test_link: test_link.c $(wildcard simulation/*.c) $(LINK_SOURCES) $(UPSTREAM_OBJECTS)
	$(CC) $(CFLAGS) $^ -o $@ $(LIBS) -lstdc++ -lm

$(BUILD)/test_crsf: test_crsf.c $(wildcard $(ROOT)/source/crsf/*.c $(ROOT)/source/fc/*.c) $(PROTOCOL_SOURCES)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $^ -o $@ $(LIBS)

$(BUILD)/test_storage: test_storage.c fakes/fake_flash.c $(wildcard $(ROOT)/source/storage/*.c) $(ROOT)/source/update/firmware_update.c \
                       $(ROOT)/source/crsf/crsf_frame.c $(PROTOCOL_SOURCES)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $^ -o $@ $(LIBS)

CRSF_FRAME_SOURCES := $(ROOT)/source/crsf/crsf_frame.c $(ROOT)/source/elrs/crc.c
EC_SOURCES  := $(wildcard $(ROOT)/source/ec/*.c)
VTX_SOURCES := $(wildcard $(ROOT)/source/vtx/*.c) $(CRSF_FRAME_SOURCES)
VTX_FAKES   := fakes/fake_uart_port.c fakes/fake_vtx.c

$(BUILD)/test_ec: test_ec.c fakes/fake_uart_port.c $(EC_SOURCES) $(CRSF_FRAME_SOURCES)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $^ -o $@ $(LIBS)

$(BUILD)/test_vtx: test_vtx.c $(VTX_FAKES) $(VTX_SOURCES) $(EC_SOURCES) $(ROOT)/source/console_commands.c
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $^ -o $@ $(LIBS)

clean:
	rm -rf $(BUILD)

.PHONY: run clean

# The complete firmware on an emulated chip: needs ELRS=<path>, `pip install unicorn pyocd`
# and a firmware built with `make` in the project folder.
FIRMWARE := $(ROOT)/build/elrs-rx-mk22

$(BUILD)/libelrs_upstream.so: $(UPSTREAM_SOURCES)
	@mkdir -p $(BUILD)
	$(CXX) $(UPSTREAM_FLAGS) -shared -fPIC $^ -o $@

# With the router of the transmitter, needs `pip install lupa` too.
TRANSMITTER_SOURCES := $(UPSTREAM_SOURCES) upstream/elrs_transmitter.cpp $(ELRS_LIB)/tx-crsf/TXOTAConnector.cpp \
                       $(ELRS_LIB)/CrsfProtocol/CRSFRouter.cpp $(ELRS_LIB)/CrsfProtocol/CRSFConnector.cpp

$(BUILD)/libelrs_transmitter.so: $(TRANSMITTER_SOURCES)
	@mkdir -p $(BUILD)
	$(CXX) $(UPSTREAM_FLAGS) -DTARGET_TX -shared -fPIC $^ -o $@

emulator: $(BUILD)/libelrs_upstream.so $(BUILD)/libelrs_transmitter.so
	python3 emulator/test_boot.py $(FIRMWARE).bin
	python3 emulator/test_diagnostics.py $(FIRMWARE).bin $(BUILD)/libelrs_upstream.so
	python3 emulator/test_firmware.py $(FIRMWARE).bin $(FIRMWARE)_ota.bin $(BUILD)/libelrs_upstream.so fly
	python3 emulator/test_firmware.py $(FIRMWARE).bin $(FIRMWARE)_ota.bin $(BUILD)/libelrs_upstream.so hybrid
	python3 emulator/test_firmware.py $(FIRMWARE).bin $(FIRMWARE)_ota.bin $(BUILD)/libelrs_upstream.so poll
	python3 emulator/test_firmware.py $(FIRMWARE).bin $(FIRMWARE)_ota.bin $(BUILD)/libelrs_upstream.so reference
	python3 emulator/test_firmware.py $(FIRMWARE).bin $(FIRMWARE)_ota.bin $(BUILD)/libelrs_upstream.so update
	python3 emulator/test_script_over_radio.py $(FIRMWARE).bin $(BUILD)/libelrs_transmitter.so

.PHONY: emulator

# The programs that send updates, against the update code: needs `pip install lupa`.
$(BUILD)/libfirmware_update.so: fakes/fake_flash.c $(ROOT)/source/update/firmware_update.c \
                                $(ROOT)/source/crsf/crsf_frame.c $(ROOT)/source/elrs/crc.c
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -O1 -Wall -Wextra -I$(ROOT) -I$(ROOT)/source -I. -shared -fPIC $^ -o $@

uploaders: $(BUILD)/libfirmware_update.so
	python3 test_uploaders.py $(BUILD)/libfirmware_update.so

.PHONY: uploaders

# The VTX script of the radio against the VTX code: needs `pip install lupa pillow`.
$(BUILD)/libvtx.so: $(VTX_FAKES) $(VTX_SOURCES) $(EC_SOURCES)
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -O1 -Wall -Wextra -I$(ROOT) -I$(ROOT)/source -I. -shared -fPIC $^ -o $@

race-deck: $(BUILD)/libvtx.so
	python3 test_race_deck.py $(BUILD)/libvtx.so

.PHONY: race-deck
