"""Runs the real firmware image on an emulated MK22FN512 (needs `pip install unicorn`).

Only what this firmware uses is modelled: flash commands, clocks, timers, serial
ports, GPIO and an SX1262 on SPI0. Time is approximate, one CPU instruction takes
a fixed time, and the idle time between two events is skipped.
"""
import struct

from unicorn import UC_ARCH_ARM, UC_MODE_MCLASS, UC_MODE_THUMB, Uc, UcError
from unicorn.arm_const import (UC_ARM_REG_BASEPRI, UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_MSP, UC_ARM_REG_PC,
                               UC_ARM_REG_PRIMASK, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
                               UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7, UC_ARM_REG_R8,
                               UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11, UC_ARM_REG_R12, UC_ARM_REG_SP,
                               UC_CPU_ARM_CORTEX_M4)

FLASH_SIZE = 0x80000
FLASH_BLOCK_SIZE = 0x40000
SECTOR_SIZE = 0x800
RAM_START, RAM_SIZE = 0x1FFF0000, 0x20000
PERIPHERALS = 0x40000000
HANDLER_RETURN = 0x70000000

INSTRUCTIONS_PER_STEP = 400
US_PER_STEP = 20
US_PER_TIMER_READ = 0.1

# A refresh is lost when the next one follows sooner.
WATCHDOG_ACCEPTS_US = 3000

# After an event the main loop gets this many steps to react before time jumps ahead.
STEPS_AFTER_EVENT = 6

IRQ_SYSTICK = -1
IRQ_LPUART0, IRQ_UART0, IRQ_UART2, IRQ_PIT2, IRQ_PORTD = 30, 31, 35, 50, 62

UART0, UART1, UART2 = 0x4006A000, 0x4006B000, 0x4006C000
UART_C2, UART_S1, UART_D = 3, 4, 7
C2_TRANSMIT_INTERRUPTS, C2_RECEIVE_INTERRUPT = 0xC0, 0x20

SAVED_REGISTERS = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_R4, UC_ARM_REG_R5,
                   UC_ARM_REG_R6, UC_ARM_REG_R7, UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
                   UC_ARM_REG_R12, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_CPSR)


class PowerFailure(Exception):
    """The simulated power went away in the middle of a flash command."""


