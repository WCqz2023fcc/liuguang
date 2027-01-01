const formatterCache = new Map();

function formatterFor(timeZone) {
  let formatter = formatterCache.get(timeZone);
  if (!formatter) {
    formatter = new Intl.DateTimeFormat('en-US', {
      timeZone,
      year: 'numeric',
      month: '2-digit',
      day: '2-digit',
      hour: '2-digit',
      minute: '2-digit',
      second: '2-digit',
      hourCycle: 'h23',
    });
    formatterCache.set(timeZone, formatter);
  }
  return formatter;
}

function localParts(ms, timeZone) {
  const parts = {};
  for (const part of formatterFor(timeZone).formatToParts(new Date(ms))) {
    if (part.type !== 'literal') parts[part.type] = Number(part.value);
  }
  return parts;
}

function timeZoneOffsetMs(ms, timeZone) {
  const parts = localParts(ms, timeZone);
  const asUtc = Date.UTC(
    parts.year,
    parts.month - 1,
    parts.day,
    parts.hour,
    parts.minute,
    parts.second,
  );
  return asUtc - Math.floor(ms / 1000) * 1000;
}

function zonedMidnightUtc(year, month, day, timeZone) {
  // Resolve local midnight in timeZone. Iterating handles ordinary DST
  // transitions; a time zone that skips midnight entirely resolves to the
  // first representable instant near it.
  const targetAsUtc = Date.UTC(year, month - 1, day, 0, 0, 0);
  let timestamp = targetAsUtc - timeZoneOffsetMs(targetAsUtc, timeZone);
  for (let i = 0; i < 3; i += 1) {
    const offset = timeZoneOffsetMs(timestamp, timeZone);
    const next = targetAsUtc - offset;
    if (next === timestamp) break;
    timestamp = next;
  }
  return timestamp;
}

export function quotaDayInfo(now, timeZone) {
  const ms = now.getTime();
  const parts = localParts(ms, timeZone);
  const day = `${String(parts.year).padStart(4, '0')}-${String(parts.month).padStart(2, '0')}-${String(parts.day).padStart(2, '0')}`;
  const nextDate = new Date(Date.UTC(parts.year, parts.month - 1, parts.day + 1));
  const resetsAtMs = zonedMidnightUtc(
    nextDate.getUTCFullYear(),
    nextDate.getUTCMonth() + 1,
    nextDate.getUTCDate(),
    timeZone,
  );
  return {
    day,
    timeZone,
    resetsAt: new Date(resetsAtMs).toISOString(),
    resetsAtMs,
    retryAfterSeconds: Math.max(1, Math.ceil((resetsAtMs - ms) / 1000)),
  };
}

function makeLimit(scope, limit, used) {
  return {
    scope,
    limit,
    used,
    unlimited: limit === 0,
    remaining: limit === 0 ? null : Math.max(limit - used, 0),
  };
}

export function quotaBuckets(device, ipHash) {
  const buckets = [{ scope: 'device', subject: device.id }];
  if (device.account) {
    buckets.push({ scope: 'account', subject: String(device.account.id) });
  }
  buckets.push({ scope: 'ip', subject: ipHash });
  buckets.push({ scope: 'global', subject: 'all' });
  return buckets;
}

export function resolveQuota({ store, config, device, ipHash, now }) {
  const info = quotaDayInfo(now, config.quotaTimezone);
  const ipUsed = store.getUsage(info.day, 'ip', ipHash);
  const globalUsed = store.getUsage(info.day, 'global', 'all');
  const deviceUsed = store.getUsage(info.day, 'device', device.id);
  const limits = [];
  let mode;
  let primaryScope;

  if (device.account) {
    const accountUsed = store.getUsage(info.day, 'account', String(device.account.id));
    mode = 'account';
    primaryScope = 'account';
    limits.push(makeLimit('account', config.quota.accountDaily, accountUsed));
    limits.push(makeLimit('device', config.quota.deviceDaily, deviceUsed));
  } else {
    mode = 'anonymous';
    primaryScope = 'device';
    limits.push(makeLimit('device', config.quota.anonDeviceDaily, deviceUsed));
  }
  limits.push(makeLimit('ip', config.quota.ipDaily, ipUsed));
  limits.push(makeLimit('global', config.quota.globalDaily, globalUsed));

  const finiteRemaining = limits
    .map((limit) => limit.remaining)
    .filter((remaining) => remaining !== null);
  const remaining =
    finiteRemaining.length === 0 ? null : Math.min(...finiteRemaining);

  return {
    ...info,
    mode,
    primaryScope,
    dailyLimit: limits[0].limit,
    used: limits[0].used,
    remaining,
    limits,
  };
}

export function findExceededLimit(quota) {
  return quota.limits.find((limit) => limit.limit > 0 && limit.used >= limit.limit) ?? null;
}

export function publicQuota(quota) {
  return {
    mode: quota.mode,
    primary_scope: quota.primaryScope,
    day: quota.day,
    timezone: quota.timeZone,
    resets_at: quota.resetsAt,
    daily_limit: quota.dailyLimit,
    used: quota.used,
    remaining: quota.remaining,
    limits: quota.limits.map((limit) => ({
      scope: limit.scope,
      limit: limit.limit,
      used: limit.used,
      remaining: limit.remaining,
      unlimited: limit.unlimited,
    })),
  };
}

export function settleUsage({ store, device, ipHash, quotaDay, tokens, now }) {
  if (!Number.isSafeInteger(tokens) || tokens <= 0) return;
  const updatedAt = now.toISOString();
  const buckets = quotaBuckets(device, ipHash);
  store.transaction(() => {
    for (const bucket of buckets) {
      store.addUsage(quotaDay, bucket.scope, bucket.subject, tokens, updatedAt);
    }
  });
}
