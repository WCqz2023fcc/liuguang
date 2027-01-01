import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import test from 'node:test';

import { createTestEnv } from './helpers.js';

const RECIPE_SHA = '0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef';

function makeRecipe(overrides = {}) {
  return {
    version: 1,
    id: 'recipe-20261227-000000-123',
    name: 'K40 boot 替换',
    note: '先备份再刷入非当前槽',
    device: { model: 'Redmi K40', codename: 'alioth', build: '' },
    files: [{ path: '/home/user/boot.img', sha256: RECIPE_SHA }],
    steps: [
      { tool: 'liuguang_backup', arguments: { partition: 'boot' }, note: '' },
      {
        tool: 'liuguang_flash',
        arguments: { partition: 'boot_a', image: '/home/user/boot.img' },
        note: '',
      },
      { tool: 'liuguang_reboot', arguments: { target: 'system' }, note: '' },
    ],
    ...overrides,
  };
}

const DIAGNOSTIC_ZIP = Buffer.concat([
  Buffer.from([0x50, 0x4b, 0x03, 0x04]),
  Buffer.from('liuguang-diagnostics-test-payload-0123456789'),
]);

const LARGE_DIAGNOSTIC_ZIP = Buffer.concat([
  Buffer.from([0x50, 0x4b, 0x03, 0x04]),
  Buffer.alloc(4096, 0x41),
]);

function sha256(buffer) {
  return createHash('sha256').update(buffer).digest('hex');
}

async function bindDevice(env, token) {
  const flow = await env.request('/api/account/github/start', {
    method: 'POST',
    token,
  });
  assert.equal(flow.status, 200, flow.text);
  env.githubMock.authorizeAll();
  env.clock.advance(5000);
  const bound = await env.request('/api/account/github/poll', {
    method: 'POST',
    token,
    body: { flow_id: flow.json.flow_id },
  });
  assert.equal(bound.status, 200, bound.text);
  assert.equal(bound.json.status, 'bound');
  return bound;
}

async function registerBoundDevice(env) {
  const registration = await env.registerDevice();
  await bindDevice(env, registration.token);
  return registration;
}

test('recipe and diagnostics upload/delete require a bound GitHub account; fetch by code is public', async (t) => {
  const env = await createTestEnv({ withGithub: true });
  t.after(() => env.close());
  const device = await env.registerDevice();

  const noToken = await env.request('/api/recipes', {
    method: 'POST',
    body: makeRecipe(),
  });
  assert.equal(noToken.status, 401);
  assert.equal(noToken.json.error.code, 'invalid_api_key');

  const unboundUpload = await env.request('/api/recipes', {
    method: 'POST',
    token: device.token,
    body: makeRecipe(),
  });
  assert.equal(unboundUpload.status, 403);
  assert.equal(unboundUpload.json.error.code, 'login_required');
  assert.equal(unboundUpload.json.error.type, 'authentication_error');

  const unboundDiagnostic = await env.request('/api/diagnostics', {
    method: 'POST',
    token: device.token,
    body: DIAGNOSTIC_ZIP,
    headers: { 'Content-Type': 'application/zip' },
  });
  assert.equal(unboundDiagnostic.status, 403);
  assert.equal(unboundDiagnostic.json.error.code, 'login_required');

  const unboundDelete = await env.request('/api/recipes/rc_AAAAAAAAAAAAAAAAAAAAAA', {
    method: 'DELETE',
    token: device.token,
  });
  assert.equal(unboundDelete.status, 403);
  assert.equal(unboundDelete.json.error.code, 'login_required');

  // Listing does not require binding, but an unbound device has no shares.
  const listUnbound = await env.request('/api/recipes', { token: device.token });
  assert.equal(listUnbound.status, 200);
  assert.deepEqual(listUnbound.json.items, []);

  await bindDevice(env, device.token);

  const uploaded = await env.request('/api/recipes', {
    method: 'POST',
    token: device.token,
    body: makeRecipe(),
  });
  assert.equal(uploaded.status, 201, uploaded.text);
  const code = uploaded.json.share_code;
  assert.match(code, /^rc_[A-Za-z0-9_-]{22}$/);

  const fetched = await env.request(`/api/recipes/${code}`);
  assert.equal(fetched.status, 200, fetched.text);
  assert.deepEqual(fetched.json.recipe, makeRecipe());

  const diagnostic = await env.request('/api/diagnostics', {
    method: 'POST',
    token: device.token,
    body: DIAGNOSTIC_ZIP,
    headers: { 'Content-Type': 'application/zip' },
  });
  assert.equal(diagnostic.status, 201, diagnostic.text);
  const receipt = diagnostic.json.receipt_code;
  assert.match(receipt, /^dg_[A-Za-z0-9_-]{22}$/);

  const downloaded = await env.request(`/api/diagnostics/${receipt}`);
  assert.equal(downloaded.status, 200);
  assert.deepEqual(downloaded.buffer, DIAGNOSTIC_ZIP);
});

