import assert from 'node:assert/strict';
import test from 'node:test';

import {
  CONTENT_MARKER,
  UPSTREAM_KEY,
  createTestEnv,
  defaultUpstreamHandler,
  makeClock,
} from './helpers.js';

function parsedLogs(env) {
  return env.logs.map((line) => JSON.parse(line));
}

test('device registration, bearer auth, /api/me and fixed model list', async (t) => {
  const env = await createTestEnv();
  t.after(() => env.close());

  const registration = await env.registerDevice();
  assert.match(registration.device_id, /^dev_/);
  assert.match(registration.token, /^lgd_/);
  assert.equal(registration.token_type, 'Bearer');

  const me = await env.request('/api/me', { token: registration.token });
  assert.equal(me.status, 200);
  assert.equal(me.json.device_id, registration.device_id);
  assert.deepEqual(me.json.account, {
    bound: false,
    provider: null,
    login: null,
    max_devices: 2,
  });
  assert.equal(me.json.quota.mode, 'anonymous');
  assert.equal(me.json.quota.primary_scope, 'device');
  assert.equal(me.json.quota.day, '2026-12-27');
  assert.equal(me.json.quota.timezone, 'Asia/Shanghai');
  assert.equal(me.json.quota.resets_at, '2026-12-27T16:00:00.000Z');
  assert.equal(me.json.quota.daily_limit, 100);
  assert.equal(me.json.quota.used, 0);
  assert.equal(me.json.quota.remaining, 100);
  assert.deepEqual(
    me.json.quota.limits.map((limit) => limit.scope),
    ['device', 'ip', 'global'],
  );

  const noToken = await env.request('/api/me');
  assert.equal(noToken.status, 401);
  assert.equal(noToken.json.error.code, 'invalid_api_key');
  assert.equal(noToken.headers.get('www-authenticate'), 'Bearer');

  const badToken = await env.request('/api/me', { token: 'lgd_not-a-real-token' });
  assert.equal(badToken.status, 401);
  assert.equal(badToken.json.error.code, 'invalid_api_key');

  const noAuthModels = await env.request('/v1/models');
  assert.equal(noAuthModels.status, 401);

  const models = await env.request('/v1/models', { token: registration.token });
  assert.equal(models.status, 200);
  assert.equal(models.json.object, 'list');
  assert.deepEqual(models.json.data, [
    {
      id: 'test-model',
      object: 'model',
      created: Math.floor(env.clock.now().getTime() / 1000),
      owned_by: 'liuguang',
    },
  ]);

  const wrongMethod = await env.request('/api/me', {
    method: 'POST',
    token: registration.token,
  });
  assert.equal(wrongMethod.status, 405);
  assert.equal(wrongMethod.headers.get('allow'), 'GET');

  const missing = await env.request('/api/not-a-route');
  assert.equal(missing.status, 404);
  assert.equal(missing.json.error.code, 'not_found');
});

test('non-stream chat forwards the request, bills upstream usage, returns 429 over quota and resets next day', async (t) => {
  const clock = makeClock('2026-12-27T15:30:00.000Z');
  const env = await createTestEnv({
    clock,
    env: {
      QUOTA_ANON_DEVICE_DAILY_TOKENS: '20',
      QUOTA_IP_DAILY_TOKENS: '1000',
      QUOTA_GLOBAL_DAILY_TOKENS: '1000',
    },
  });
  t.after(() => env.close());

  const registration = await env.registerDevice();
  const chatBody = {
    model: 'test-model',
    messages: [{ role: 'user', content: CONTENT_MARKER }],
    temperature: 0.2,
    stream: false,
  };

  const first = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: chatBody,
  });
  assert.equal(first.status, 200);
  assert.equal(first.json.choices[0].message.content.includes(CONTENT_MARKER), true);
  assert.equal(env.upstream.requests.length, 1);
  const forwarded = env.upstream.requests[0];
  assert.equal(forwarded.method, 'POST');
  assert.equal(forwarded.url, '/v1/chat/completions');
  assert.equal(forwarded.headers.authorization, `Bearer ${UPSTREAM_KEY}`);
  assert.equal(forwarded.headers.authorization.includes(registration.token), false);
  assert.equal(forwarded.raw, JSON.stringify(chatBody));
  assert.deepEqual(forwarded.json, chatBody);

  let me = await env.request('/api/me', { token: registration.token });
  assert.equal(me.json.quota.used, 10);
  assert.equal(me.json.quota.remaining, 10);

  const second = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: chatBody,
  });
  assert.equal(second.status, 200);

  me = await env.request('/api/me', { token: registration.token });
  assert.equal(me.json.quota.used, 20);
  assert.equal(me.json.quota.remaining, 0);

  const limited = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: chatBody,
  });
  assert.equal(limited.status, 429);
  assert.equal(limited.json.error.code, 'daily_quota_exceeded');
  assert.equal(limited.json.error.type, 'insufficient_quota');
  assert.equal(limited.json.error.scope, 'device');
  assert.match(limited.json.error.message, /设备额度/);
  assert.equal(limited.json.error.quota.daily_limit, 20);
  assert.equal(limited.json.error.quota.limits[0].remaining, 0);
  assert.equal(Number(limited.headers.get('retry-after')), 1800);
  assert.equal(env.upstream.requests.length, 2);

  clock.set('2026-12-27T16:00:01.000Z');
  me = await env.request('/api/me', { token: registration.token });
  assert.equal(me.json.quota.day, '2026-12-28');
  assert.equal(me.json.quota.used, 0);
  assert.equal(me.json.quota.remaining, 20);
  assert.equal(me.json.quota.resets_at, '2026-12-28T16:00:00.000Z');

  const nextDay = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: chatBody,
  });
  assert.equal(nextDay.status, 200);
  assert.equal(env.upstream.requests.length, 3);
});

