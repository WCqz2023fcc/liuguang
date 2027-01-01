import assert from 'node:assert/strict';
import test from 'node:test';

import {
  GITHUB_ACCESS_TOKEN,
  GITHUB_CLIENT_ID,
  createTestEnv,
} from './helpers.js';

const CHAT_BODY = {
  model: 'test-model',
  messages: [{ role: 'user', content: 'hello from oauth test' }],
};

async function startFlow(env, token) {
  const response = await env.request('/api/account/github/start', {
    method: 'POST',
    token,
  });
  assert.equal(response.status, 200);
  assert.equal(response.json.status, 'pending');
  return response.json;
}

async function poll(env, token, flowId) {
  return env.request('/api/account/github/poll', {
    method: 'POST',
    token,
    body: { flow_id: flowId },
  });
}

test('GitHub device flow binds an account, honors poll intervals, and never stores the access token', async (t) => {
  const env = await createTestEnv({ withGithub: true });
  t.after(() => env.close());
  const registration = await env.registerDevice();

  const flow = await startFlow(env, registration.token);
  assert.match(flow.flow_id, /^ghf_/);
  assert.match(flow.user_code, /^CODE-\d{4}$/);
  assert.equal(flow.interval, 5);
  assert.equal(flow.retry_after, 5);
  assert.equal(flow.expires_in, 900);
  assert.equal(flow.verification_uri, 'https://github.com/login/device');

  const deviceCodeRequest = env.githubMock.deviceCodeRequests[0];
  assert.equal(deviceCodeRequest.get('client_id'), GITHUB_CLIENT_ID);
  assert.equal(deviceCodeRequest.get('scope'), 'read:user');
  assert.equal(deviceCodeRequest.get('client_secret'), null);

  const pending = await poll(env, registration.token, flow.flow_id);
  assert.equal(pending.status, 200);
  assert.equal(pending.json.status, 'pending');
  assert.equal(pending.json.retry_after, 5);
  assert.equal(env.githubMock.tokenRequests.length, 1);
  const tokenRequest = env.githubMock.tokenRequests[0];
  assert.equal(tokenRequest.get('grant_type'), 'urn:ietf:params:oauth:grant-type:device_code');
  assert.equal(tokenRequest.get('client_secret'), null);

  const throttled = await poll(env, registration.token, flow.flow_id);
  assert.equal(throttled.status, 200);
  assert.equal(throttled.json.status, 'pending');
  assert.equal(throttled.json.retry_after, 5);
  assert.equal(env.githubMock.tokenRequests.length, 1);

  env.githubMock.authorizeAll();
  env.clock.advance(5000);
  const bound = await poll(env, registration.token, flow.flow_id);
  assert.equal(bound.status, 200);
  assert.equal(bound.json.status, 'bound');
  assert.deepEqual(bound.json.account, {
    bound: true,
    provider: 'github',
    login: 'octocat',
    max_devices: 2,
  });
  assert.equal(env.githubMock.tokenRequests.length, 2);
  assert.equal(env.githubMock.userRequests.length, 1);
  assert.match(env.githubMock.userRequests[0], /^Bearer gho_test_access_token_secret_/);

  const me = await env.request('/api/me', { token: registration.token });
  assert.equal(me.status, 200);
  assert.equal(me.json.account.bound, true);
  assert.equal(me.json.account.login, 'octocat');
  assert.equal(me.json.quota.mode, 'account');
  assert.equal(me.json.quota.primary_scope, 'account');
  assert.equal(me.json.quota.daily_limit, 300);
  assert.equal(me.json.quota.used, 0);
  // Effective remaining includes the per-device cap (200), even though the
  // headline primary quota is the account quota (300).
  assert.equal(me.json.quota.remaining, 200);
  assert.deepEqual(
    me.json.quota.limits.map((limit) => limit.scope),
    ['account', 'device', 'ip', 'global'],
  );

  const alreadyBound = await env.request('/api/account/github/start', {
    method: 'POST',
    token: registration.token,
  });
  assert.equal(alreadyBound.status, 409);
  assert.equal(alreadyBound.json.error.code, 'device_already_bound');

  const database = env.databaseBytes();
  const logs = env.logs.join('\n');
  assert.equal(database.includes(GITHUB_ACCESS_TOKEN), false);
  assert.equal(logs.includes(GITHUB_ACCESS_TOKEN), false);
  assert.equal(logs.includes(registration.token), false);
  assert.equal(logs.includes(flow.flow_id), false);

  // The flow is consumed once and cannot be replayed.
  const replay = await poll(env, registration.token, flow.flow_id);
  assert.equal(replay.status, 409);
  assert.equal(replay.json.error.code, 'device_already_bound');
});

