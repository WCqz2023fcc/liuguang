import fs from 'node:fs';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import { once } from 'node:events';

import { createApp } from '../src/app.js';
import { loadConfig } from '../src/config.js';
import { createLogger } from '../src/logger.js';

export const UPSTREAM_KEY = 'sk-test-upstream-secret-0123456789';
export const GITHUB_CLIENT_ID = 'github-client-id-for-tests';
export const GITHUB_ACCESS_TOKEN = 'gho_test_access_token_secret_0123456789';
export const CONTENT_MARKER = 'CHAT_CONTENT_MUST_NOT_BE_STORED_7f2b';

export function makeClock(iso = '2026-12-27T02:00:00.000Z') {
  let current = Date.parse(iso);
  return {
    now: () => new Date(current),
    advance(ms) {
      current += ms;
    },
    set(isoValue) {
      current = Date.parse(isoValue);
    },
  };
}

export async function listen(server) {
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  const { port } = server.address();
  return `http://127.0.0.1:${port}`;
}

export async function closeHttpServer(server) {
  if (!server || !server.listening) return;
  await new Promise((resolve) => {
    server.close(() => resolve());
    server.closeAllConnections?.();
  });
}

export function localOnlyFetch(input, init) {
  const rawUrl = typeof input === 'string' ? input : input?.url;
  const url = new URL(String(rawUrl));
  if (!['127.0.0.1', 'localhost', '::1', '[::1]'].includes(url.hostname)) {
    throw new Error(`tests must not call external origins: ${url.origin}`);
  }
  return globalThis.fetch(input, init);
}

async function readRequestBody(req) {
  const chunks = [];
  for await (const chunk of req) chunks.push(chunk);
  return Buffer.concat(chunks).toString('utf8');
}

export async function createMockUpstream(handler) {
  const requests = [];
  const server = http.createServer(async (req, res) => {
    let raw = '';
    try {
      raw = await readRequestBody(req);
    } catch {
      res.destroy();
      return;
    }
    let json = null;
    try {
      json = raw ? JSON.parse(raw) : null;
    } catch {
      json = null;
    }
    const request = {
      method: req.method,
      url: req.url,
      headers: req.headers,
      raw,
      json,
    };
    requests.push(request);
    try {
      await handler(request, res, requests);
    } catch {
      if (!res.headersSent) {
        res.writeHead(500, { 'Content-Type': 'application/json' });
        res.end(JSON.stringify({ error: { message: 'mock upstream failed' } }));
      } else {
        res.destroy();
      }
    }
  });
  const url = await listen(server);
  return {
    url,
    server,
    requests,
    close: () => closeHttpServer(server),
  };
}

export function defaultUpstreamHandler({ json }, res) {
  if (json?.stream === true) {
    res.writeHead(200, { 'Content-Type': 'text/event-stream' });
    res.write('data: {"id":"chunk-1","choices":[{"delta":{"role":"assistant","content":"mock answer"}}]}\n\n');
    res.write(
      `data: ${JSON.stringify({
        id: 'chunk-2',
        choices: [{ delta: { content: ` ${CONTENT_MARKER}` }, finish_reason: 'stop' }],
        usage: { prompt_tokens: 4, completion_tokens: 6, total_tokens: 10 },
      })}\n\n`,
    );
    res.end('data: [DONE]\n\n');
    return;
  }
  const payload = {
    id: 'chatcmpl-test',
    object: 'chat.completion',
    created: 1700000000,
    model: json?.model ?? 'test-model',
    choices: [
      {
        index: 0,
        message: { role: 'assistant', content: `mock answer ${CONTENT_MARKER}` },
        finish_reason: 'stop',
      },
    ],
    usage: { prompt_tokens: 4, completion_tokens: 6, total_tokens: 10 },
  };
  res.writeHead(200, { 'Content-Type': 'application/json; charset=utf-8' });
  res.end(JSON.stringify(payload));
}