test('SSE is forwarded byte-for-byte, include_usage is forced, and upstream usage is billed', async (t) => {
  const sse =
    'data: {"id":"chunk-1","choices":[{"delta":{"role":"assistant","content":"你"}}]}\n\n' +
    'data: {"id":"chunk-2","choices":[{"delta":{"content":"好"}}]}\n\n' +
    'data: {"id":"chunk-3","choices":[],"usage":{"prompt_tokens":7,"completion_tokens":5,"total_tokens":12}}\n\n' +
    'data: [DONE]\n\n';
  const upstreamHandler = async ({ json }, res) => {
    if (json?.stream !== true) {
      defaultUpstreamHandler({ json }, res);
      return;
    }
    res.writeHead(200, { 'Content-Type': 'text/event-stream; charset=utf-8' });
    // Deliberately split in the middle of SSE lines to exercise the meter's
    // cross-chunk buffering while still requiring byte-identical forwarding.
    res.write(sse.slice(0, 23));
    res.write(sse.slice(23, 91));
    res.write(sse.slice(91));
    res.end();
  };
  const env = await createTestEnv({ upstreamHandler });
  t.after(() => env.close());
  const registration = await env.registerDevice();
  const clientBody = {
    model: 'test-model',
    messages: [{ role: 'user', content: CONTENT_MARKER }],
    stream: true,
    stream_options: { include_usage: false, extra: 'keep-me' },
  };

  const response = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: clientBody,
  });
  assert.equal(response.status, 200);
  assert.equal(response.headers.get('content-type'), 'text/event-stream; charset=utf-8');
  assert.equal(response.headers.get('cache-control'), 'no-cache, no-transform');
  assert.equal(response.headers.get('x-accel-buffering'), 'no');
  assert.equal(response.text, sse);

  assert.equal(env.upstream.requests.length, 1);
  assert.deepEqual(env.upstream.requests[0].json, {
    ...clientBody,
    stream_options: { include_usage: true, extra: 'keep-me' },
  });

  const me = await env.request('/api/me', { token: registration.token });
  assert.equal(me.json.quota.used, 12);
  const completed = parsedLogs(env).find((entry) => entry.msg === 'chat_completed');
  assert.equal(completed.stream, true);
  assert.equal(completed.usage_tokens, 12);
  assert.equal(completed.metering, 'usage');
});

test('per-IP quota applies across devices and rejects streaming requests before contacting upstream', async (t) => {
  const env = await createTestEnv({
    env: {
      QUOTA_ANON_DEVICE_DAILY_TOKENS: '100',
      QUOTA_IP_DAILY_TOKENS: '10',
      QUOTA_GLOBAL_DAILY_TOKENS: '1000',
    },
  });
  t.after(() => env.close());
  const firstDevice = await env.registerDevice();
  const secondDevice = await env.registerDevice();
  const chatBody = {
    model: 'test-model',
    messages: [{ role: 'user', content: 'hello' }],
  };

  const first = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: firstDevice.token,
    body: chatBody,
  });
  assert.equal(first.status, 200);
  assert.equal(env.upstream.requests.length, 1);

  const blocked = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: secondDevice.token,
    body: { ...chatBody, stream: true },
  });
  assert.equal(blocked.status, 429);
  assert.match(blocked.headers.get('content-type'), /^application\/json/);
  assert.equal(blocked.json.error.code, 'daily_quota_exceeded');
  assert.equal(blocked.json.error.scope, 'ip');
  const ipLimit = blocked.json.error.quota.limits.find((limit) => limit.scope === 'ip');
  assert.equal(ipLimit.limit, 10);
  assert.equal(ipLimit.used, 10);
  assert.equal(ipLimit.remaining, 0);
  assert.equal(env.upstream.requests.length, 1);

  const me = await env.request('/api/me', { token: secondDevice.token });
  assert.equal(me.json.quota.day, '2026-12-27');
  assert.equal(me.json.quota.used, 0);
  assert.equal(me.json.quota.remaining, 0);
  assert.equal(me.json.quota.limits[0].remaining, 100);
});

