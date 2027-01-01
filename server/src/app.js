import http from 'node:http';
import { randomUUID } from 'node:crypto';
import { performance } from 'node:perf_hooks';

import { handleChat } from './chat.js';
import { ClientClosedError, HttpError, loginRequiredError } from './errors.js';
import { GithubOAuth, publicAccount } from './github.js';
import {
  applyCommonHeaders,
  readClientRequestBody,
  sendHttpError,
  sendJson,
} from './http-utils.js';
import { loadOrCreateIpHashKey } from './ip-key.js';
import { createLogger } from './logger.js';
import {
  publicQuota,
  quotaDayInfo,
  resolveQuota,
} from './quota.js';
import { openStore } from './store.js';
import { createShareHandlers } from './shares.js';
import {
  generateDeviceId,
  generateDeviceToken,
  getClientIp,
  hmacHex,
  parseBearerToken,
  parseJsonObject,
  redactText,
  sha256Hex,
} from './util.js';

export const SERVICE_VERSION = '0.2.0';

function authError() {
  return new HttpError(401, 'invalid_api_key', '缺少或无效的 Bearer token', {
    headers: { 'WWW-Authenticate': 'Bearer' },
  });
}

function methodNotAllowed(allowed) {
  return new HttpError(405, 'method_not_allowed', '请求方法不被允许', {
    headers: { Allow: allowed.join(', ') },
  });
}

