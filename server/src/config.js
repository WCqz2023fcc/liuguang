import path from 'node:path';

export class ConfigError extends Error {
  constructor(message) {
    super(message);
    this.name = 'ConfigError';
  }
}

export const DEFAULT_MODELS = ['deepseek-flash', 'deepseek-v4-pro'];

function readValue(env, name) {
  const value = env[name];
  if (value === undefined) return '';
  return String(value).trim();
}

function parseInteger(env, name, fallback, { min = 0, max = Number.MAX_SAFE_INTEGER } = {}) {
  const raw = readValue(env, name);
  if (raw === '') return fallback;
  if (!/^\d+$/.test(raw)) {
    throw new ConfigError(`${name} 必须是非负整数`);
  }
  const value = Number(raw);
  if (!Number.isSafeInteger(value) || value < min || value > max) {
    throw new ConfigError(`${name} 超出允许范围（${min}-${max}）`);
  }
  return value;
}

function parseBoolean(env, name, fallback) {
  const raw = readValue(env, name).toLowerCase();
  if (raw === '') return fallback;
  if (['true', '1', 'yes', 'on'].includes(raw)) return true;
  if (['false', '0', 'no', 'off'].includes(raw)) return false;
  throw new ConfigError(`${name} 必须是 true 或 false`);
}

function parseHttpUrl(name, raw) {
  if (!raw) return '';
  let url;
  try {
    url = new URL(raw);
  } catch {
    throw new ConfigError(`${name} 必须是合法的 http(s) URL`);
  }
  if (url.protocol !== 'http:' && url.protocol !== 'https:') {
    throw new ConfigError(`${name} 只支持 http:// 或 https://`);
  }
  if (url.username || url.password) {
    throw new ConfigError(`${name} 不能包含用户名或密码`);
  }
  if (url.search || url.hash) {
    throw new ConfigError(`${name} 不能包含查询参数或片段`);
  }
  return url.toString().replace(/\/+$/, '');
}

function parseModels(env) {
  const raw = readValue(env, 'UPSTREAM_MODELS');
  if (raw === '') return [...DEFAULT_MODELS];
  const models = [];
  const seen = new Set();
  for (const part of raw.split(',')) {
    const model = part.trim();
    if (!model) continue;
    if (model.length > 200 || /[\s\u0000-\u001f\u007f]/.test(model)) {
      throw new ConfigError('UPSTREAM_MODELS 包含非法模型名');
    }
    if (!seen.has(model)) {
      seen.add(model);
      models.push(model);
    }
  }
  if (models.length === 0) {
    throw new ConfigError('UPSTREAM_MODELS 至少需要包含一个模型名');
  }
  if (models.length > 100) {
    throw new ConfigError('UPSTREAM_MODELS 最多支持 100 个模型');
  }
  return models;
}

function parseTimeZone(env) {
  const timeZone = readValue(env, 'QUOTA_TIMEZONE') || 'Asia/Shanghai';
  try {
    new Intl.DateTimeFormat('en-US', { timeZone }).format(new Date(0));
  } catch {
    throw new ConfigError('QUOTA_TIMEZONE 不是合法的 IANA 时区');
  }
  return timeZone;
}

function validateSecret(name, raw) {
  if (!raw) return '';
  if (/[\r\n\u0000-\u001f\u007f]/.test(raw)) {
    throw new ConfigError(`${name} 不能包含换行或控制字符`);
  }
  return raw;
}