test('global daily cap stops every device', async (t) => {
  const env = await createTestEnv({
    env: {
      QUOTA_ANON_DEVICE_DAILY_TOKENS: '100',
      QUOTA_IP_DAILY_TOKENS: '1000',
      QUOTA_GLOBAL_DAILY_TOKENS: '10',
    },
  });
  t.after(() => env.close());
  const firstDevice = await env.registerDevice();
  const secondDevice = await env.registerDevice();
  const chatBody = {
    model: 'test-model',
    messages: [{ role: 'user', content: 'hello' }],
  };

  const first = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: firstDevice.token,
    body: chatBody,
  });
  assert.equal(first.status, 200);

  const blocked = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: secondDevice.token,
    body: chatBody,
  });
  assert.equal(blocked.status, 429);
  assert.equal(blocked.json.error.scope, 'global');
  const globalLimit = blocked.json.error.quota.limits.find((limit) => limit.scope === 'global');
  assert.equal(globalLimit.limit, 10);
  assert.equal(globalLimit.used, 10);
  assert.equal(globalLimit.remaining, 0);
  assert.equal(env.upstream.requests.length, 1);
});

test('providers without usage are billed with a logged fallback estimate', async (t) => {
  const upstreamHandler = async ({ json }, res) => {
    if (json?.stream) {
      res.writeHead(200, { 'Content-Type': 'text/event-stream' });
      res.write('data: {"choices":[{"delta":{"content":"fallback text"}}]}\n\n');
      res.end('data: [DONE]\n\n');
      return;
    }
    res.writeHead(200, { 'Content-Type': 'application/json' });
    res.end(
      JSON.stringify({
        id: 'no-usage',
        choices: [
          {
            index: 0,
            message: { role: 'assistant', content: `fallback answer ${CONTENT_MARKER}` },
            finish_reason: 'stop',
          },
        ],
      }),
    );
  };
  const env = await createTestEnv({
    upstreamHandler,
    env: { QUOTA_ANON_DEVICE_DAILY_TOKENS: '1000' },
  });
  t.after(() => env.close());
  const registration = await env.registerDevice();

  const response = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: {
      model: 'test-model',
      messages: [{ role: 'user', content: 'hello' }],
      stream: false,
    },
  });
  assert.equal(response.status, 200);
  const me = await env.request('/api/me', { token: registration.token });
  assert.ok(me.json.quota.used > 0);
  const completed = parsedLogs(env).find((entry) => entry.msg === 'chat_completed');
  assert.equal(completed.metering, 'estimated');
  assert.equal(completed.usage_tokens, me.json.quota.used);

  const streamed = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: {
      model: 'test-model',
      messages: [{ role: 'user', content: 'hello' }],
      stream: true,
    },
  });
  assert.equal(streamed.status, 200);
  assert.equal(streamed.text.includes('[DONE]'), true);
  const after = await env.request('/api/me', { token: registration.token });
  assert.ok(after.json.quota.used > me.json.quota.used);
});

test('invalid chat requests and oversized bodies are rejected without billing', async (t) => {
  const env = await createTestEnv({ env: { REQUEST_MAX_BYTES: '1024' } });
  t.after(() => env.close());
  const registration = await env.registerDevice();

  const missingModel = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: { messages: [{ role: 'user', content: 'hello' }] },
  });
  assert.equal(missingModel.status, 400);
  assert.equal(missingModel.json.error.code, 'invalid_model');

  const unknownModel = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: { model: 'not-allowed', messages: [{ role: 'user', content: 'hello' }] },
  });
  assert.equal(unknownModel.status, 404);
  assert.equal(unknownModel.json.error.code, 'model_not_found');
  assert.deepEqual(unknownModel.json.error.available_models, ['test-model']);

  const badStream = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: { model: 'test-model', messages: [], stream: 'yes' },
  });
  assert.equal(badStream.status, 400);
  assert.equal(badStream.json.error.code, 'invalid_stream');

  const malformed = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: '{not json',
  });
  assert.equal(malformed.status, 400);
  assert.equal(malformed.json.error.code, 'invalid_json');

  const tooLarge = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: {
      model: 'test-model',
      messages: [{ role: 'user', content: 'x'.repeat(2000) }],
    },
  });
  assert.equal(tooLarge.status, 413);
  assert.equal(tooLarge.json.error.code, 'request_too_large');

  assert.equal(env.upstream.requests.length, 0);
  const me = await env.request('/api/me', { token: registration.token });
  assert.equal(me.json.quota.used, 0);
});

test('per-IP registration limit is enforced and resets with the quota day', async (t) => {
  const env = await createTestEnv({ env: { QUOTA_REGISTER_IP_DAILY: '1' } });
  t.after(() => env.close());

  const first = await env.registerDevice();
  assert.match(first.token, /^lgd_/);
  const second = await env.request('/api/device/register', { method: 'POST' });
  assert.equal(second.status, 429);
  assert.equal(second.json.error.code, 'registration_limit_exceeded');
  assert.equal(second.json.error.limit, 1);
  assert.equal(second.json.error.remaining, 0);
  assert.ok(Number(second.headers.get('retry-after')) > 0);

  env.clock.set('2026-12-28T02:00:00.000Z');
  const nextDay = await env.registerDevice();
  assert.match(nextDay.token, /^lgd_/);
});
