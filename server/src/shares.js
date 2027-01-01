import { createHash } from 'node:crypto';

import { HttpError, loginRequiredError } from './errors.js';
import { readClientRequestBody, sendJson } from './http-utils.js';
import { quotaDayInfo } from './quota.js';
import {
  generateReceiptCode,
  generateShareCode,
  isPlainObject,
  parseJsonObject,
  sha256Hex,
} from './util.js';

const RECIPE_TOOLS = new Set([
  'liuguang_backup',
  'liuguang_flash',
  'liuguang_erase',
  'liuguang_reboot',
]);
const SHARE_CODE_PATTERN = /^rc_[A-Za-z0-9_-]{22}$/;
const RECEIPT_CODE_PATTERN = /^dg_[A-Za-z0-9_-]{22}$/;
const RECIPE_ID_PATTERN = /^[A-Za-z0-9._-]{1,128}$/;
const SHA256_PATTERN = /^[0-9a-fA-F]{64}$/;
const MAX_NAME_CHARS = 200;
const MAX_STEPS = 200;
const MAX_FILES = 500;
const DAY_MS = 24 * 60 * 60 * 1000;
const ZIP_LOCAL_HEADER = Buffer.from([0x50, 0x4b, 0x03, 0x04]);

function invalidRecipe(message) {
  return new HttpError(400, 'invalid_recipe', message);
}

function recipeNotFound() {
  return new HttpError(404, 'recipe_not_found', '分享的配方不存在或已过期');
}

function diagnosticNotFound() {
  return new HttpError(404, 'diagnostic_not_found', '诊断包回执不存在或已过期');
}

function validateRecipeDocument(document) {
  if (document.version !== 1) {
    throw invalidRecipe('仅支持 version 为 1 的刷机配方');
  }
  if (typeof document.name !== 'string' || document.name.trim() === '') {
    throw invalidRecipe('配方名称不能为空');
  }
  if (/[\r\n]/.test(document.name)) {
    throw invalidRecipe('配方名称不能包含换行');
  }
  if ([...document.name].length > MAX_NAME_CHARS) {
    throw invalidRecipe(`配方名称不能超过 ${MAX_NAME_CHARS} 个字符`);
  }
  if (document.id !== undefined) {
    if (
      typeof document.id !== 'string' ||
      document.id === '.' ||
      document.id === '..' ||
      !RECIPE_ID_PATTERN.test(document.id)
    ) {
      throw invalidRecipe('配方 id 只能包含字母、数字、点、下划线和连字符');
    }
  }
  if (document.note !== undefined && typeof document.note !== 'string') {
    throw invalidRecipe('配方 note 必须是字符串');
  }
  if (document.device !== undefined) {
    if (!isPlainObject(document.device)) {
      throw invalidRecipe('配方 device 必须是对象');
    }
    for (const field of ['model', 'codename', 'build']) {
      const value = document.device[field];
      if (value !== undefined && typeof value !== 'string') {
        throw invalidRecipe(`配方 device.${field} 必须是字符串`);
      }
    }
  }
  if (document.files !== undefined) {
    if (!Array.isArray(document.files)) {
      throw invalidRecipe('配方 files 必须是数组');
    }
    if (document.files.length > MAX_FILES) {
      throw invalidRecipe(`配方 files 最多 ${MAX_FILES} 项`);
    }
    for (const [index, file] of document.files.entries()) {
      if (!isPlainObject(file)) {
        throw invalidRecipe(`配方 files 第 ${index + 1} 项必须是对象`);
      }
      if (typeof file.path !== 'string' || file.path === '') {
        throw invalidRecipe(`配方 files 第 ${index + 1} 项缺少 path`);
      }
      if (typeof file.sha256 !== 'string' || !SHA256_PATTERN.test(file.sha256)) {
        throw invalidRecipe(`配方 files 第 ${index + 1} 项的 sha256 必须是 64 位十六进制`);
      }
    }
  }
  if (!Array.isArray(document.steps) || document.steps.length === 0) {
    throw invalidRecipe('配方至少需要一个步骤');
  }
  if (document.steps.length > MAX_STEPS) {
    throw invalidRecipe(`配方 steps 最多 ${MAX_STEPS} 项`);
  }
  for (const [index, step] of document.steps.entries()) {
    const prefix = `配方 steps 第 ${index + 1} 项`;
    if (!isPlainObject(step)) {
      throw invalidRecipe(`${prefix}必须是对象`);
    }
    if (typeof step.tool !== 'string' || !RECIPE_TOOLS.has(step.tool)) {
      throw invalidRecipe(`${prefix}使用了不在白名单中的工具`);
    }
    if (step.arguments !== undefined && !isPlainObject(step.arguments)) {
      throw invalidRecipe(`${prefix}的 arguments 必须是对象`);
    }
    if (step.note !== undefined && typeof step.note !== 'string') {
      throw invalidRecipe(`${prefix}的 note 必须是字符串`);
    }
  }
}