export function loadConfig(env = process.env, { cwd = process.cwd() } = {}) {
  const warnings = [];

  const host = readValue(env, 'HOST') || '127.0.0.1';
  if (/\s/.test(host)) throw new ConfigError('HOST 不能包含空白字符');
  const port = parseInteger(env, 'PORT', 8800, { min: 0, max: 65535 });
  const dbPath = path.resolve(cwd, readValue(env, 'DB_PATH') || './data/liuguang.sqlite3');
  const trustProxy = parseBoolean(env, 'TRUST_PROXY', false);
  const quotaTimezone = parseTimeZone(env);

  const quota = {
    anonDeviceDaily: parseInteger(env, 'QUOTA_ANON_DEVICE_DAILY_TOKENS', 30000),
    deviceDaily: parseInteger(env, 'QUOTA_DEVICE_DAILY_TOKENS', 150000),
    accountDaily: parseInteger(env, 'QUOTA_ACCOUNT_DAILY_TOKENS', 300000),
    ipDaily: parseInteger(env, 'QUOTA_IP_DAILY_TOKENS', 500000),
    globalDaily: parseInteger(env, 'QUOTA_GLOBAL_DAILY_TOKENS', 5000000),
    registerIpDaily: parseInteger(env, 'QUOTA_REGISTER_IP_DAILY', 20, { max: 1000000 }),
  };
  const accountMaxDevices = parseInteger(env, 'ACCOUNT_MAX_DEVICES', 3, { min: 1, max: 100 });
  const requestMaxBytes = parseInteger(env, 'REQUEST_MAX_BYTES', 1048576, {
    min: 1024,
    max: 64 * 1024 * 1024,
  });

  const share = {
    recipeMaxBytes: parseInteger(env, 'SHARE_RECIPE_MAX_BYTES', 256 * 1024, {
      min: 1024,
      max: 16 * 1024 * 1024,
    }),
    diagnosticsMaxBytes: parseInteger(env, 'SHARE_DIAGNOSTICS_MAX_BYTES', 5 * 1024 * 1024, {
      min: 1024,
      max: 32 * 1024 * 1024,
    }),
    recipeTtlDays: parseInteger(env, 'SHARE_RECIPE_TTL_DAYS', 30, {
      min: 1,
      max: 3650,
    }),
    diagnosticsTtlDays: parseInteger(env, 'SHARE_DIAGNOSTIC_TTL_DAYS', 7, {
      min: 1,
      max: 3650,
    }),
    recipesPerAccount: parseInteger(env, 'SHARE_RECIPES_PER_ACCOUNT', 100, {
      min: 1,
      max: 10000,
    }),
    diagnosticsPerAccount: parseInteger(env, 'SHARE_DIAGNOSTICS_PER_ACCOUNT', 20, {
      min: 1,
      max: 10000,
    }),
    recipeUploadsPerDeviceDaily: parseInteger(
      env,
      'SHARE_RECIPE_UPLOADS_PER_DEVICE_DAILY',
      30,
      { min: 0, max: 1000000 },
    ),
    diagnosticUploadsPerDeviceDaily: parseInteger(
      env,
      'SHARE_DIAGNOSTIC_UPLOADS_PER_DEVICE_DAILY',
      10,
      { min: 0, max: 1000000 },
    ),
    recipeFetchesPerIpDaily: parseInteger(env, 'SHARE_RECIPE_FETCHES_PER_IP_DAILY', 300, {
      min: 0,
      max: 1000000,
    }),
    diagnosticFetchesPerIpDaily: parseInteger(
      env,
      'SHARE_DIAGNOSTIC_FETCHES_PER_IP_DAILY',
      60,
      { min: 0, max: 1000000 },
    ),
  };

  const upstreamBaseUrl = parseHttpUrl('UPSTREAM_BASE_URL', readValue(env, 'UPSTREAM_BASE_URL'));
  if (upstreamBaseUrl.endsWith('/chat/completions')) {
    throw new ConfigError('UPSTREAM_BASE_URL 应填写 API 根路径（例如 https://api.deepseek.com/v1），不要包含 /chat/completions');
  }
  const upstreamApiKey = validateSecret('UPSTREAM_API_KEY', readValue(env, 'UPSTREAM_API_KEY'));
  const upstream = {
    baseUrl: upstreamBaseUrl,
    apiKey: upstreamApiKey,
    models: parseModels(env),
    headersTimeoutMs: parseInteger(env, 'UPSTREAM_HEADERS_TIMEOUT_MS', 60000, {
      min: 100,
      max: 600000,
    }),
    idleTimeoutMs: parseInteger(env, 'UPSTREAM_IDLE_TIMEOUT_MS', 120000, {
      min: 100,
      max: 3600000,
    }),
    maxResponseBytes: parseInteger(env, 'UPSTREAM_MAX_RESPONSE_BYTES', 8 * 1024 * 1024, {
      min: 1024,
      max: 128 * 1024 * 1024,
    }),
    forceStreamUsage: parseBoolean(env, 'UPSTREAM_FORCE_STREAM_USAGE', true),
  };
  upstream.configured = Boolean(upstream.baseUrl && upstream.apiKey);
  upstream.modelsSet = new Set(upstream.models);

  const githubClientId = readValue(env, 'GITHUB_CLIENT_ID');
  if (/[\s\u0000-\u001f\u007f]/.test(githubClientId)) {
    throw new ConfigError('GITHUB_CLIENT_ID 包含非法字符');
  }
  const githubScopeRaw = env.GITHUB_SCOPE;
  const githubScope =
    githubScopeRaw === undefined ? 'read:user' : String(githubScopeRaw).trim();
  if (/[\r\n\u0000-\u001f\u007f]/.test(githubScope)) {
    throw new ConfigError('GITHUB_SCOPE 不能包含换行或控制字符');
  }
  const github = {
    clientId: githubClientId,
    scope: githubScope,
    oauthBaseUrl: parseHttpUrl('GITHUB_OAUTH_BASE', readValue(env, 'GITHUB_OAUTH_BASE') || 'https://github.com'),
    apiBaseUrl: parseHttpUrl('GITHUB_API_BASE', readValue(env, 'GITHUB_API_BASE') || 'https://api.github.com'),
    timeoutMs: parseInteger(env, 'GITHUB_TIMEOUT_MS', 15000, { min: 100, max: 120000 }),
  };
  github.configured = Boolean(github.clientId);

  const logLevel = readValue(env, 'LOG_LEVEL').toLowerCase() || 'info';
  if (!['debug', 'info', 'warn', 'error'].includes(logLevel)) {
    throw new ConfigError('LOG_LEVEL 必须是 debug、info、warn 或 error');
  }

  if (upstream.baseUrl && !upstream.apiKey) {
    warnings.push('UPSTREAM_API_KEY 未设置：/v1/chat/completions 将返回 503');
  }
  if (upstream.apiKey && !upstream.baseUrl) {
    warnings.push('UPSTREAM_BASE_URL 未设置：/v1/chat/completions 将返回 503');
  }
  if (!github.configured) {
    warnings.push('GITHUB_CLIENT_ID 未设置：GitHub 账号绑定未启用');
  }
  for (const [name, value] of [
    ['UPSTREAM_BASE_URL', upstream.baseUrl],
    ['GITHUB_OAUTH_BASE', github.oauthBaseUrl],
    ['GITHUB_API_BASE', github.apiBaseUrl],
  ]) {
    if (value.startsWith('http://') && !/^http:\/\/(127\.0\.0\.1|localhost|\[::1\])(?::\d+)?(?:\/|$)/i.test(value)) {
      warnings.push(`${name} 使用非 HTTPS 地址，凭证与对话内容可能被窃听`);
    }
  }

  return {
    host,
    port,
    dbPath,
    trustProxy,
    quotaTimezone,
    quota,
    accountMaxDevices,
    requestMaxBytes,
    share,
    upstream,
    github,
    logLevel,
    warnings,
  };
}
