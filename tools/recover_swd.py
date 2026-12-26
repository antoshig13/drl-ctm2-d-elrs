"""pyOCD script that revives a receiver which pyOCD cannot connect to or calls "secure".

ERASES THE WHOLE CHIP, then lets pyOCD flash the given firmware:

    pyocd flash -t k22f -f 1M -M attach --script tools/recover_swd.py elrs-rx-mk22.hex

The chip only accepts the erase while it is held in reset. When the debug probe has no
wire to nRESET, connect nRESET to GND by hand until the script asks to remove it.
"""
import time

from pyocd.core import exceptions
from pyocd.target.family.target_kinetis import Kinetis

# The MDM-AP, a debug port of Kinetis chips that works even when the chip is secured.
STATUS, CONTROL = 0x00, 0x04
STATUS_ERASE_ACKNOWLEDGED = 1 << 0
STATUS_FLASH_READY = 1 << 1
STATUS_SECURED = 1 << 2
STATUS_NOT_IN_RESET = 1 << 3
STATUS_ERASE_ENABLED = 1 << 5
CONTROL_ERASE = 1 << 0
CONTROL_DEBUG_REQUEST = 1 << 2
CONTROL_SYSTEM_RESET = 1 << 3
CONTROL_HOLD_CORE = 1 << 4

ERASE_ATTEMPTS_S = 60
RELEASE_TIMEOUT_S = 60


def say(message):
    print(f"[recover] {message}", flush=True)


def wait_for(condition, timeout_s):
    """The chip may reset at any time, so failed transfers only mean "not yet"."""
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        try:
            if condition():
                return True
        except exceptions.TransferError:
            pass
        time.sleep(0.005)
    return False


def try_to_erase(mdm):
    def status_has(bits):
        return mdm.read_reg(STATUS) & bits == bits

    if not wait_for(lambda: status_has(STATUS_FLASH_READY), 0.5):
        return False
    try:
        mdm.write_reg(CONTROL, CONTROL_SYSTEM_RESET | CONTROL_HOLD_CORE)  # ignored when secured
        mdm.write_reg(CONTROL, CONTROL_ERASE | CONTROL_SYSTEM_RESET | CONTROL_HOLD_CORE)
    except exceptions.TransferError:
        return False
    return (
        wait_for(lambda: status_has(STATUS_ERASE_ACKNOWLEDGED), 1)
        and wait_for(lambda: not mdm.read_reg(CONTROL) & CONTROL_ERASE, 10)
        and wait_for(lambda: not mdm.read_reg(STATUS) & STATUS_SECURED, 1)
    )


def erase(mdm):
    deadline = time.monotonic() + ERASE_ATTEMPTS_S
    while time.monotonic() < deadline:
        if try_to_erase(mdm):
            return
    status = mdm.read_reg(STATUS)
    if not status & STATUS_ERASE_ENABLED:
        say("the chip reports that erasing is disabled")
    raise exceptions.TargetError(f"the chip did not accept the erase (MDM status 0x{status:08X}), check nRESET")


def leave_reset_with_the_core_stopped(target):
    """An empty chip would otherwise crash and reset over and over."""
    mdm = target.mdm_ap
    mdm.write_reg(CONTROL, CONTROL_DEBUG_REQUEST | CONTROL_HOLD_CORE)
    target.dp.assert_reset(False)
    say("chip erased. If you connected nRESET to GND by hand, remove that wire now.")
    if not wait_for(lambda: mdm.read_reg(STATUS) & STATUS_NOT_IN_RESET, RELEASE_TIMEOUT_S):
        raise exceptions.TargetError("the chip is still in reset, remove the wire from nRESET to GND")


def erase_instead_of_checking_security(target):
    say("erasing the whole chip. If the probe has no nRESET wire, connect nRESET to GND now.")
    target.dp.assert_reset(True)
    erase(target.mdm_ap)
    leave_reset_with_the_core_stopped(target)
    target._force_halt_on_connect = True  # makes pyOCD take over the stopped core
    say("connecting")


Kinetis.check_flash_security = erase_instead_of_checking_security
