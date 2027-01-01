import assert from 'node:assert/strict';
import test from 'node:test';

import { createTestEnv } from './helpers.js';

const CHAT_BODY = {
  model: 'test-model',
  messages: [{ role: 'user', content: 'hello from login test' }],
};

test('anonymous devices get login_required when the anonymous quota is disabled', async (t) => {
  const env = await createTestEnv({
    withGithub: true,
    env: { QUOTA_ANON_DEVICE_DAILY_TOKENS: '0' },
  });
  t.after(() => env.close());
  const registration = await env.registerDevice();

  const me = await env.request('/api/me', { token: registration.token });
  assert.equal(me.status, 200);
  assert.equal(me.json.account.bound, false);
  assert.equal(me.json.quota.mode, 'anonymous');

  // Registration and the model list keep working without a bound account.
  const models = await env.request('/v1/models', { token: registration.token });
  assert.equal(models.status, 200);

  const blocked = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: CHAT_BODY,
  });
  assert.equal(blocked.status, 403);
  assert.equal(blocked.json.error.code, 'login_required');
  assert.equal(blocked.json.error.type, 'authentication_error');
  assert.equal(
    blocked.json.error.message,
    '每日使用需先登录 GitHub，或联系作者开号',
  );
  assert.equal(blocked.headers.get('www-authenticate'), null);
  assert.equal(env.upstream.requests.length, 0);

  // Binding the device to GitHub unlocks chat and switches to account quota.
  const flow = await env.request('/api/account/github/start', {
    method: 'POST',
    token: registration.token,
  });
  assert.equal(flow.status, 200);
  assert.equal(flow.json.status, 'pending');
  env.githubMock.authorizeAll();
  env.clock.advance(5000);
  const bound = await env.request('/api/account/github/poll', {
    method: 'POST',
    token: registration.token,
    body: { flow_id: flow.json.flow_id },
  });
  assert.equal(bound.status, 200);
  assert.equal(bound.json.status, 'bound');

  const allowed = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: CHAT_BODY,
  });
  assert.equal(allowed.status, 200);
  assert.equal(env.upstream.requests.length, 1);

  const boundMe = await env.request('/api/me', { token: registration.token });
  assert.equal(boundMe.json.account.bound, true);
  assert.equal(boundMe.json.account.login, 'octocat');
  assert.equal(boundMe.json.quota.mode, 'account');
  assert.equal(boundMe.json.quota.used, 10);
  assert.equal(boundMe.json.quota.remaining, 190);

  // Unbinding returns the device to the login-required gate.
  const unbound = await env.request('/api/account/github', {
    method: 'DELETE',
    token: registration.token,
  });
  assert.equal(unbound.status, 200);
  assert.equal(unbound.json.account.bound, false);

  const blockedAgain = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: CHAT_BODY,
  });
  assert.equal(blockedAgain.status, 403);
  assert.equal(blockedAgain.json.error.code, 'login_required');
  assert.equal(env.upstream.requests.length, 1);
});

test('anonymous devices keep the quota error when the anonymous quota is positive', async (t) => {
  const env = await createTestEnv({
    env: {
      QUOTA_ANON_DEVICE_DAILY_TOKENS: '10',
      QUOTA_IP_DAILY_TOKENS: '1000',
      QUOTA_GLOBAL_DAILY_TOKENS: '1000',
    },
  });
  t.after(() => env.close());
  const registration = await env.registerDevice();

  const first = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: CHAT_BODY,
  });
  assert.equal(first.status, 200);

  const limited = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: registration.token,
    body: CHAT_BODY,
  });
  assert.equal(limited.status, 429);
  assert.equal(limited.json.error.code, 'daily_quota_exceeded');
  assert.equal(limited.json.error.scope, 'device');
});