test('recipes can be uploaded, listed, fetched by code, and deleted only by their owner', async (t) => {
  const env = await createTestEnv({ withGithub: true });
  t.after(() => env.close());
  const device = await registerBoundDevice(env);
  const recipe = makeRecipe();

  const uploaded = await env.request('/api/recipes', {
    method: 'POST',
    token: device.token,
    body: recipe,
  });
  assert.equal(uploaded.status, 201, uploaded.text);
  const code = uploaded.json.share_code;
  assert.equal(uploaded.json.name, recipe.name);
  assert.equal(uploaded.json.recipe_id, recipe.id);
  assert.equal(uploaded.json.size_bytes, Buffer.byteLength(JSON.stringify(recipe)));
  const createdAt = Date.parse(uploaded.json.created_at);
  const expiresAt = Date.parse(uploaded.json.expires_at);
  assert.equal(expiresAt - createdAt, 30 * 24 * 60 * 60 * 1000);

  const list = await env.request('/api/recipes', { token: device.token });
  assert.equal(list.status, 200);
  assert.equal(list.json.limit, 100);
  assert.equal(list.json.max_upload_bytes, 262144);
  assert.equal(list.json.items.length, 1);
  assert.deepEqual(list.json.items[0], {
    share_code: code,
    name: recipe.name,
    recipe_id: recipe.id,
    created_at: uploaded.json.created_at,
    expires_at: uploaded.json.expires_at,
    size_bytes: uploaded.json.size_bytes,
    fetch_count: 0,
    last_fetched_at: null,
  });

  for (let i = 0; i < 2; i += 1) {
    const fetched = await env.request(`/api/recipes/${code}`);
    assert.equal(fetched.status, 200, fetched.text);
    assert.deepEqual(fetched.json.recipe, recipe);
    assert.equal(fetched.json.share_code, code);
    assert.equal(fetched.json.name, recipe.name);
    assert.equal(fetched.json.recipe_id, recipe.id);
  }

  const listAfterFetch = await env.request('/api/recipes', { token: device.token });
  assert.equal(listAfterFetch.json.items[0].fetch_count, 2);
  assert.ok(listAfterFetch.json.items[0].last_fetched_at);

  const unknown = await env.request('/api/recipes/rc_AAAAAAAAAAAAAAAAAAAAAA');
  assert.equal(unknown.status, 404);
  assert.equal(unknown.json.error.code, 'recipe_not_found');

  const malformed = await env.request('/api/recipes/not-a-share-code');
  assert.equal(malformed.status, 404);
  assert.equal(malformed.json.error.code, 'recipe_not_found');

  const badMethod = await env.request(`/api/recipes/${code}`, { method: 'PUT' });
  assert.equal(badMethod.status, 405);
  assert.equal(badMethod.json.error.code, 'method_not_allowed');
  assert.match(badMethod.headers.get('allow'), /GET/);
  assert.match(badMethod.headers.get('allow'), /DELETE/);

  // A different GitHub account cannot see or delete someone else's recipe.
  env.githubMock.setUser({ id: 987654, login: 'someone-else' });
  const other = await registerBoundDevice(env);
  const otherList = await env.request('/api/recipes', { token: other.token });
  assert.equal(otherList.status, 200);
  assert.deepEqual(otherList.json.items, []);
  const foreignDelete = await env.request(`/api/recipes/${code}`, {
    method: 'DELETE',
    token: other.token,
  });
  assert.equal(foreignDelete.status, 403);
  assert.equal(foreignDelete.json.error.code, 'not_owner');
  assert.equal(foreignDelete.json.error.type, 'permission_error');

  const deleted = await env.request(`/api/recipes/${code}`, {
    method: 'DELETE',
    token: device.token,
  });
  assert.equal(deleted.status, 200, deleted.text);
  assert.equal(deleted.json.deleted, true);
  assert.equal(deleted.json.share_code, code);
  assert.ok(deleted.json.deleted_at);

  const gone = await env.request(`/api/recipes/${code}`);
  assert.equal(gone.status, 404);
  assert.equal(gone.json.error.code, 'recipe_not_found');
  const missingDelete = await env.request(`/api/recipes/${code}`, {
    method: 'DELETE',
    token: device.token,
  });
  assert.equal(missingDelete.status, 404);
  assert.equal(missingDelete.json.error.code, 'recipe_not_found');
  const emptyList = await env.request('/api/recipes', { token: device.token });
  assert.deepEqual(emptyList.json.items, []);
});

