# Command line build, equivalent to the MCUXpresso project.
#   make            build the firmware into build/
#   make test       run the tests of the hardware-independent code on this computer
#   make flash      program the receiver with pyOCD
CROSS   ?= arm-none-eabi-
PYTHON  ?= python3
BUILD   := build
NAME    := elrs-rx-mk22

SOURCES := $(shell find boot board startup source -name '*.c' | sort)
OBJECTS := $(SOURCES:%.c=$(BUILD)/%.o)

CPU     := -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard
CFLAGS  := $(CPU) -std=gnu11 -Os --specs=nano.specs -g3 -Wall -Wextra -Wshadow -Wundef -Wstrict-prototypes \
           -ffunction-sections -fdata-sections -fno-common \
           -DCPU_MK22FN512CAP12 -I. -Isource -isystem CMSIS -isystem device
LDFLAGS := $(CPU) -T linker/mk22fn512_receiver.ld -nostdlib \
           -Wl,--gc-sections -Wl,-Map=$(BUILD)/$(NAME).map -Wl,--print-memory-usage

all: $(BUILD)/$(NAME).hex $(BUILD)/$(NAME).bin $(BUILD)/$(NAME)_ota.bin
	$(CROSS)size $(BUILD)/$(NAME).elf
	$(PYTHON) tools/check_image.py $(BUILD)/$(NAME).bin $(BUILD)/$(NAME)_ota.bin

$(BUILD)/$(NAME).elf: $(OBJECTS) linker/mk22fn512_receiver.ld
	$(CROSS)gcc $(LDFLAGS) $(OBJECTS) -o $@

$(BUILD)/%.o: %.c Makefile
	@mkdir -p $(dir $@)
	$(CROSS)gcc $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/$(NAME).hex: $(BUILD)/$(NAME).elf
	$(CROSS)objcopy -O ihex $< $@

$(BUILD)/$(NAME).bin: $(BUILD)/$(NAME).elf
	$(CROSS)objcopy -O binary --gap-fill 0xFF $< $@

$(BUILD)/$(NAME)_ota.bin: $(BUILD)/$(NAME).elf
	$(CROSS)objcopy -O binary --gap-fill 0xFF --remove-section=.boot --remove-section=.boot_ram_code $< $@

test:
	$(MAKE) -C tests

flash: $(BUILD)/$(NAME).hex
	pyocd flash --target k22f $<

clean:
	rm -rf $(BUILD)
	$(MAKE) -C tests clean

.PHONY: all test flash clean
-include $(OBJECTS:.o=.d)
