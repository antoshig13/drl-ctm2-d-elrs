# rxflash

Backs up and flashes the CTM2-D receiver through a USB debug probe, without pyOCD or any other
flashing program. It is a Go package without a user interface, for the app in the folder above.

| Probe | What it needs on Windows |
|---|---|
| CMSIS-DAP, version 1 and 2 (MCU-Link, DAPLink, Raspberry Pi Debug Probe and Pico, many cheap ones) | nothing |
| ST-Link V2, V2-1 and V3, also copies | ST's driver, STSW-LINK009 |
| J-Link | SEGGER's J-Link Software Pack (64-bit) |

`Find`, `Open`, `Check`, `Backup`, `Flash`, `Close` is the usual order.

- **Check** changes nothing. It makes sure that the chip is an MK22FN512, and says which firmware is on it:
  this project's with its version, any revision of DRL's (by several texts in it, not by an exact copy),
  an empty chip, or something unknown.
- **Backup** reads the whole flash twice and only saves it when both are the same.
- **Flash** refuses without a backup. It checks the file, writes only what is different, keeps the binding,
  and compares everything at the end. If the power goes away, flashing again repairs it.
- **EraseLocked** is the only way for a locked chip. Its old firmware cannot be saved.
- **Restore** puts a backup back.

`Simulated` gives a made-up probe and receiver, for the tests and to show the app without hardware.

    go test ./rxflash
