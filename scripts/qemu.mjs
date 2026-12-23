import { spawn } from 'node:child_process';
import { copyFileSync, existsSync, mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

const mode = process.argv[2] ?? 'run';
if (!['run', 'debug', 'test'].includes(mode)) throw new Error('Expected run, debug, or test');
const firmwarePairs = [
  ['/usr/share/OVMF/OVMF_CODE_4M.fd', '/usr/share/OVMF/OVMF_VARS_4M.fd'],
  ['/usr/share/OVMF/OVMF_CODE.fd', '/usr/share/OVMF/OVMF_VARS.fd'],
  ['/usr/share/edk2/ovmf/OVMF_CODE.fd', '/usr/share/edk2/ovmf/OVMF_VARS.fd'],
];
const pair = firmwarePairs.find(([code, vars]) => existsSync(code) && existsSync(vars));
const code = process.env.OVMF_CODE ?? pair?.[0];
const vars = process.env.OVMF_VARS ?? pair?.[1];
if (!code || !vars || !existsSync(code) || !existsSync(vars)) {
  throw new Error('Set OVMF_CODE and OVMF_VARS to matching firmware files.');
}
if (!existsSync('build/ttos.iso')) throw new Error('Build the ISO with make iso first.');
const temporary = mkdtempSync(join(tmpdir(), 'ttos-'));
const writableVars = join(temporary, 'vars.fd');
copyFileSync(vars, writableVars);
const args = [
  '-machine', 'q35', '-m', '256M',
  '-drive', `if=pflash,format=raw,readonly=on,file=${code}`,
  '-drive', `if=pflash,format=raw,file=${writableVars}`,
  '-cdrom', 'build/ttos.iso', '-boot', 'd', '-serial', 'stdio',
  '-display', 'none', '-monitor', 'none', '-no-reboot', '-no-shutdown',
];
if (mode === 'debug') args.push('-S', '-s');
const child = spawn(process.env.QEMU_BIN ?? 'qemu-system-x86_64', args, {
  stdio: mode === 'test' ? ['ignore', 'pipe', 'pipe'] : 'inherit',
});
const expected = [
  'TopraksThingsOS', 'TTOS Kernel', 'Architecture: x86_64',
  'Boot protocol: Multiboot2', 'Kernel initialized successfully.',
].join('\n') + '\n';
let output = '';
let passed = false;
let failed = false;
let timer;
if (mode === 'test') {
  timer = setTimeout(() => { failed = true; child.kill(); }, 60_000);
  child.stdout.on('data', chunk => {
    output = (output + chunk.toString()).slice(-65536);
    if (output.replaceAll('\r', '').includes(expected)) {
      passed = true;
      child.kill();
    }
  });
  child.stderr.on('data', chunk => process.stderr.write(chunk));
}
child.on('error', error => {
  failed = true;
  console.error(error.message);
});
child.on('close', (status) => {
  clearTimeout(timer);
  rmSync(temporary, { recursive: true, force: true });
  if (mode === 'test') {
    if (passed && !failed) console.log('UEFI boot serial check passed.');
    else {
      console.error('UEFI boot serial check failed or timed out. Captured output:\n' + output);
      process.exitCode = 1;
    }
  } else if (failed || status !== 0) process.exitCode = 1;
});