test('recipe uploads are validated and oversized bodies are rejected', async (t) => {
  const env = await createTestEnv({
    withGithub: true,
    env: { SHARE_RECIPE_MAX_BYTES: '2048' },
  });
  t.after(() => env.close());
  const device = await registerBoundDevice(env);

  const upload = (body) =>
    env.request('/api/recipes', { method: 'POST', token: device.token, body });

  const invalidJson = await upload('{not json');
  assert.equal(invalidJson.status, 400);
  assert.equal(invalidJson.json.error.code, 'invalid_json');

  const badVersion = await upload(makeRecipe({ version: 2 }));
  assert.equal(badVersion.status, 400);
  assert.equal(badVersion.json.error.code, 'invalid_recipe');

  const emptySteps = await upload(makeRecipe({ steps: [] }));
  assert.equal(emptySteps.status, 400);
  assert.equal(emptySteps.json.error.code, 'invalid_recipe');

  const disallowedTool = await upload(
    makeRecipe({ steps: [{ tool: 'bash', arguments: { command: 'id' } }] }),
  );
  assert.equal(disallowedTool.status, 400);
  assert.equal(disallowedTool.json.error.code, 'invalid_recipe');

  const badArguments = await upload(
    makeRecipe({ steps: [{ tool: 'liuguang_reboot', arguments: 'system' }] }),
  );
  assert.equal(badArguments.status, 400);
  assert.equal(badArguments.json.error.code, 'invalid_recipe');

  const newlineName = await upload(makeRecipe({ name: 'bad\nname' }));
  assert.equal(newlineName.status, 400);
  assert.equal(newlineName.json.error.code, 'invalid_recipe');

  const emptyName = await upload(makeRecipe({ name: '   ' }));
  assert.equal(emptyName.status, 400);
  assert.equal(emptyName.json.error.code, 'invalid_recipe');

  const longName = await upload(makeRecipe({ name: 'x'.repeat(201) }));
  assert.equal(longName.status, 400);
  assert.equal(longName.json.error.code, 'invalid_recipe');

  const badFile = await upload(
    makeRecipe({ files: [{ path: '/home/user/boot.img', sha256: 'abc' }] }),
  );
  assert.equal(badFile.status, 400);
  assert.equal(badFile.json.error.code, 'invalid_recipe');

  const badId = await upload(makeRecipe({ id: '../escape' }));
  assert.equal(badId.status, 400);
  assert.equal(badId.json.error.code, 'invalid_recipe');

  const tooLarge = await upload(makeRecipe({ note: 'x'.repeat(4096) }));
  assert.equal(tooLarge.status, 413);
  assert.equal(tooLarge.json.error.code, 'request_too_large');

  const list = await env.request('/api/recipes', { token: device.token });
  assert.deepEqual(list.json.items, []);

  const valid = await upload(makeRecipe({ note: 'x'.repeat(512) }));
  assert.equal(valid.status, 201, valid.text);
});