export async function createMockGithub({
  interval = 5,
  expiresIn = 900,
  user = { id: 123456, login: 'octocat' },
} = {}) {
  const codes = new Map();
  const tokens = new Map();
  const deviceCodeRequests = [];
  const tokenRequests = [];
  const userRequests = [];
  let currentUser = { ...user };
  let sequence = 0;

  const readForm = async (req) => new URLSearchParams(await readRequestBody(req));

  const server = http.createServer(async (req, res) => {
    if (req.method === 'POST' && req.url === '/login/device/code') {
      const form = await readForm(req);
      deviceCodeRequests.push(form);
      if (form.get('client_id') !== GITHUB_CLIENT_ID) {
        res.writeHead(200, { 'Content-Type': 'application/json' });
        res.end(JSON.stringify({ error: 'incorrect_client_credentials' }));
        return;
      }
      sequence += 1;
      const deviceCode = `gh-device-secret-${sequence}`;
      const userCode = `CODE-${String(sequence).padStart(4, '0')}`;
      codes.set(deviceCode, { authorized: false, used: false, userCode });
      res.writeHead(200, { 'Content-Type': 'application/json' });
      res.end(
        JSON.stringify({
          device_code: deviceCode,
          user_code: userCode,
          verification_uri: 'https://github.com/login/device',
          expires_in: expiresIn,
          interval,
        }),
      );
      return;
    }

    if (req.method === 'POST' && req.url === '/login/oauth/access_token') {
      const form = await readForm(req);
      tokenRequests.push(form);
      if (form.get('client_id') !== GITHUB_CLIENT_ID) {
        res.writeHead(200, { 'Content-Type': 'application/json' });
        res.end(JSON.stringify({ error: 'incorrect_client_credentials' }));
        return;
      }
      if (form.get('grant_type') !== 'urn:ietf:params:oauth:grant-type:device_code') {
        res.writeHead(200, { 'Content-Type': 'application/json' });
        res.end(JSON.stringify({ error: 'unsupported_grant_type' }));
        return;
      }
      const code = codes.get(form.get('device_code') ?? '');
      if (!code) {
        res.writeHead(200, { 'Content-Type': 'application/json' });
        res.end(JSON.stringify({ error: 'bad_verification_code' }));
        return;
      }
      if (!code.authorized) {
        res.writeHead(200, { 'Content-Type': 'application/json' });
        res.end(JSON.stringify({ error: 'authorization_pending' }));
        return;
      }
      if (code.used) {
        res.writeHead(200, { 'Content-Type': 'application/json' });
        res.end(JSON.stringify({ error: 'bad_verification_code' }));
        return;
      }
      code.used = true;
      const accessToken = `${GITHUB_ACCESS_TOKEN}_${sequence}`;
      tokens.set(accessToken, { ...currentUser });
      res.writeHead(200, { 'Content-Type': 'application/json' });
      res.end(
        JSON.stringify({
          access_token: accessToken,
          token_type: 'bearer',
          scope: 'read:user',
        }),
      );
      return;
    }

    if (req.method === 'GET' && req.url === '/user') {
      userRequests.push(req.headers.authorization ?? '');
      const token = /^Bearer\s+(\S+)$/i.exec(req.headers.authorization ?? '')?.[1];
      const userForToken = token ? tokens.get(token) : null;
      if (!userForToken) {
        res.writeHead(401, { 'Content-Type': 'application/json' });
        res.end(JSON.stringify({ message: 'Bad credentials' }));
        return;
      }
      res.writeHead(200, { 'Content-Type': 'application/json' });
      res.end(JSON.stringify(userForToken));
      return;
    }

    res.writeHead(404, { 'Content-Type': 'application/json' });
    res.end(JSON.stringify({ error: 'mock route not found' }));
  });
  const url = await listen(server);
  return {
    url,
    server,
    codes,
    tokenRequests,
    deviceCodeRequests,
    userRequests,
    authorizeAll() {
      for (const code of codes.values()) code.authorized = true;
    },
    setUser(nextUser) {
      currentUser = { ...nextUser };
    },
    lastDeviceCode() {
      return [...codes.keys()].at(-1);
    },
    close: () => closeHttpServer(server),
  };
}

