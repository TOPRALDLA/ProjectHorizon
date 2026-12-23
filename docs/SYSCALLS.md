# System calls

## Current state

There is no userspace or system call entry path.

## Planned work

Define the x86_64 calling convention and return-value rules before implementing
the first system calls. Start with output and process termination, then add
file and process operations as the VFS and process subsystems become available.
Document argument validation and error returns for each implemented call.

Tests should exercise successful calls, invalid arguments, and return to
userspace after a call.
