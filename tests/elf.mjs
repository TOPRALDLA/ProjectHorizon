import { readFileSync } from 'node:fs';
import assert from 'node:assert/strict';

const file = readFileSync(process.argv[2] ?? 'build/horizon.elf');
assert.equal(file.subarray(0, 4).toString('hex'), '7f454c46', 'ELF magic');
assert.equal(file[4], 2, 'ELF64');
assert.equal(file[5], 1, 'little-endian ELF');
assert.equal(file.readUInt16LE(16), 2, 'executable ELF');
assert.equal(file.readUInt16LE(18), 62, 'x86_64 machine');
const entry = file.readBigUInt64LE(24);
const phoff = Number(file.readBigUInt64LE(32));
const phsize = file.readUInt16LE(54);
const phnum = file.readUInt16LE(56);
assert.ok(phsize >= 56 && phoff + phsize * phnum <= file.length, 'program headers');
let executableEntry = false;
for (let i = 0; i < phnum; i++) {
  const p = phoff + i * phsize;
  const type = file.readUInt32LE(p);
  const flags = file.readUInt32LE(p + 4);
  assert.ok(type !== 2 && type !== 3, 'no dynamic segment or interpreter');
  if (type !== 1) continue;
  const virtual = file.readBigUInt64LE(p + 16);
  const physical = file.readBigUInt64LE(p + 24);
  const size = file.readBigUInt64LE(p + 40);
  assert.equal(virtual, physical, 'initial identity-linked segment');
  if ((flags & 1) && entry >= virtual && entry < virtual + size) executableEntry = true;
}
assert.ok(executableEntry, 'entry point lies in an executable load segment');
assert.ok(entry < 0x40000000n, 'entry lies in initial mapping');
let header = -1;
for (let i = 0; i + 24 <= Math.min(file.length, 32768); i += 8) {
  if (file.readUInt32LE(i) === 0xe85250d6) { header = i; break; }
}
assert.ok(header >= 0, 'aligned Multiboot2 header in first 32 KiB');
assert.equal(file.readUInt32LE(header + 4), 0, 'i386 Multiboot2 entry architecture');
const length = file.readUInt32LE(header + 8);
assert.ok(length >= 24 && header + length <= Math.min(file.length, 32768), 'header length');
let sum = 0;
for (let i = 0; i < 4; i++) sum = (sum + file.readUInt32LE(header + i * 4)) >>> 0;
assert.equal(sum, 0, 'Multiboot2 checksum');
assert.equal(file.readUInt16LE(header + length - 8), 0, 'end tag type');
assert.equal(file.readUInt32LE(header + length - 4), 8, 'end tag size');
console.log('ELF and Multiboot2 header checks passed.');