class Mk22:
    def __init__(self, image, radio=None, has_crystal=True):
        self.has_crystal = has_crystal
        self.reference_input = None  # "logic" or "sine": what the radio's 32 MHz oscillator gives to PTA18
        self.reference_speed = 1.0
        self.reference_ticks = 0
        self.flash = bytearray(b"\xff" * FLASH_SIZE)
        self.flash[: len(image)] = image
        self.radio = radio
        self.flash_commands_until_failure = None
        self.flash_command_count = 0
        self.console = bytearray()
        self.fc_output = bytearray()
        self.fc_input = bytearray()  # UART0: from the flight controller with CRSF, from the EC with SBUS
        self.ec_output = bytearray()
        self.console_input = bytearray()
        self.vtx_input = bytearray()
        self.vtx_output = bytearray()
        self.now_us = 0.0
        self.reset()

    # ------------------------------------------------------------ start and run

    def reset(self):
        self.cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        self.cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M4)
        self.cpu.mem_map(0, FLASH_SIZE, 5)
        self.cpu.mem_write(0, bytes(self.flash))
        self.cpu.mem_map(RAM_START, RAM_SIZE)
        self.cpu.mem_write(RAM_START, b"\xa5" * RAM_SIZE)
        self.cpu.mem_map(HANDLER_RETURN, 0x1000)
        self.cpu.mmio_map(PERIPHERALS, 0x100000, self._read, None, self._write, None)
        self.cpu.mmio_map(0xE0000000, 0x10000, self._read_core, None, self._write_core, None)
        self.registers = {}
        self.core_registers = {}
        self.pending = set()
        self.timers = {}
        self.pit_deadline = None
        self.next_tick_us = None
        self.spi_received = 0
        self.is_reset_requested = False
        self.watchdog_unlock = []
        self.gpio = [0] * 5
        self.watchdog_refresh = []
        self.watchdog_refreshed_us = None  # not yet accepted by the watchdog's slow clock
        self.watchdog_restarted_us = 0
        self.exception = None
        self.busy_steps = 0
        self.external_deadline_us = None  # the next thing that happens outside the chip
        stack, entry = struct.unpack("<II", self.flash[:8])
        self.cpu.reg_write(UC_ARM_REG_MSP, stack)
        self.pc = entry

    def run_us(self, duration_us, until=lambda: False):
        end = self.now_us + duration_us
        while self.now_us < end and not self.is_reset_requested and not until():
            self._update_devices()  # something may have happened outside since the last step
            self._run_interrupts()
            self._execute(self.pc, 0xFFFFFFFE, INSTRUCTIONS_PER_STEP)
            self.pc = self.cpu.reg_read(UC_ARM_REG_PC) | 1
            self.now_us += US_PER_STEP
            self._skip_idle_time(end)
            self._update_devices()
            self._update_watchdog()
            self._run_interrupts()

    def _skip_idle_time(self, end):
        if self.pending or self.next_tick_us is None:
            self.busy_steps = STEPS_AFTER_EVENT
        if self.busy_steps > 0:
            self.busy_steps -= 1
            return
        radio_us = self.radio.send_done_us if self.radio is not None else None
        deadlines = (end, self.next_tick_us, self.pit_deadline, radio_us, self.external_deadline_us)
        self.now_us = max(self.now_us, min(deadline for deadline in deadlines if deadline is not None))
        self.busy_steps = STEPS_AFTER_EVENT

    def _execute(self, start, end, count):
        try:
            self.cpu.emu_start(start, end, count=count)
        except UcError as error:
            if self.exception is None:
                pc = self.cpu.reg_read(UC_ARM_REG_PC)
                raise RuntimeError(f"CPU fault at 0x{pc:08X}: {error}") from error
        if self.exception is not None:
            exception, self.exception = self.exception, None
            raise exception

    def _update_devices(self):
        if self.next_tick_us is not None and self.now_us >= self.next_tick_us:
            self.next_tick_us += 1000
            self.pending.add(IRQ_SYSTICK)
        if self.pit_deadline is not None and self.now_us >= self.pit_deadline:
            self.pit_deadline += self._pit_period_us()
            self.pending.add(IRQ_PIT2)
        if self.radio is not None:
            self.radio.update(self.now_us)
            if self.radio.take_dio1_edge():
                self.pending.add(IRQ_PORTD)
            if self.radio.has_unannounced_event():
                self.busy_steps = STEPS_AFTER_EVENT  # the firmware has to find it by polling
        if self.registers.get(0x4002A008, 0) & 0x00800000:  # LPUART0 transmit interrupt
            self.pending.add(IRQ_LPUART0)
        for uart, irq, received in ((UART0, IRQ_UART0, self.fc_input), (UART2, IRQ_UART2, self.vtx_input)):
            control = self.registers.get(uart + UART_C2, 0)
            if control & C2_TRANSMIT_INTERRUPTS or (received and control & C2_RECEIVE_INTERRUPT):
                self.pending.add(irq)

    def _update_watchdog(self):
        if self.watchdog_refreshed_us is not None and self.now_us - self.watchdog_refreshed_us >= WATCHDOG_ACCEPTS_US:
            self.watchdog_restarted_us = self.watchdog_refreshed_us
            self.watchdog_refreshed_us = None
        timeout_us = (self.registers.get(0x40052004, 0) << 16 | self.registers.get(0x40052006, 0)) * 1000
        is_running = self.registers.get(0x40052000, 0) & 1
        if is_running and self.now_us - self.watchdog_restarted_us > timeout_us:
            raise RuntimeError(f"the watchdog restarts the chip after {self.now_us / 1e6:.1f} s")

    def _refresh_watchdog(self, value):
        self.watchdog_refresh = (self.watchdog_refresh + [value])[-2:]
        if self.watchdog_refresh == [0xA602, 0xB480]:
            self.watchdog_refreshed_us = self.now_us

    def _run_interrupts(self):
        for irq in (IRQ_LPUART0, IRQ_UART0, IRQ_UART2, IRQ_SYSTICK, IRQ_PORTD, IRQ_PIT2):
            if irq not in self.pending or self.cpu.reg_read(UC_ARM_REG_PRIMASK) & 1:
                continue
            if self.cpu.reg_read(UC_ARM_REG_BASEPRI) != 0 and irq in (IRQ_PORTD, IRQ_PIT2):
                continue
            if irq != IRQ_SYSTICK and not self._is_enabled(irq):
                continue
            self.pending.discard(irq)
            self._call_handler(irq)

    def _is_enabled(self, irq):
        return bool(self.core_registers.get(0xE100 + irq // 32 * 4, 0) >> (irq % 32) & 1)

    def _call_handler(self, irq):
        saved = [self.cpu.reg_read(register) for register in SAVED_REGISTERS]
        vectors = self.core_registers.get(0xED08, 0)
        handler = struct.unpack("<I", self.cpu.mem_read(vectors + 4 * (16 + irq), 4))[0]
        self.cpu.reg_write(UC_ARM_REG_SP, (saved[13] - 0x20) & ~7)
        self.cpu.reg_write(UC_ARM_REG_LR, HANDLER_RETURN | 1)
        self._execute(handler, HANDLER_RETURN, 2_000_000)
        if self.cpu.reg_read(UC_ARM_REG_PC) & ~1 != HANDLER_RETURN:
            raise RuntimeError(f"the handler of interrupt {irq} does not return")
        for register, value in zip(SAVED_REGISTERS, saved):
            self.cpu.reg_write(register, value)

    # -------------------------------------------------------------- peripherals

    def _read(self, _cpu, offset, size, _data):
        try:
            return self._read_peripheral(PERIPHERALS + offset, size)
        except Exception as error:  # Exceptions cannot pass through the emulator.
            self.exception = error
            self.cpu.emu_stop()
            return 0

    def _write(self, _cpu, offset, size, value, _data):
        try:
            self._write_peripheral(PERIPHERALS + offset, size, value)
        except Exception as error:
            self.exception = error
            self.cpu.emu_stop()

    def _read_peripheral(self, address, size):
        if address == 0x40020000:  # FTFA_FSTAT, always idle
            return self.registers.get(address, 0) | 0x80
        if address == 0x4007F000:  # RCM_SRS0: power on
            return 0x82
        if address == 0x40064006:  # MCG_S: IREFST follows C1, the FLL is selected
            return 0x10 if self.registers.get(0x40064000, 4) & 4 else 0
        if address == 0x40064000:
            return self.registers.get(address, 4)
        if address == 0x4003D004:  # RTC_TPR
            self.now_us += 5
            return int(self.now_us * 32768 / 1e6) % 32768 if self.has_crystal else 0
        if address == 0x40037114:  # PIT channel 1: microseconds, counting down
            self.now_us += US_PER_TIMER_READ
            return 0xFFFFFFFF - int(self.now_us)
        if address == 0x40037124:  # PIT channel 2: assume the handler starts at once
            return self.registers.get(0x40037120, 0)
        if address == 0x4004000C:  # LPTMR0_CNR
            return self.reference_ticks
        if address == 0x4002C02C:  # SPI0_SR
            return 0x80020000
        if address == 0x4002C038:  # SPI0_POPR
            return self.spi_received
        uart_inputs = {UART0: self.fc_input, UART1: self.console_input, UART2: self.vtx_input}
        if address & ~0xFFF in uart_inputs:
            received = uart_inputs[address & ~0xFFF]
            if address & 0xFFF == UART_S1:  # transmitter empty, maybe data
                return 0xC0 | (0x20 if received else 0)
            if address & 0xFFF == UART_D:
                return received.pop(0) if received else 0
        if address == 0x4002A004:  # LPUART0_STAT
            return 0x00C00000
        if address & ~0x1FF == 0x400FF000 and address & 0x3F == 0x10:  # GPIO_PDIR
            return self._read_pins((address - 0x400FF000) // 0x40)
        value = 0
        for i in range(size):
            value |= self.registers.get(("byte", address + i), 0) << (8 * i)
        return self.registers.get(address, value)

    def _read_pins(self, port):
        pins = self.gpio[port]
        if self.radio is not None:
            if port == 3 and self.radio.is_dio1_high():
                pins |= 1 << 1
            if port == 4 and self.radio.has_unannounced_event():
                pins |= 1 << 5  # where the wire goes when it is not on PTD1
        return pins

    def _count_reference_ticks(self):
        register = self.registers.get
        assert register(0x40040004) == 3 | 5 << 3, "OSCERCLK / 64"
        is_amplifying = bool(register(0x40064001, 0) & 4)
        is_connected = register(0x40049048, 0) & 0x700 == 0 and register(0x40065000, 0) & 0x80
        is_heard = self.reference_input == ("sine" if is_amplifying else "logic")
        if register(0x40040000, 0) & 1 and is_connected and is_heard and self.radio is not None and self.radio.has_tcxo:
            divider = 64 << (register(0x40065002, 0) >> 6)
            self.reference_ticks = int(self.now_us * 32 * self.reference_speed / divider) & 0xFFFF

    def _write_peripheral(self, address, size, value):
        if address == 0x4004000C:
            self._count_reference_ticks()
            return
        if address == 0x40020000:
            self._write_flash_status(value)
        elif address in (0x40020004, 0x40020008):
            if size != 4:
                raise RuntimeError("flash command registers must be written as words")
            self.registers[address] = value
        elif address == 0x4002C034:  # SPI0_PUSHR
            self.spi_received = self.radio.exchange(value & 0xFF) if self.radio is not None else 0
        elif address == UART1 + UART_D:
            self.console.append(value)
        elif address == UART0 + UART_D:
            assert self.gpio[1] >> 19 & 1, "PTB19 has to be high while the EC port transmits"
            self.ec_output.append(value)
        elif address == UART2 + UART_D:
            self.vtx_output.append(value)
        elif address == 0x4002A00C:
            self.fc_output.append(value & 0xFF)
        elif address & ~0x1FF == 0x400FF000:
            self._write_gpio((address - 0x400FF000) // 0x40, address & 0x3F, value)
        elif address == 0x40037128:  # PIT channel 2 control
            is_running = value & 1
            self.pit_deadline = self.now_us + self._pit_period_us() if is_running else None
        elif address == 0x4005200E:
            self.watchdog_unlock.append(value)
        elif address == 0x4005200C:
            self._refresh_watchdog(value)
        elif address == 0x40052000:
            self.registers[address] = value
            self.watchdog_restarted_us = self.now_us
        elif address == UART0 + 5:  # UART0_S2 has flags, keep only the settings
            self.registers[address] = value & 0x3F
        else:
            self.registers[address] = value

    def _pit_period_us(self):
        return (self.registers.get(0x40037120, 0) + 1) / 35.995648

    def _write_gpio(self, port, register, value):
        before = self.gpio[port]
        if register == 0x00:
            self.gpio[port] = value
        elif register == 0x04:
            self.gpio[port] |= value
        elif register == 0x08:
            self.gpio[port] &= ~value
        elif register == 0x0C:
            self.gpio[port] ^= value
        else:
            self.registers[0x400FF000 + port * 0x40 + register] = value
        if port == 0 and self.radio is not None and (before ^ self.gpio[0]) & (1 << 14):
            self.radio.select(not self.gpio[0] & (1 << 14))

    def driven_level(self, port, pin):
        """0 or 1, or None while the firmware leaves the pin floating."""
        is_gpio = self.registers.get(0x40049000 + port * 0x1000 + pin * 4, 0) >> 8 & 7 == 1
        is_output = self.registers.get(0x400FF014 + port * 0x40, 0) >> pin & 1
        return self.gpio[port] >> pin & 1 if is_gpio and is_output else None

    def is_led_on(self, port, pin):
        return bool(self.gpio[port] >> pin & 1)  # as LEDS_ARE_ACTIVE_LOW = 0 in board_pins.h

    # -------------------------------------------------------------------- flash

    def _write_flash_status(self, value):
        address = 0x40020000
        self.registers[address] = self.registers.get(address, 0) & ~(value & 0x70)
        if value & 0x80:
            self._run_flash_command()

    def _run_flash_command(self):
        if self.flash_commands_until_failure is not None:
            if self.flash_commands_until_failure == 0:
                raise PowerFailure
            self.flash_commands_until_failure -= 1
        self.flash_command_count += 1
        command = self.registers[0x40020004] >> 24
        target = self.registers[0x40020004] & 0xFFFFFF
        pc = self.cpu.reg_read(UC_ARM_REG_PC)
        if pc < FLASH_SIZE and pc // FLASH_BLOCK_SIZE == target // FLASH_BLOCK_SIZE:
            raise RuntimeError(f"code at 0x{pc:X} changes the flash block it runs from")
        if command == 0x09:
            if target % SECTOR_SIZE:
                raise RuntimeError("sector address is not aligned")
            self._store(target, b"\xff" * SECTOR_SIZE)
        elif command == 0x06:
            if self.flash[target : target + 4] != b"\xff" * 4:
                raise RuntimeError(f"0x{target:X} is programmed twice")
            self._store(target, struct.pack("<I", self.registers[0x40020008]))
        else:
            raise RuntimeError(f"unknown flash command 0x{command:02X}")

    def _store(self, address, data):
        self.flash[address : address + len(data)] = data
        self.cpu.mem_write(address, bytes(data))

    # --------------------------------------------------------- core peripherals

    def _read_core(self, _cpu, offset, _size, _data):
        if offset == 0x1004:  # DWT_CYCCNT
            self.now_us += 1
            return int(self.now_us * 21) & 0xFFFFFFFF
        return self.core_registers.get(offset, 0)

    def _write_core(self, _cpu, offset, _size, value, _data):
        if offset == 0xED0C and value >> 16 == 0x05FA and value & 4:
            self.is_reset_requested = True
            self.cpu.emu_stop()
        elif 0xE100 <= offset < 0xE120:
            self.core_registers[offset] = self.core_registers.get(offset, 0) | value
        else:
            self.core_registers[offset] = value
            if offset == 0xE010:
                self.next_tick_us = self.now_us + 1000 if value & 1 else None
