# Filesystems

## Current state

No VFS or on-disk filesystem is implemented.

## Planned work

Define a VFS interface for nodes, directory lookup, file operations, mounts,
and per-process file descriptors. Implement and test FAT32 and EXT2 in stages
once a storage interface exists. Keep filesystem-specific disk formats behind
the VFS operations so another format can be added later.

Tests should cover path traversal, missing entries, descriptor lifetime, and
reads across block boundaries using known disk images.