export function createApp({
  config,
  fetchImpl = globalThis.fetch,
  now = () => new Date(),
  log = createLogger({ level: config.logLevel }),
}) {
  const store = openStore(config.dbPath);
  let ipHashKey;
  try {
    ipHashKey = loadOrCreateIpHashKey(config.dbPath);
  } catch (error) {
    store.close();
    throw error;
  }
  const github = new GithubOAuth({ config, store, fetchImpl, log, now });

  function authenticate(req) {
    const token = parseBearerToken(req);
    if (!token || token.length > 512) throw authError();
    const device = store.findDeviceByTokenHash(sha256Hex(token));
    if (!device) throw authError();
    return device;
  }

  function ipHashFor(req) {
    const ip = getClientIp(req, config.trustProxy);
    return hmacHex(ipHashKey, ip);
  }

  const share = createShareHandlers({
    store,
    config,
    now,
    authenticate,
    ipHashFor,
  });

  async function registerDevice(req, res) {
    const raw = await readClientRequestBody(req, config.requestMaxBytes);
    parseJsonObject(raw, { allowEmpty: true });
    const current = now();
    const dayInfo = quotaDayInfo(current, config.quotaTimezone);
    const ipHash = ipHashFor(req);
    const deviceId = generateDeviceId();
    const token = generateDeviceToken();
    const nowIso = current.toISOString();

    store.transaction(() => {
      if (config.quota.registerIpDaily > 0) {
        const used = store.getUsage(dayInfo.day, 'register_ip', ipHash);
        if (used >= config.quota.registerIpDaily) {
          throw new HttpError(429, 'registration_limit_exceeded', '当前 IP 今日注册设备次数已达上限', {
            headers: { 'Retry-After': String(dayInfo.retryAfterSeconds) },
            extra: {
              scope: 'register',
              limit: config.quota.registerIpDaily,
              used,
              remaining: 0,
              resets_at: dayInfo.resetsAt,
            },
          });
        }
      }
      store.addUsage(dayInfo.day, 'register_ip', ipHash, 1, nowIso);
      store.insertDevice({
        id: deviceId,
        tokenHash: sha256Hex(token),
        createdAt: nowIso,
      });
    });

    sendJson(res, 200, {
      device_id: deviceId,
      token,
      token_type: 'Bearer',
      created_at: nowIso,
    });
  }

  function getMe(req, res) {
    const device = authenticate(req);
    const current = now();
    const quota = resolveQuota({
      store,
      config,
      device,
      ipHash: ipHashFor(req),
      now: current,
    });
    sendJson(res, 200, {
      device_id: device.id,
      account: publicAccount(device, config.accountMaxDevices),
      quota: publicQuota(quota),
    });
  }

  function getModels(req, res) {
    authenticate(req);
    const created = Math.floor(now().getTime() / 1000);
    sendJson(res, 200, {
      object: 'list',
      data: config.upstream.models.map((id) => ({
        id,
        object: 'model',
        created,
        owned_by: 'liuguang',
      })),
    });
  }

  async function chatCompletions(req, res, requestId) {
    const device = authenticate(req);
    if (!device.account && config.quota.anonDeviceDaily === 0) {
      // A zero anonymous daily quota disables anonymous chat rather than
      // making it unlimited: daily use requires a bound GitHub account.
      throw loginRequiredError();
    }
    const rawBody = await readClientRequestBody(req, config.requestMaxBytes);
    const body = parseJsonObject(rawBody);
    const ipHash = ipHashFor(req);
    await handleChat({
      res,
      rawBody,
      body,
      device,
      ipHash,
      config,
      store,
      log,
      now,
      fetchImpl,
      requestId,
    });
  }

  async function githubStart(req, res) {
    const device = authenticate(req);
    const raw = await readClientRequestBody(req, config.requestMaxBytes);
    parseJsonObject(raw, { allowEmpty: true });
    const result = await github.startFlow(device);
    sendJson(res, 200, result);
  }

  async function githubPoll(req, res) {
    const device = authenticate(req);
    const raw = await readClientRequestBody(req, config.requestMaxBytes);
    const body = parseJsonObject(raw);
    const result = await github.pollFlow(device, body.flow_id);
    sendJson(res, 200, result);
  }

  function githubUnbind(req, res) {
    const device = authenticate(req);
    sendJson(res, 200, github.unbind(device));
  }

  function health(req, res) {
    sendJson(res, 200, {
      ok: true,
      service: 'liuguang-server',
      version: SERVICE_VERSION,
      time: now().toISOString(),
      upstream_configured: config.upstream.configured,
      github_configured: config.github.configured,
    });
  }

  const routes = {
    '/healthz': { GET: health },
    '/api/device/register': { POST: registerDevice },
    '/api/me': { GET: getMe },
    '/api/account/github/start': { POST: githubStart },
    '/api/account/github/poll': { POST: githubPoll },
    '/api/account/github': { DELETE: githubUnbind },
    '/api/recipes': { GET: share.listRecipes, POST: share.uploadRecipe },
    '/api/diagnostics': { POST: share.uploadDiagnostic },
    '/v1/models': { GET: getModels },
    '/v1/chat/completions': { POST: chatCompletions },
  };

  const dynamicRoutes = [
    {
      pattern: /^\/api\/recipes\/([^/]+)$/,
      handlers: { GET: share.getRecipe, DELETE: share.deleteRecipe },
    },
    {
      pattern: /^\/api\/diagnostics\/([^/]+)$/,
      handlers: { GET: share.getDiagnostic },
    },
  ];

  function logPathFor(pathname) {
    if (pathname.startsWith('/api/recipes/')) return '/api/recipes/:code';
    if (pathname.startsWith('/api/diagnostics/')) return '/api/diagnostics/:code';
    return pathname;
  }

  async function handleRequest(req, res) {
    const started = performance.now();
    const requestId = randomUUID();
    applyCommonHeaders(res, requestId);
    req.on('error', () => {});
    res.on('error', () => {});

    let pathname = '/';
    try {
      pathname = new URL(req.url ?? '/', 'http://localhost').pathname;
    } catch {
      pathname = '/';
    }

    try {
      let handlers = routes[pathname];
      let params = [];
      if (!handlers) {
        for (const route of dynamicRoutes) {
          const match = route.pattern.exec(pathname);
          if (match) {
            handlers = route.handlers;
            params = match.slice(1);
            break;
          }
        }
      }
      if (!handlers) {
        throw new HttpError(404, 'not_found', '接口不存在');
      }
      const handler = handlers[req.method];
      if (!handler) {
        throw methodNotAllowed(Object.keys(handlers));
      }
      await handler(req, res, requestId, ...params);
    } catch (error) {
      if (error instanceof HttpError) {
        if (!res.headersSent) sendHttpError(res, error);
        else if (!res.writableEnded) {
          try {
            res.end();
          } catch {
            // Client disconnected.
          }
        }
      } else if (error instanceof ClientClosedError || res.destroyed) {
        // The client closed the connection; there is no response to send.
      } else {
        log.error('request_failed', {
          request_id: requestId,
          method: req.method,
          path: logPathFor(pathname).slice(0, 200),
          error_name: error?.name ?? 'Error',
          error_message: redactText(error?.message ?? '', [config.upstream.apiKey]),
        });
        if (!res.headersSent) {
          sendHttpError(
            res,
            new HttpError(500, 'internal_error', '服务器内部错误'),
          );
        } else if (!res.writableEnded) {
          try {
            res.end();
          } catch {
            // Client disconnected.
          }
        }
      }
    } finally {
      if (!res.writableEnded) {
        try {
          res.end();
        } catch {
          // Client disconnected.
        }
      }
      log.info('http_request', {
        request_id: requestId,
        method: req.method,
        path: logPathFor(pathname).slice(0, 200),
        status: res.statusCode,
        duration_ms: Math.round(performance.now() - started),
      });
    }
  }

  const server = http.createServer((req, res) => {
    void handleRequest(req, res);
  });
  server.on('clientError', (error, socket) => {
    if (socket.writable) {
      socket.end('HTTP/1.1 400 Bad Request\r\nConnection: close\r\nContent-Length: 0\r\n\r\n');
    }
  });

  async function close() {
    if (server.listening) {
      await new Promise((resolve) => {
        let settled = false;
        const finish = () => {
          if (settled) return;
          settled = true;
          clearTimeout(forceTimer);
          resolve();
        };
        const forceTimer = setTimeout(() => {
          server.closeAllConnections?.();
          finish();
        }, 5000);
        forceTimer.unref?.();
        server.close(finish);
        server.closeIdleConnections?.();
      });
    }
    store.close();
  }

  return { server, store, github, log, close };
}