export async function createTestEnv({
  env = {},
  upstreamHandler = defaultUpstreamHandler,
  withGithub = false,
  githubOptions = {},
  clock = makeClock(),
} = {}) {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'liuguang-server-test-'));
  const upstream = await createMockUpstream(upstreamHandler);
  const githubMock = withGithub ? await createMockGithub(githubOptions) : null;
  const baseEnv = {
    DB_PATH: path.join(tmpDir, 'data', 'test.sqlite3'),
    UPSTREAM_BASE_URL: `${upstream.url}/v1`,
    UPSTREAM_API_KEY: UPSTREAM_KEY,
    UPSTREAM_MODELS: 'test-model',
    QUOTA_ANON_DEVICE_DAILY_TOKENS: '100',
    QUOTA_DEVICE_DAILY_TOKENS: '200',
    QUOTA_ACCOUNT_DAILY_TOKENS: '300',
    QUOTA_IP_DAILY_TOKENS: '1000',
    QUOTA_GLOBAL_DAILY_TOKENS: '1000',
    QUOTA_REGISTER_IP_DAILY: '20',
    ACCOUNT_MAX_DEVICES: '2',
    GITHUB_CLIENT_ID: withGithub ? GITHUB_CLIENT_ID : '',
    GITHUB_OAUTH_BASE: githubMock?.url ?? 'https://github.com',
    GITHUB_API_BASE: githubMock?.url ?? 'https://api.github.com',
    LOG_LEVEL: 'debug',
    ...env,
  };
  const config = loadConfig(baseEnv);
  const logs = [];
  const log = createLogger({
    level: 'debug',
    write: (level, line) => logs.push(line),
  });
  const app = createApp({
    config,
    log,
    now: clock.now,
    fetchImpl: localOnlyFetch,
  });
  const baseUrl = await listen(app.server);

  async function request(route, { method = 'GET', token, body, headers = {} } = {}) {
    const requestHeaders = { ...headers };
    if (token) requestHeaders.Authorization = `Bearer ${token}`;
    let payload;
    if (body !== undefined) {
      payload = Buffer.isBuffer(body)
        ? body
        : typeof body === 'string'
          ? body
          : JSON.stringify(body);
      if (!Object.keys(requestHeaders).some((key) => key.toLowerCase() === 'content-type')) {
        requestHeaders['Content-Type'] = 'application/json';
      }
    }
    const response = await localOnlyFetch(`${baseUrl}${route}`, {
      method,
      headers: requestHeaders,
      body: payload,
    });
    const buffer = Buffer.from(await response.arrayBuffer());
    const text = buffer.toString('utf8');
    let json = null;
    try {
      json = text ? JSON.parse(text) : null;
    } catch {
      json = null;
    }
    return { status: response.status, headers: response.headers, text, json, buffer };
  }

  async function registerDevice() {
    const response = await request('/api/device/register', { method: 'POST' });
    if (response.status !== 200 || !response.json?.token) {
      throw new Error(`device registration failed: ${response.status} ${response.text}`);
    }
    return response.json;
  }

  function databaseBytes() {
    const dataDirectory = path.join(tmpDir, 'data');
    return fs
      .readdirSync(dataDirectory)
      .filter((name) => name.startsWith('test.sqlite3'))
      .map((name) => fs.readFileSync(path.join(dataDirectory, name)).toString('utf8'))
      .join('\n');
  }

  async function close() {
    await app.close();
    await upstream.close();
    await githubMock?.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }

  return {
    tmpDir,
    baseUrl,
    config,
    app,
    store: app.store,
    clock,
    log,
    logs,
    upstream,
    githubMock,
    request,
    registerDevice,
    databaseBytes,
    close,
  };
}