test('diagnostics are stored as raw ZIP, returned byte-for-byte, and reject non-ZIP or oversized uploads', async (t) => {
  const env = await createTestEnv({
    withGithub: true,
    env: { SHARE_DIAGNOSTICS_MAX_BYTES: '2048' },
  });
  t.after(() => env.close());
  const device = await registerBoundDevice(env);

  const uploaded = await env.request('/api/diagnostics', {
    method: 'POST',
    token: device.token,
    body: DIAGNOSTIC_ZIP,
    headers: { 'Content-Type': 'application/zip' },
  });
  assert.equal(uploaded.status, 201, uploaded.text);
  const receipt = uploaded.json.receipt_code;
  assert.match(receipt, /^dg_[A-Za-z0-9_-]{22}$/);
  assert.equal(uploaded.json.size_bytes, DIAGNOSTIC_ZIP.length);
  assert.equal(uploaded.json.sha256, sha256(DIAGNOSTIC_ZIP));
  assert.equal(
    Date.parse(uploaded.json.expires_at) - Date.parse(uploaded.json.created_at),
    7 * 24 * 60 * 60 * 1000,
  );

  for (let i = 0; i < 2; i += 1) {
    const fetched = await env.request(`/api/diagnostics/${receipt}`);
    assert.equal(fetched.status, 200, fetched.text);
    assert.equal(fetched.headers.get('content-type'), 'application/zip');
    assert.equal(
      fetched.headers.get('content-disposition'),
      `attachment; filename="liuguang-diagnostics-${receipt}.zip"`,
    );
    assert.equal(fetched.headers.get('cache-control'), 'no-store');
    assert.equal(fetched.headers.get('x-content-type-options'), 'nosniff');
    assert.equal(fetched.headers.get('content-length'), String(DIAGNOSTIC_ZIP.length));
    assert.deepEqual(fetched.buffer, DIAGNOSTIC_ZIP);
  }

  const unknown = await env.request('/api/diagnostics/dg_AAAAAAAAAAAAAAAAAAAAAA');
  assert.equal(unknown.status, 404);
  assert.equal(unknown.json.error.code, 'diagnostic_not_found');

  const malformed = await env.request('/api/diagnostics/not-a-receipt');
  assert.equal(malformed.status, 404);
  assert.equal(malformed.json.error.code, 'diagnostic_not_found');

  const notZip = await env.request('/api/diagnostics', {
    method: 'POST',
    token: device.token,
    body: JSON.stringify({ hello: 'world' }),
    headers: { 'Content-Type': 'application/zip' },
  });
  assert.equal(notZip.status, 400);
  assert.equal(notZip.json.error.code, 'invalid_zip');

  const empty = await env.request('/api/diagnostics', {
    method: 'POST',
    token: device.token,
    body: '',
    headers: { 'Content-Type': 'application/zip' },
  });
  assert.equal(empty.status, 400);
  assert.equal(empty.json.error.code, 'invalid_zip');

  const tooLarge = await env.request('/api/diagnostics', {
    method: 'POST',
    token: device.token,
    body: LARGE_DIAGNOSTIC_ZIP,
    headers: { 'Content-Type': 'application/zip' },
  });
  assert.equal(tooLarge.status, 413);
  assert.equal(tooLarge.json.error.code, 'request_too_large');

  const badMethod = await env.request('/api/diagnostics', { method: 'GET' });
  assert.equal(badMethod.status, 405);
  assert.equal(badMethod.json.error.code, 'method_not_allowed');
});

test('daily upload and fetch limits return 429 with scope and reset when the day rolls over', async (t) => {
  const env = await createTestEnv({
    withGithub: true,
    env: {
      SHARE_RECIPE_UPLOADS_PER_DEVICE_DAILY: '1',
      SHARE_RECIPE_FETCHES_PER_IP_DAILY: '1',
      SHARE_DIAGNOSTICS_PER_ACCOUNT: '10',
    },
  });
  t.after(() => env.close());
  const device = await registerBoundDevice(env);

  const first = await env.request('/api/recipes', {
    method: 'POST',
    token: device.token,
    body: makeRecipe(),
  });
  assert.equal(first.status, 201, first.text);

  const second = await env.request('/api/recipes', {
    method: 'POST',
    token: device.token,
    body: makeRecipe(),
  });
  assert.equal(second.status, 429);
  assert.equal(second.json.error.code, 'share_rate_limit_exceeded');
  assert.equal(second.json.error.scope, 'recipe_upload');
  assert.equal(second.json.error.limit, 1);
  assert.equal(second.json.error.used, 1);
  assert.equal(second.json.error.remaining, 0);
  assert.ok(second.json.error.resets_at);
  assert.ok(Number(second.headers.get('retry-after')) > 0);

  const code = first.json.share_code;
  const fetched = await env.request(`/api/recipes/${code}`);
  assert.equal(fetched.status, 200, fetched.text);
  const fetchLimited = await env.request(`/api/recipes/${code}`);
  assert.equal(fetchLimited.status, 429);
  assert.equal(fetchLimited.json.error.code, 'share_rate_limit_exceeded');
  assert.equal(fetchLimited.json.error.scope, 'recipe_fetch');
  assert.equal(fetchLimited.json.error.limit, 1);
  assert.ok(Number(fetchLimited.headers.get('retry-after')) > 0);

  env.clock.set('2026-12-28T02:00:00.000Z');
  const nextDayUpload = await env.request('/api/recipes', {
    method: 'POST',
    token: device.token,
    body: makeRecipe(),
  });
  assert.equal(nextDayUpload.status, 201, nextDayUpload.text);
  const nextDayFetch = await env.request(`/api/recipes/${code}`);
  assert.equal(nextDayFetch.status, 200, nextDayFetch.text);
});

