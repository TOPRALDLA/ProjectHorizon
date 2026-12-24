# Memory management

## Physical pages

`pmm.c` reads the Multiboot2 memory map and tracks 4 KiB pages in a bitmap.
Memory below 1 MiB, the kernel image, boot information, and the bitmap are
reserved. `pmm_alloc` returns contiguous pages or `NULL`; the caller owns them
until `pmm_free` with the same count. Freeing a free page panics.

## Page tables

`paging.c` builds one identity mapping shared by all CPUs. It covers the first
4 GiB and usable RAM above it with 2 MiB pages, split into 4 KiB pages where
permissions differ. Kernel text is read-only, only text is executable, and page
zero is unmapped. Device registers are uncached and the framebuffer is
write-combining. `paging_ensure` maps firmware tables on demand.

## Heap

`heap.c` is a first-fit allocator with 16-byte alignment. Free blocks are
sorted by address and merged. `kmalloc` may return `NULL`; `kfree` panics on
pointers that are not live allocations.

## Not implemented

Separate address spaces, demand paging, page reclaim, TLB shootdown, and guard
pages for kernel stacks.
