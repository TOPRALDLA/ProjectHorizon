import { spawn } from 'node:child_process';
import {
  accessSync, constants, copyFileSync, existsSync, mkdtempSync, rmSync, truncateSync, writeFileSync,
} from 'node:fs';
import { connect } from 'node:net';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

/* HORIZON_* is preferred; the former TTOS_* names still work. */
const setting = name => process.env[`HORIZON_${name}`] ?? process.env[`TTOS_${name}`];
const mode = process.argv[2] ?? 'run';
if (!['run', 'run-serial', 'debug', 'test'].includes(mode)) {
  throw new Error('Expected run, run-serial, debug, or test');
}
if (!existsSync('build/horizon.iso')) throw new Error('Build the ISO with make iso first.');

const firmwarePairs = [
  ['/usr/share/OVMF/OVMF_CODE_4M.fd', '/usr/share/OVMF/OVMF_VARS_4M.fd'],
  ['/usr/share/OVMF/OVMF_CODE.fd', '/usr/share/OVMF/OVMF_VARS.fd'],
  ['/usr/share/edk2/ovmf/OVMF_CODE.fd', '/usr/share/edk2/ovmf/OVMF_VARS.fd'],
];
const pair = firmwarePairs.find(([code, vars]) => existsSync(code) && existsSync(vars));
const code = process.env.OVMF_CODE ?? pair?.[0];
const vars = process.env.OVMF_VARS ?? pair?.[1];

let kvm = false;
if (setting('ACCEL') !== 'tcg') {
  try {
    accessSync('/dev/kvm', constants.R_OK | constants.W_OK);
    kvm = true;
  } catch { /* Fall back to software emulation. */ }
}
const cpus = setting('CPUS') ?? '4';

/* A blank sparse image; Horizon formats it only when the user asks for it. */
function createDisk(path) {
  if (existsSync(path)) return;
  writeFileSync(path, '');
  truncateSync(path, 256 * 1024 * 1024);
}

function startQemu({ smp = cpus, bios = false, disk, extra = [], stdio = 'inherit' }) {
  const temporary = mkdtempSync(join(tmpdir(), 'horizon-'));
  const args = [
    '-machine', 'q35', '-m', setting('MEMORY') ?? '512M', '-smp', String(smp),
    ...(kvm ? ['-accel', 'kvm', '-cpu', 'host'] : ['-accel', 'tcg', '-cpu', 'max']),
    '-cdrom', 'build/horizon.iso', '-boot', 'd', '-serial', 'stdio', '-no-reboot',
    '-rtc', 'base=localtime',
    ...(disk ? ['-drive', `file=${disk},format=raw,if=none,id=disk`, '-device', 'ide-hd,drive=disk,bus=ide.1'] : []),
  ];
  if (!bios) {
    if (!code || !vars || !existsSync(code) || !existsSync(vars)) {
      throw new Error('Set OVMF_CODE and OVMF_VARS to matching firmware files.');
    }
    copyFileSync(vars, join(temporary, 'vars.fd'));
    args.push('-drive', `if=pflash,format=raw,readonly=on,file=${code}`,
      '-drive', `if=pflash,format=raw,file=${join(temporary, 'vars.fd')}`);
  }
  const monitor = join(temporary, 'monitor');
  args.push(...extra.map(value => value.replace('@MONITOR@', monitor)));
  const child = spawn(process.env.QEMU_BIN ?? 'qemu-system-x86_64', args, { stdio });
  child.on('close', () => rmSync(temporary, { recursive: true, force: true }));
  return { child, monitor };
}

const banner = [
  'Project Horizon', 'Horizon Kernel', 'Architecture: x86_64',
  'Boot protocol: Multiboot2', 'Kernel initialized successfully.',
].join('\n') + '\n';
const booted = smp => [
  banner, 'GDT: loaded and validated', 'IDT: 256 gates loaded and validated',
  'Exception: Breakpoint (vector 3)', 'PIC: remapped', 'PIT: initialized at 100 Hz',
  'interrupts received through 8259 PIC', `SMP: ${smp}/${smp} CPUs online`, 'Starting terminals',
];
const healthy = ['selftest', 'Self-test: 6 run, 0 failed'];