test('diagnostics upload and fetch limits are enforced', async (t) => {
  const env = await createTestEnv({
    withGithub: true,
    env: {
      SHARE_DIAGNOSTIC_UPLOADS_PER_DEVICE_DAILY: '1',
      SHARE_DIAGNOSTIC_FETCHES_PER_IP_DAILY: '2',
      SHARE_DIAGNOSTICS_PER_ACCOUNT: '10',
    },
  });
  t.after(() => env.close());
  const device = await registerBoundDevice(env);
  const upload = () =>
    env.request('/api/diagnostics', {
      method: 'POST',
      token: device.token,
      body: DIAGNOSTIC_ZIP,
      headers: { 'Content-Type': 'application/zip' },
    });

  const first = await upload();
  assert.equal(first.status, 201, first.text);
  const second = await upload();
  assert.equal(second.status, 429);
  assert.equal(second.json.error.code, 'share_rate_limit_exceeded');
  assert.equal(second.json.error.scope, 'diagnostic_upload');
  assert.equal(second.json.error.limit, 1);

  const receipt = first.json.receipt_code;
  for (let i = 0; i < 2; i += 1) {
    const fetched = await env.request(`/api/diagnostics/${receipt}`);
    assert.equal(fetched.status, 200);
  }
  const fetchLimited = await env.request(`/api/diagnostics/${receipt}`);
  assert.equal(fetchLimited.status, 429);
  assert.equal(fetchLimited.json.error.code, 'share_rate_limit_exceeded');
  assert.equal(fetchLimited.json.error.scope, 'diagnostic_fetch');
  assert.equal(fetchLimited.json.error.limit, 2);
  assert.ok(Number(fetchLimited.headers.get('retry-after')) > 0);
});

test('active share caps per account are enforced and deleting a recipe frees a slot', async (t) => {
  const env = await createTestEnv({
    withGithub: true,
    env: {
      SHARE_RECIPES_PER_ACCOUNT: '1',
      SHARE_DIAGNOSTICS_PER_ACCOUNT: '1',
      SHARE_RECIPE_UPLOADS_PER_DEVICE_DAILY: '0',
      SHARE_DIAGNOSTIC_UPLOADS_PER_DEVICE_DAILY: '0',
    },
  });
  t.after(() => env.close());
  const device = await registerBoundDevice(env);

  const first = await env.request('/api/recipes', {
    method: 'POST',
    token: device.token,
    body: makeRecipe(),
  });
  assert.equal(first.status, 201, first.text);
  const capped = await env.request('/api/recipes', {
    method: 'POST',
    token: device.token,
    body: makeRecipe(),
  });
  assert.equal(capped.status, 429);
  assert.equal(capped.json.error.code, 'share_limit_exceeded');
  assert.equal(capped.json.error.scope, 'recipe_active');
  assert.equal(capped.json.error.limit, 1);
  assert.equal(capped.json.error.used, 1);
  assert.equal(capped.json.error.remaining, 0);
  assert.equal(capped.headers.get('retry-after'), null);

  const deleted = await env.request(`/api/recipes/${first.json.share_code}`, {
    method: 'DELETE',
    token: device.token,
  });
  assert.equal(deleted.status, 200);
  const afterDelete = await env.request('/api/recipes', {
    method: 'POST',
    token: device.token,
    body: makeRecipe(),
  });
  assert.equal(afterDelete.status, 201, afterDelete.text);

  const diag1 = await env.request('/api/diagnostics', {
    method: 'POST',
    token: device.token,
    body: DIAGNOSTIC_ZIP,
    headers: { 'Content-Type': 'application/zip' },
  });
  assert.equal(diag1.status, 201, diag1.text);
  const diag2 = await env.request('/api/diagnostics', {
    method: 'POST',
    token: device.token,
    body: DIAGNOSTIC_ZIP,
    headers: { 'Content-Type': 'application/zip' },
  });
  assert.equal(diag2.status, 429);
  assert.equal(diag2.json.error.code, 'share_limit_exceeded');
  assert.equal(diag2.json.error.scope, 'diagnostic_active');
  assert.equal(diag2.json.error.limit, 1);
});

