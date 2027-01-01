#!/usr/bin/env node
import { loadConfig } from '../src/config.js';
import { quotaDayInfo } from '../src/quota.js';
import { openStore } from '../src/store.js';

process.umask(0o077);

const USAGE = `用法:
  node --env-file=.env scripts/admin.js list [--json]
  node --env-file=.env scripts/admin.js unbind <device_id>
  node --env-file=.env scripts/admin.js revoke <device_id>

说明:
  list    列出 GitHub 绑定、设备与当日用量计数器
  unbind  解除设备与 GitHub 账号的绑定（设备 token 保留）
  revoke  吊销并删除设备（该设备的 token 立即失效）`;

const [command = 'help', ...args] = process.argv.slice(2);

function usageForDay(store, config) {
  const info = quotaDayInfo(new Date(), config.quotaTimezone);
  return {
    info,
    rows: store.listUsage(info.day),
  };
}

function list(config, store, asJson) {
  const day = usageForDay(store, config);
  const accounts = store.listAccounts();
  const devices = store.listDevices();
  if (asJson) {
    process.stdout.write(
      `${JSON.stringify(
        {
          day: day.info.day,
          timezone: day.info.timeZone,
          resets_at: day.info.resetsAt,
          accounts: accounts.map((account) => ({
            id: account.id,
            provider: account.provider,
            login: account.login,
            subject: account.subject,
            device_count: account.deviceCount,
          })),
          devices: devices.map((device) => ({
            device_id: device.id,
            created_at: device.createdAt,
            account: device.account
              ? { provider: device.account.provider, login: device.account.login }
              : null,
          })),
          usage: day.rows,
        },
        null,
        2,
      )}\n`,
    );
    return;
  }

  process.stdout.write(`Accounts (${accounts.length})\n`);
  if (accounts.length === 0) {
    process.stdout.write('  (none)\n');
  } else {
    for (const account of accounts) {
      process.stdout.write(
        `  #${account.id} ${account.provider}:${account.login} subject=${account.subject} devices=${account.deviceCount}\n`,
      );
    }
  }

  process.stdout.write(`Devices (${devices.length})\n`);
  if (devices.length === 0) {
    process.stdout.write('  (none)\n');
  } else {
    for (const device of devices) {
      const bound = device.account
        ? `${device.account.provider}:${device.account.login}`
        : 'anonymous';
      process.stdout.write(
        `  ${device.id} bound=${bound} created=${device.createdAt}\n`,
      );
    }
  }

  process.stdout.write(
    `Today ${day.info.day} (${day.info.timeZone}; resets at ${day.info.resetsAt})\n`,
  );
  if (day.rows.length === 0) {
    process.stdout.write('  (no usage counters)\n');
  } else {
    for (const row of day.rows) {
      process.stdout.write(
        `  scope=${row.scope} subject=${row.subject} amount=${row.amount}\n`,
      );
    }
  }
}

let config;
let store;
try {
  if (command === 'help' || command === '--help' || command === '-h') {
    process.stdout.write(`${USAGE}\n`);
    process.exit(0);
  }
  config = loadConfig(process.env);
  store = openStore(config.dbPath);

  if (command === 'list') {
    list(config, store, args.includes('--json'));
  } else if (command === 'unbind') {
    const deviceId = args[0];
    if (!deviceId) throw new Error('缺少 device_id');
    if (!store.findDeviceById(deviceId)) throw new Error('设备不存在');
    store.transaction(() => {
      store.unbindDevice(deviceId);
      store.deleteOAuthFlowsForDevice(deviceId, 'github');
    });
    process.stdout.write(`unbound ${deviceId}\n`);
  } else if (command === 'revoke') {
    const deviceId = args[0];
    if (!deviceId) throw new Error('缺少 device_id');
    if (!store.findDeviceById(deviceId)) throw new Error('设备不存在');
    store.deleteDevice(deviceId);
    process.stdout.write(`revoked ${deviceId}\n`);
  } else {
    throw new Error(`未知命令：${command}`);
  }
} catch (error) {
  process.stderr.write(`错误：${error.message}\n`);
  if (command && !['list', 'unbind', 'revoke'].includes(command)) {
    process.stderr.write(`${USAGE}\n`);
  }
  process.exitCode = error?.name === 'ConfigError' ? 2 : 1;
} finally {
  store?.close();
}
