# Memory management

## Current state

The boot entry creates a temporary identity mapping of the first GiB using
2 MiB pages. The linker places the kernel at 1 MiB and checks that it fits in
this range. There is no physical allocator, virtual memory manager, or heap.

## Planned work

Parse the Multiboot2 memory map and reserve the kernel image, boot information,
and other occupied regions before making frames available. Track usable frames
with a physical allocator. Introduce virtual mapping operations and a heap
after frame allocation is tested. Document ownership and alignment rules for
each allocation API as it is implemented.

Tests should cover unavailable ranges, overlapping reservations, exhaustion,
and allocation followed by release.