test('expired shares return 404 and are cleaned up', async (t) => {
  const env = await createTestEnv({
    withGithub: true,
    env: {
      SHARE_RECIPE_TTL_DAYS: '1',
      SHARE_DIAGNOSTIC_TTL_DAYS: '1',
    },
  });
  t.after(() => env.close());
  const device = await registerBoundDevice(env);

  const recipe = await env.request('/api/recipes', {
    method: 'POST',
    token: device.token,
    body: makeRecipe(),
  });
  assert.equal(recipe.status, 201, recipe.text);
  const receipt = (
    await env.request('/api/diagnostics', {
      method: 'POST',
      token: device.token,
      body: DIAGNOSTIC_ZIP,
      headers: { 'Content-Type': 'application/zip' },
    })
  ).json.receipt_code;
  assert.match(receipt, /^dg_/);

  env.clock.advance(24 * 60 * 60 * 1000 - 1000);
  assert.equal((await env.request(`/api/recipes/${recipe.json.share_code}`)).status, 200);
  assert.equal((await env.request(`/api/diagnostics/${receipt}`)).status, 200);

  env.clock.advance(1000);
  const expiredRecipe = await env.request(`/api/recipes/${recipe.json.share_code}`);
  assert.equal(expiredRecipe.status, 404);
  assert.equal(expiredRecipe.json.error.code, 'recipe_not_found');
  const expiredDiagnostic = await env.request(`/api/diagnostics/${receipt}`);
  assert.equal(expiredDiagnostic.status, 404);
  assert.equal(expiredDiagnostic.json.error.code, 'diagnostic_not_found');

  const list = await env.request('/api/recipes', { token: device.token });
  assert.deepEqual(list.json.items, []);
  const expiredUpload = await env.request('/api/recipes', {
    method: 'POST',
    token: device.token,
    body: makeRecipe({ name: 'next-day recipe' }),
  });
  assert.equal(expiredUpload.status, 201, expiredUpload.text);
});

test('share codes and contents are not written to logs; diagnostic receipt codes are not stored in the database', async (t) => {
  const env = await createTestEnv({ withGithub: true });
  t.after(() => env.close());
  const device = await registerBoundDevice(env);

  const marker = 'RECIPE_NOTE_MARKER_7f2b';
  const recipe = await env.request('/api/recipes', {
    method: 'POST',
    token: device.token,
    body: makeRecipe({ note: marker }),
  });
  assert.equal(recipe.status, 201, recipe.text);
  const shareCode = recipe.json.share_code;
  assert.equal((await env.request(`/api/recipes/${shareCode}`)).status, 200);

  const diagnostic = await env.request('/api/diagnostics', {
    method: 'POST',
    token: device.token,
    body: DIAGNOSTIC_ZIP,
    headers: { 'Content-Type': 'application/zip' },
  });
  assert.equal(diagnostic.status, 201, diagnostic.text);
  const receipt = diagnostic.json.receipt_code;
  assert.equal((await env.request(`/api/diagnostics/${receipt}`)).status, 200);

  const logs = env.logs.join('\n');
  assert.equal(logs.includes(shareCode), false);
  assert.equal(logs.includes(receipt), false);
  assert.equal(logs.includes(marker), false);
  assert.equal(logs.includes('liuguang-diagnostics-test-payload'), false);
  assert.match(logs, /\/api\/recipes\/:code/);
  assert.match(logs, /\/api\/diagnostics\/:code/);

  const database = env.databaseBytes();
  assert.equal(database.includes(receipt), false);
  assert.equal(database.includes(device.token), false);
  assert.equal(database.includes(shareCode), true);
});

test('health reports server version 0.2.0', async (t) => {
  const env = await createTestEnv({ withGithub: true });
  t.after(() => env.close());
  const health = await env.request('/healthz');
  assert.equal(health.status, 200);
  assert.equal(health.json.version, '0.2.0');
});
