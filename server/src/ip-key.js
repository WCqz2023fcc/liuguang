import fs from 'node:fs';
import path from 'node:path';
import { randomBytes } from 'node:crypto';

/**
 * IP addresses are only ever stored as HMAC values. The key lives beside the
 * database (data dir permissions are 0700, the file is 0600) and is generated
 * once. Losing it only resets the current day's IP buckets.
 */
export function loadOrCreateIpHashKey(dbPath) {
  const keyPath = path.join(path.dirname(dbPath), 'ip-hmac.key');
  const readKey = () => {
    const value = fs.readFileSync(keyPath, 'utf8').trim();
    if (value.length < 32) {
      throw new Error('IP 哈希密钥文件无效');
    }
    return value;
  };

  try {
    return readKey();
  } catch (error) {
    if (error?.code !== 'ENOENT') throw error;
  }

  const key = randomBytes(32).toString('base64url');
  try {
    const fd = fs.openSync(keyPath, 'wx', 0o600);
    try {
      fs.writeFileSync(fd, `${key}\n`, 'utf8');
    } finally {
      fs.closeSync(fd);
    }
    return key;
  } catch (error) {
    if (error?.code === 'EEXIST') return readKey();
    throw error;
  }
}
