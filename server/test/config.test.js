import assert from 'node:assert/strict';
import path from 'node:path';
import test from 'node:test';

import { ConfigError, DEFAULT_MODELS, loadConfig } from '../src/config.js';

test('loadConfig uses safe defaults and warns about disabled integrations', () => {
  const config = loadConfig({}, { cwd: '/tmp/liuguang-config-test' });
  assert.equal(config.host, '127.0.0.1');
  assert.equal(config.port, 8800);
  assert.equal(config.dbPath, path.resolve('/tmp/liuguang-config-test/data/liuguang.sqlite3'));
  assert.equal(config.trustProxy, false);
  assert.equal(config.quotaTimezone, 'Asia/Shanghai');
  assert.equal(config.quota.anonDeviceDaily, 30000);
  assert.equal(config.quota.deviceDaily, 150000);
  assert.equal(config.quota.accountDaily, 300000);
  assert.equal(config.quota.ipDaily, 500000);
  assert.equal(config.quota.globalDaily, 5000000);
  assert.equal(config.quota.registerIpDaily, 20);
  assert.equal(config.accountMaxDevices, 3);
  assert.deepEqual(config.share, {
    recipeMaxBytes: 262144,
    diagnosticsMaxBytes: 5242880,
    recipeTtlDays: 30,
    diagnosticsTtlDays: 7,
    recipesPerAccount: 100,
    diagnosticsPerAccount: 20,
    recipeUploadsPerDeviceDaily: 30,
    diagnosticUploadsPerDeviceDaily: 10,
    recipeFetchesPerIpDaily: 300,
    diagnosticFetchesPerIpDaily: 60,
  });
  assert.deepEqual(config.upstream.models, DEFAULT_MODELS);
  assert.equal(config.upstream.configured, false);
  assert.equal(config.github.configured, false);
  assert.ok(config.warnings.some((warning) => warning.includes('GITHUB_CLIENT_ID')));
});

test('loadConfig parses upstream, GitHub and quota overrides', () => {
  const config = loadConfig({
    UPSTREAM_BASE_URL: 'https://example.com/v1/',
    UPSTREAM_API_KEY: 'sk-test-secret',
    UPSTREAM_MODELS: 'model-a, model-b, model-a',
    UPSTREAM_FORCE_STREAM_USAGE: 'no',
    GITHUB_CLIENT_ID: 'client-id',
    GITHUB_SCOPE: '',
    QUOTA_GLOBAL_DAILY_TOKENS: '0',
    QUOTA_ANON_DEVICE_DAILY_TOKENS: '0',
    QUOTA_REGISTER_IP_DAILY: '0',
    QUOTA_TIMEZONE: 'UTC',
    TRUST_PROXY: '1',
  });
  assert.equal(config.upstream.baseUrl, 'https://example.com/v1');
  assert.equal(config.upstream.configured, true);
  assert.deepEqual(config.upstream.models, ['model-a', 'model-b']);
  assert.equal(config.upstream.forceStreamUsage, false);
  assert.equal(config.github.configured, true);
  assert.equal(config.github.scope, '');
  assert.equal(config.quota.globalDaily, 0);
  assert.equal(config.quota.anonDeviceDaily, 0);
  assert.equal(config.quota.registerIpDaily, 0);
  assert.equal(config.quotaTimezone, 'UTC');
  assert.equal(config.trustProxy, true);
});

test('loadConfig rejects invalid numeric, URL and timezone values by variable name', () => {
  assert.throws(() => loadConfig({ PORT: '70000' }), /PORT/);
  assert.throws(() => loadConfig({ PORT: 'eight' }), /PORT/);
  assert.throws(() => loadConfig({ QUOTA_IP_DAILY_TOKENS: '-1' }), /QUOTA_IP_DAILY_TOKENS/);
  assert.throws(() => loadConfig({ ACCOUNT_MAX_DEVICES: '0' }), /ACCOUNT_MAX_DEVICES/);
  assert.throws(() => loadConfig({ QUOTA_TIMEZONE: 'Mars/Olympus' }), /QUOTA_TIMEZONE/);
  assert.throws(() => loadConfig({ UPSTREAM_BASE_URL: 'ftp://example.com' }), /UPSTREAM_BASE_URL/);
  assert.throws(
    () => loadConfig({ UPSTREAM_BASE_URL: 'https://user:pass@example.com/v1' }),
    /UPSTREAM_BASE_URL/,
  );
  assert.throws(
    () => loadConfig({ UPSTREAM_BASE_URL: 'https://example.com/v1/chat/completions' }),
    /UPSTREAM_BASE_URL/,
  );
  assert.throws(() => loadConfig({ UPSTREAM_MODELS: ' , ' }), /UPSTREAM_MODELS/);
  assert.throws(() => loadConfig({ SHARE_RECIPE_MAX_BYTES: '10' }), /SHARE_RECIPE_MAX_BYTES/);
  assert.throws(() => loadConfig({ SHARE_DIAGNOSTIC_TTL_DAYS: '0' }), /SHARE_DIAGNOSTIC_TTL_DAYS/);
  assert.throws(() => loadConfig({ SHARE_RECIPES_PER_ACCOUNT: '0' }), /SHARE_RECIPES_PER_ACCOUNT/);
  assert.throws(
    () => loadConfig({ SHARE_RECIPE_UPLOADS_PER_DEVICE_DAILY: '-1' }),
    /SHARE_RECIPE_UPLOADS_PER_DEVICE_DAILY/,
  );
});

test('ConfigError messages do not include secret values', () => {
  const secret = 'sk-super-secret-value';
  try {
    loadConfig({ UPSTREAM_API_KEY: `${secret}\nsecond-line` });
    assert.fail('expected config error');
  } catch (error) {
    assert.ok(error instanceof ConfigError);
    assert.match(error.message, /UPSTREAM_API_KEY/);
    assert.equal(error.message.includes(secret), false);
  }
});

test('non-local plaintext upstream URLs produce a warning', () => {
  const config = loadConfig({
    UPSTREAM_BASE_URL: 'http://example.com/v1',
    UPSTREAM_API_KEY: 'sk-test-secret',
  });
  assert.ok(config.warnings.some((warning) => warning.includes('UPSTREAM_BASE_URL')));
});