/* Steps: a string is awaited on serial, { send } is typed into the serial shell. */
const checks = smp => [
  ...booted(smp), { send: healthy[0] }, healthy[1],
  { send: 'hfetch' }, 'Horizon Kernel', 'MiyabiLand', `${smp}/${smp} online`, { send: 'credits' }, 'Hakkı Demir',
  { send: 'poweroff' }, { exit: true },
];
/* sendkey names for the Turkish Q layout. */
const keysOf = text => [...text].map(c => ({ ' ': 'spc', i: 'apostrophe' })[c] ?? c);
const session = name => [
  'Project Horizon', 'Kullanıcı adı:', { send: name }, 'Parola:', { send: '1234' },
  'Hoş geldin', `${name}@horizon:~$`, { send: 'hfetch' }, `${name}@horizon`, 'Horizon Kernel', 'MiyabiLand',
];
const scenarios = [
  {
    name: 'Desktop, accounts, packages', smp: 4, disk: true,
    steps: [
      ...booted(4), { pause: 1000 },
      { keys: ['Toprak', 'toprak', '1234', '1234'].flatMap(t => [...keysOf(t.toLowerCase()), 'tab']) },
      { keys: ['spc', 'ret'] }, 'MiyabiDM: toprak signed in', ...session('toprak'),
      { send: 'usertest' }, 'User test: 25 run, 0 failed',
      { send: 'ttpkg install baykus' }, 'yönetici izni gerekir',
      { send: 'sudo ttpkg install baykus' }, 'parola:', { send: '1234' }, 'kuruldu',
      { send: 'echo kalici > not; poweroff' }, { exit: true },
    ],
    again: [
      ...booted(4), ...session('toprak'), { send: 'cat not' }, 'kalici',
      { send: 'baykus uhu' }, '< uhu >', { send: 'cat /etc/users' }, 'erişim izni yok',
      { send: 'sudo ttpkg remove baykus' }, 'parola:', { send: '1234' }, 'kaldırıldı',
      { send: 'baykus' }, 'komut bulunamadı', { send: 'poweroff' }, { exit: true },
    ],
  },
  {
    name: 'Text mode, first account', smp: 2, bios: true, menu: 1,
    steps: [
      ...booted(2), "Enter'a bas", { send: '' }, 'Ad soyad:', { send: 'Toprak' }, 'Kullanıcı adı [user]:', { send: '' },
      'Parola:', { send: '1234' }, 'tekrar', { send: '1234' }, ...session('user'),
      { send: 'sudo whoami' }, 'parola:', { send: 'yanlis' }, 'Parola yanlış', { send: 'usertest' },
      'User test: 25 run, 0 failed',
    ],
  },
  {
    name: 'USB keyboard and mouse behind a hub', smp: 4,
    devices: [
      '-machine', 'i8042=off', '-device', 'qemu-xhci,id=usb', '-device', 'usb-hub,bus=usb.0,port=1',
      '-device', 'usb-kbd,bus=usb.0,port=1.1', '-device', 'usb-mouse,bus=usb.0,port=1.2',
    ],
    steps: [
      ...booted(4), 'USB: Keyboard', 'USB: Mouse', { pause: 1000 },
      { keys: ['tab', ...keysOf('toprak'), 'tab', ...keysOf('1234'), 'tab', ...keysOf('1234'), 'ret'] },
      'MiyabiDM: toprak signed in', ...session('toprak'),
      ...(existsSync('ports/doom/data/freedoom1.wad')
        ? [{ send: 'doom -timedemo demo1' }, 'timed 7117 gametics', 'toprak@horizon:~$'] : []),
      { send: 'poweroff' }, { exit: true },
    ],
  },
  { name: 'UEFI, 4 CPUs', smp: 4, menu: 2, steps: checks(4) },
  { name: 'UEFI, 1 CPU', smp: 1, menu: 3, steps: checks(1) },
  { name: 'BIOS, 4 CPUs', smp: 4, bios: true, menu: 2, steps: checks(4) },
  {
    name: 'UEFI, legacy PIC', smp: 2, menu: 4,
    steps: [...booted(2), { send: healthy[0] }, healthy[1], { send: 'uptime' }, 'IRQs via 8259 PIC'],
  },
  {
    name: 'Page fault report', smp: 2, menu: 2,
    steps: [...booted(2), { send: 'crash null' }, 'Page fault (vector 14, error 0x2)',
      'Invalid write at address 0x0', 'RIP 0', 'System halted.'],
  },
  {
    name: 'Invalid opcode report', smp: 2, menu: 2,
    steps: [...booted(2), { send: 'crash opcode' }, 'Invalid opcode (vector 6, error 0x0)',
      'System halted.'],
  },
];

