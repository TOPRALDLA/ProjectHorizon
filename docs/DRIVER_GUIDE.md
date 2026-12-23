# Driver guide

## Current state

The x86_64 COM1 serial driver initializes the UART and polls for transmit
readiness. Polling is bounded to avoid waiting indefinitely.

## Adding a driver

Keep hardware-specific code under the appropriate architecture or driver
directory. Document the device interface, initialization order, and failure
behavior. Add an emulator test or record the hardware used for verification.
The planned driver infrastructure includes PCI enumeration, a timer, keyboard
input, display output, and storage interfaces.