test('account device limit is enforced, quota is shared across devices, and self unbind frees a slot', async (t) => {
  const env = await createTestEnv({
    withGithub: true,
    env: {
      QUOTA_DEVICE_DAILY_TOKENS: '50',
      QUOTA_ACCOUNT_DAILY_TOKENS: '20',
      ACCOUNT_MAX_DEVICES: '2',
    },
  });
  t.after(() => env.close());
  const firstDevice = await env.registerDevice();
  const secondDevice = await env.registerDevice();
  const thirdDevice = await env.registerDevice();

  for (const device of [firstDevice, secondDevice]) {
    const flow = await startFlow(env, device.token);
    env.githubMock.authorizeAll();
    const bound = await poll(env, device.token, flow.flow_id);
    assert.equal(bound.status, 200);
    assert.equal(bound.json.status, 'bound');
  }

  const thirdFlow = await startFlow(env, thirdDevice.token);
  env.githubMock.authorizeAll();
  const rejected = await poll(env, thirdDevice.token, thirdFlow.flow_id);
  assert.equal(rejected.status, 409);
  assert.equal(rejected.json.error.code, 'account_device_limit');
  const thirdMe = await env.request('/api/me', { token: thirdDevice.token });
  assert.equal(thirdMe.json.account.bound, false);

  const firstChat = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: firstDevice.token,
    body: CHAT_BODY,
  });
  assert.equal(firstChat.status, 200);
  const secondChat = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: secondDevice.token,
    body: CHAT_BODY,
  });
  assert.equal(secondChat.status, 200);
  const overAccountQuota = await env.request('/v1/chat/completions', {
    method: 'POST',
    token: secondDevice.token,
    body: CHAT_BODY,
  });
  assert.equal(overAccountQuota.status, 429);
  assert.equal(overAccountQuota.json.error.scope, 'account');
  assert.equal(overAccountQuota.json.error.quota.daily_limit, 20);
  assert.equal(
    overAccountQuota.json.error.quota.limits.find((limit) => limit.scope === 'account').used,
    20,
  );
  assert.equal(env.upstream.requests.length, 2);

  const firstMe = await env.request('/api/me', { token: firstDevice.token });
  assert.equal(firstMe.json.quota.primary_scope, 'account');
  assert.equal(firstMe.json.quota.used, 20);
  assert.equal(firstMe.json.quota.remaining, 0);
  assert.equal(
    firstMe.json.quota.limits.find((limit) => limit.scope === 'device').used,
    10,
  );

  const unbound = await env.request('/api/account/github', {
    method: 'DELETE',
    token: firstDevice.token,
  });
  assert.equal(unbound.status, 200);
  assert.equal(unbound.json.status, 'unbound');
  assert.equal(unbound.json.account.bound, false);
  const firstMeAfter = await env.request('/api/me', { token: firstDevice.token });
  assert.equal(firstMeAfter.json.account.bound, false);
  assert.equal(firstMeAfter.json.quota.mode, 'anonymous');

  const retryFlow = await startFlow(env, thirdDevice.token);
  env.githubMock.authorizeAll();
  const nowBound = await poll(env, thirdDevice.token, retryFlow.flow_id);
  assert.equal(nowBound.status, 200);
  assert.equal(nowBound.json.status, 'bound');
});

test('GitHub flows are bound to a device and expire using the injected clock', async (t) => {
  const env = await createTestEnv({ withGithub: true });
  t.after(() => env.close());
  const firstDevice = await env.registerDevice();
  const secondDevice = await env.registerDevice();

  const flow = await startFlow(env, firstDevice.token);
  const stolenPoll = await poll(env, secondDevice.token, flow.flow_id);
  assert.equal(stolenPoll.status, 404);
  assert.equal(stolenPoll.json.error.code, 'github_flow_not_found');
  assert.equal(env.githubMock.tokenRequests.length, 0);

  const missingFlowId = await env.request('/api/account/github/poll', {
    method: 'POST',
    token: firstDevice.token,
    body: {},
  });
  assert.equal(missingFlowId.status, 400);
  assert.equal(missingFlowId.json.error.code, 'invalid_flow_id');

  env.clock.advance(900 * 1000);
  const expired = await poll(env, firstDevice.token, flow.flow_id);
  assert.equal(expired.status, 410);
  assert.equal(expired.json.error.code, 'github_flow_expired');
});

test('GitHub endpoints report unavailable when GITHUB_CLIENT_ID is absent', async (t) => {
  const env = await createTestEnv();
  t.after(() => env.close());
  const registration = await env.registerDevice();

  const health = await env.request('/healthz');
  assert.equal(health.status, 200);
  assert.equal(health.json.github_configured, false);
  assert.equal(health.json.upstream_configured, true);

  const start = await env.request('/api/account/github/start', {
    method: 'POST',
    token: registration.token,
  });
  assert.equal(start.status, 503);
  assert.equal(start.json.error.code, 'github_not_configured');

  const unbind = await env.request('/api/account/github', {
    method: 'DELETE',
    token: registration.token,
  });
  assert.equal(unbind.status, 200);
  assert.equal(unbind.json.account.bound, false);
});
