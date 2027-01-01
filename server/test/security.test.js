import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import test from 'node:test';

import {
  CONTENT_MARKER,
  UPSTREAM_KEY,
  createTestEnv,
  defaultUpstreamHandler,
} from './helpers.js';

test('bearer tokens, upstream keys and conversation content are never logged or persisted', async (t) => {
  const env = await createTestEnv();
  t.after(() => env.close());
  const registration = await env.registerDevice();

  const chat = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: {
      model: 'test-model',
      messages: [{ role: 'user', content: CONTENT_MARKER }],
      stream: false,
    },
  });
  assert.equal(chat.status, 200);
  const streamed = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: {
      model: 'test-model',
      messages: [{ role: 'user', content: CONTENT_MARKER }],
      stream: true,
    },
  });
  assert.equal(streamed.status, 200);

  const logs = env.logs.join('\n');
  const database = env.databaseBytes();
  for (const secret of [registration.token, UPSTREAM_KEY, CONTENT_MARKER]) {
    assert.equal(logs.includes(secret), false, `logs leaked ${secret.slice(0, 12)}`);
    assert.equal(database.includes(secret), false, `database leaked ${secret.slice(0, 12)}`);
  }
  assert.equal(logs.includes('authorization'), false);
  assert.equal(chat.text.includes(UPSTREAM_KEY), false);
  assert.equal(streamed.text.includes(UPSTREAM_KEY), false);

  const dataDirectory = path.join(env.tmpDir, 'data');
  assert.equal(fs.statSync(dataDirectory).mode & 0o777, 0o700);
  assert.equal(
    fs.statSync(path.join(dataDirectory, 'test.sqlite3')).mode & 0o777,
    0o600,
  );
  assert.equal(
    fs.statSync(path.join(dataDirectory, 'ip-hmac.key')).mode & 0o777,
    0o600,
  );
});

test('upstream error bodies are sanitized and failed requests are not billed', async (t) => {
  const upstreamHandler = async ({ json }, res) => {
    const content = json?.messages?.[0]?.content;
    if (content === 'trigger-400') {
      res.writeHead(400, { 'Content-Type': 'application/json' });
      res.end(
        JSON.stringify({
          error: {
            message: `bad upstream key ${UPSTREAM_KEY} and Bearer lgd_should_not_leak`,
            type: 'invalid_request_error',
          },
        }),
      );
      return;
    }
    if (content === 'trigger-401') {
      res.writeHead(401, { 'Content-Type': 'application/json' });
      res.end(JSON.stringify({ error: { message: `unauthorized ${UPSTREAM_KEY}` } }));
      return;
    }
    if (content === 'trigger-500') {
      res.writeHead(500, { 'Content-Type': 'application/json' });
      res.end(JSON.stringify({ error: { message: `server error ${UPSTREAM_KEY}` } }));
      return;
    }
    defaultUpstreamHandler({ json }, res);
  };
  const env = await createTestEnv({ upstreamHandler });
  t.after(() => env.close());
  const registration = await env.registerDevice();

  const send = (content) =>
    env.request('/v1/chat/completions', {
      method: 'POST',
      token: registration.token,
      body: {
        model: 'test-model',
        messages: [{ role: 'user', content }],
      },
    });

  const rejected = await send('trigger-400');
  assert.equal(rejected.status, 400);
  assert.equal(rejected.json.error.code, 'upstream_request_rejected');
  assert.match(rejected.json.error.message, /\[redacted\]/);
  assert.equal(rejected.text.includes(UPSTREAM_KEY), false);
  assert.equal(rejected.text.includes('lgd_should_not_leak'), false);

  const unauthorized = await send('trigger-401');
  assert.equal(unauthorized.status, 502);
  assert.equal(unauthorized.json.error.code, 'upstream_auth_failed');
  assert.equal(unauthorized.text.includes(UPSTREAM_KEY), false);
  assert.equal(unauthorized.text.includes('unauthorized'), false);

  const serverError = await send('trigger-500');
  assert.equal(serverError.status, 502);
  assert.equal(serverError.json.error.code, 'upstream_error');
  assert.equal(serverError.text.includes(UPSTREAM_KEY), false);

  const logs = env.logs.join('\n');
  assert.equal(logs.includes(UPSTREAM_KEY), false);
  assert.equal(logs.includes('lgd_should_not_leak'), false);
  assert.equal(logs.includes('bad upstream key'), false);
  assert.equal(logs.includes('unauthorized'), false);

  const me = await env.request('/api/me', { token: registration.token });
  assert.equal(me.json.quota.used, 0);
  assert.equal(env.upstream.requests.length, 3);
});

test('chat returns a clear 503 when the upstream key is not configured', async (t) => {
  const unconfigured = await createTestEnv({ env: { UPSTREAM_API_KEY: '' } });
  t.after(() => unconfigured.close());
  const registration = await unconfigured.registerDevice();

  const health = await unconfigured.request('/healthz');
  assert.equal(health.status, 200);
  assert.equal(health.json.upstream_configured, false);
  const chat = await unconfigured.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: {
      model: 'test-model',
      messages: [{ role: 'user', content: 'hello' }],
    },
  });
  assert.equal(chat.status, 503);
  assert.equal(chat.json.error.code, 'upstream_not_configured');
  assert.equal(unconfigured.upstream.requests.length, 0);
  const me = await unconfigured.request('/api/me', { token: registration.token });
  assert.equal(me.json.quota.used, 0);
});