function sendKeys(monitor, keys, interval, done = () => {}) {
  const socket = connect(monitor);
  socket.on('error', () => {});
  socket.on('data', () => {});
  keys.forEach((key, i) => setTimeout(() => socket.write(`sendkey ${key} 20\n`), i * interval));
  setTimeout(() => { socket.end(); done(); }, (keys.length + 1) * interval);
}

async function runScenario(scenario) {
  if (!scenario.disk) return runBoot(scenario);
  const folder = mkdtempSync(join(tmpdir(), 'horizon-disk-'));
  const disk = join(folder, 'disk.img');
  createDisk(disk);
  try {
    return await runBoot({ ...scenario, disk })
      && await runBoot({ ...scenario, disk, name: `${scenario.name} (second boot)`, steps: scenario.again });
  } finally {
    rmSync(folder, { recursive: true, force: true });
  }
}

function runBoot({ name, smp, bios, disk, devices = [], menu = 0, steps }) {
  return new Promise(resolve => {
    const { child, monitor } = startQemu({
      smp, bios, disk, stdio: ['pipe', 'pipe', 'inherit'],
      extra: [...devices, '-smbios', `type=1,serial=horizon-entry-${menu}`, '-display', 'none', '-monitor', 'unix:@MONITOR@,server,nowait'],
    });
    let output = '', partial = '', position = 0, step = 0, finished = false, paused = false;
    const finish = passed => {
      if (finished) return;
      finished = true;
      clearTimeout(timer);
      child.kill('SIGKILL');
      console.log(`${passed ? 'PASS' : 'FAIL'}  ${name}`);
      if (!passed) {
        console.error(`Waiting for ${JSON.stringify(steps[step])}. Output:\n${output.slice(-6000)}`);
      }
      resolve(passed);
    };
    const timer = setTimeout(() => finish(false), kvm ? 60_000 : 240_000);
    const advance = () => {
      while (step < steps.length && !paused) {
        const current = steps[step];
        const resume = () => { paused = false; advance(); };
        if (current.pause) {
          paused = true;
          setTimeout(resume, current.pause);
        } else if (current.keys) {
          paused = true;
          sendKeys(monitor, current.keys, 60, resume);
        } else if (current.send !== undefined) {
          child.stdin.write(current.send + '\r');
        } else if (current.exit) {
          return;
        } else {
          const found = output.indexOf(current, position);
          if (found < 0) return;
          position = found + current.length;
        }
        ++step;
      }
      if (step === steps.length && !paused) finish(true);
    };
    const decoder = new TextDecoder();
    child.stdin.on('error', () => {});
    child.stdout.on('data', chunk => {
      /* A colour code may be split between chunks; its first half waits here. */
      const text = partial + decoder.decode(chunk, { stream: true });
      partial = text.match(/\x1b(\[[0-9;]*)?$/)?.[0] ?? '';
      output += text.slice(0, text.length - partial.length)
        .replace(/\x1b\[[0-9;]*[A-Za-z]/g, '').replaceAll('\r', '');
      advance();
    });
    child.on('error', error => { console.error(error.message); finish(false); });
    child.on('close', status => finish(Boolean(steps[step]?.exit) && status === 0));
  });
}

if (mode === 'test') {
  console.log(`Running ${scenarios.length} boot scenarios with ${kvm ? 'KVM' : 'software emulation'}`);
  const width = Number(setting('TEST_JOBS') ?? 3);
  const queue = [...scenarios], results = [];
  await Promise.all(Array.from({ length: width }, async () => {
    while (queue.length) results.push(await runScenario(queue.shift()));
  }));
  if (results.includes(false)) process.exitCode = 1;
  else console.log('All boot scenarios passed.');
} else {
  const extra = mode === 'run' ? [] : ['-display', 'none', '-monitor', 'none'];
  if (mode === 'debug') extra.push('-S', '-s');
  const disk = setting('DISK') ?? 'build/disk.img';
  createDisk(disk);
  const { child } = startQemu({ extra, disk });
  child.on('error', error => { console.error(error.message); process.exitCode = 1; });
  child.on('close', status => { if (status !== 0) process.exitCode = 1; });
}