function recipeMeta(record) {
  return {
    share_code: record.code,
    name: record.name,
    recipe_id: record.recipeId === undefined ? null : record.recipeId,
    created_at: record.createdAt,
    expires_at: record.expiresAt,
    size_bytes: record.sizeBytes,
  };
}

function listRecipeItem(record) {
  return {
    ...recipeMeta(record),
    fetch_count: record.fetchCount,
    last_fetched_at: record.lastFetchedAt,
  };
}

function shareRateLimitError({ scope, limit, used, dayInfo, message }) {
  return new HttpError(429, 'share_rate_limit_exceeded', message, {
    headers: { 'Retry-After': String(dayInfo.retryAfterSeconds) },
    extra: {
      scope,
      limit,
      used,
      remaining: 0,
      resets_at: dayInfo.resetsAt,
    },
  });
}

function shareActiveLimitError({ scope, limit, used, message }) {
  return new HttpError(429, 'share_limit_exceeded', message, {
    extra: { scope, limit, used, remaining: 0 },
  });
}

export function createShareHandlers({ store, config, now, authenticate, ipHashFor }) {
  function requireBoundAccount(device) {
    if (!device.account) throw loginRequiredError();
    return device.account;
  }

  function consumeDaily({ dayInfo, scope, subject, limit, nowIso, message }) {
    const used = store.getUsage(dayInfo.day, scope, subject);
    if (limit > 0 && used >= limit) {
      throw shareRateLimitError({
        scope: scope.slice('share_'.length),
        limit,
        used,
        dayInfo,
        message,
      });
    }
    store.addUsage(dayInfo.day, scope, subject, 1, nowIso);
    return used + 1;
  }

  function expiresAtFor(date, days) {
    return new Date(date.getTime() + days * DAY_MS).toISOString();
  }

  async function uploadRecipe(req, res) {
    const device = authenticate(req);
    const account = requireBoundAccount(device);
    const raw = await readClientRequestBody(req, config.share.recipeMaxBytes);
    const document = parseJsonObject(raw);
    validateRecipeDocument(document);
    const payload = JSON.stringify(document);
    const sizeBytes = Buffer.byteLength(payload, 'utf8');
    if (sizeBytes > config.share.recipeMaxBytes) {
      throw new HttpError(
        413,
        'request_too_large',
        `请求体超过上限（${config.share.recipeMaxBytes} 字节）`,
      );
    }
    const nowDate = now();
    const nowIso = nowDate.toISOString();
    const dayInfo = quotaDayInfo(nowDate, config.quotaTimezone);
    const expiresAt = expiresAtFor(nowDate, config.share.recipeTtlDays);
    let record;
    store.transaction(() => {
      store.deleteExpiredShares(nowIso);
      consumeDaily({
        dayInfo,
        scope: 'share_recipe_upload',
        subject: device.id,
        limit: config.share.recipeUploadsPerDeviceDaily,
        nowIso,
        message: '今日配方分享上传次数已达上限',
      });
      const active = store.countSharedRecipes(account.id);
      if (active >= config.share.recipesPerAccount) {
        throw shareActiveLimitError({
          scope: 'recipe_active',
          limit: config.share.recipesPerAccount,
          used: active,
          message: `每个账号最多保留 ${config.share.recipesPerAccount} 个共享配方，请先删除旧分享`,
        });
      }
      let code;
      do {
        code = generateShareCode();
      } while (store.findSharedRecipeByCode(code));
      record = {
        code,
        ownerAccountId: account.id,
        ownerDeviceId: device.id,
        name: document.name,
        recipeId: typeof document.id === 'string' ? document.id : null,
        payload,
        sizeBytes,
        createdAt: nowIso,
        expiresAt,
      };
      store.insertSharedRecipe(record);
    });
    sendJson(res, 201, recipeMeta(record));
  }

  function listRecipes(req, res) {
    const device = authenticate(req);
    const nowIso = now().toISOString();
    let items = [];
    store.transaction(() => {
      store.deleteExpiredShares(nowIso);
      if (device.account) items = store.listSharedRecipes(device.account.id);
    });
    sendJson(res, 200, {
      items: items.map(listRecipeItem),
      limit: config.share.recipesPerAccount,
      max_upload_bytes: config.share.recipeMaxBytes,
    });
  }

  function getRecipe(req, res, requestId, code) {
    const nowDate = now();
    const nowIso = nowDate.toISOString();
    const dayInfo = quotaDayInfo(nowDate, config.quotaTimezone);
    store.transaction(() => {
      store.deleteExpiredShares(nowIso);
      consumeDaily({
        dayInfo,
        scope: 'share_recipe_fetch',
        subject: ipHashFor(req),
        limit: config.share.recipeFetchesPerIpDaily,
        nowIso,
        message: '当前 IP 今日配方分享读取次数已达上限',
      });
    });
    if (!SHARE_CODE_PATTERN.test(code)) throw recipeNotFound();
    const record = store.findSharedRecipeByCode(code);
    if (!record || record.expiresAt <= nowIso) throw recipeNotFound();
    let recipe;
    try {
      recipe = JSON.parse(record.payload);
    } catch {
      throw new HttpError(500, 'share_corrupted', '分享的配方数据损坏');
    }
    store.incrementSharedRecipeFetch(code, nowIso);
    sendJson(res, 200, { ...recipeMeta(record), recipe });
  }

  function deleteRecipe(req, res, requestId, code) {
    const device = authenticate(req);
    const account = requireBoundAccount(device);
    const nowIso = now().toISOString();
    if (!SHARE_CODE_PATTERN.test(code)) throw recipeNotFound();
    const record = store.findSharedRecipeByCode(code);
    if (!record || record.expiresAt <= nowIso) throw recipeNotFound();
    if (record.ownerAccountId !== account.id) {
      throw new HttpError(403, 'not_owner', '只能删除自己账号上传的配方');
    }
    store.transaction(() => {
      store.deleteExpiredShares(nowIso);
      store.deleteSharedRecipe(code);
    });
    sendJson(res, 200, { deleted: true, share_code: code, deleted_at: nowIso });
  }

  async function uploadDiagnostic(req, res) {
    const device = authenticate(req);
    const account = requireBoundAccount(device);
    const payload = await readClientRequestBody(req, config.share.diagnosticsMaxBytes);
    if (
      payload.length < ZIP_LOCAL_HEADER.length ||
      !payload.subarray(0, ZIP_LOCAL_HEADER.length).equals(ZIP_LOCAL_HEADER)
    ) {
      throw new HttpError(400, 'invalid_zip', '诊断包必须是 ZIP 文件');
    }
    const nowDate = now();
    const nowIso = nowDate.toISOString();
    const dayInfo = quotaDayInfo(nowDate, config.quotaTimezone);
    const expiresAt = expiresAtFor(nowDate, config.share.diagnosticsTtlDays);
    const code = generateReceiptCode();
    const codeHash = sha256Hex(code);
    const sha256 = createHash('sha256').update(payload).digest('hex');
    store.transaction(() => {
      store.deleteExpiredShares(nowIso);
      consumeDaily({
        dayInfo,
        scope: 'share_diagnostic_upload',
        subject: device.id,
        limit: config.share.diagnosticUploadsPerDeviceDaily,
        nowIso,
        message: '今日诊断包上传次数已达上限',
      });
      const active = store.countSharedDiagnostics(account.id);
      if (active >= config.share.diagnosticsPerAccount) {
        throw shareActiveLimitError({
          scope: 'diagnostic_active',
          limit: config.share.diagnosticsPerAccount,
          used: active,
          message: `每个账号最多保留 ${config.share.diagnosticsPerAccount} 个共享诊断包，请等待旧回执过期`,
        });
      }
      store.insertSharedDiagnostic({
        codeHash,
        ownerAccountId: account.id,
        ownerDeviceId: device.id,
        sha256,
        payload,
        sizeBytes: payload.length,
        createdAt: nowIso,
        expiresAt,
      });
    });
    sendJson(res, 201, {
      receipt_code: code,
      size_bytes: payload.length,
      sha256,
      created_at: nowIso,
      expires_at: expiresAt,
    });
  }

  function getDiagnostic(req, res, requestId, code) {
    const nowDate = now();
    const nowIso = nowDate.toISOString();
    const dayInfo = quotaDayInfo(nowDate, config.quotaTimezone);
    store.transaction(() => {
      store.deleteExpiredShares(nowIso);
      consumeDaily({
        dayInfo,
        scope: 'share_diagnostic_fetch',
        subject: ipHashFor(req),
        limit: config.share.diagnosticFetchesPerIpDaily,
        nowIso,
        message: '当前 IP 今日诊断包读取次数已达上限',
      });
    });
    if (!RECEIPT_CODE_PATTERN.test(code)) throw diagnosticNotFound();
    const record = store.findSharedDiagnosticByCodeHash(sha256Hex(code));
    if (!record || record.expiresAt <= nowIso) throw diagnosticNotFound();
    const payload = record.payload;
    if (!payload || payload.length === 0) {
      throw new HttpError(500, 'share_corrupted', '共享的诊断包数据损坏');
    }
    store.incrementSharedDiagnosticFetch(record.codeHash, nowIso);
    res.writeHead(200, {
      'Content-Type': 'application/zip',
      'Content-Length': String(payload.length),
      'Content-Disposition': `attachment; filename="liuguang-diagnostics-${code}.zip"`,
      'Cache-Control': 'no-store',
    });
    res.end(payload);
  }

  return {
    uploadRecipe,
    listRecipes,
    getRecipe,
    deleteRecipe,
    uploadDiagnostic,
    getDiagnostic,
  };
}
