import { createHash, createHmac, randomBytes } from 'node:crypto';
import net from 'node:net';

import { HttpError } from './errors.js';

export function sha256Hex(value) {
  return createHash('sha256').update(value, 'utf8').digest('hex');
}

export function hmacHex(secret, value) {
  return createHmac('sha256', secret).update(value, 'utf8').digest('hex');
}

export function randomId(prefix, bytes = 16) {
  return `${prefix}${randomBytes(bytes).toString('base64url')}`;
}

export function generateDeviceId() {
  return randomId('dev_', 12);
}

export function generateDeviceToken() {
  return randomId('lgd_', 32);
}

export function generateFlowId() {
  return randomId('ghf_', 24);
}

export function generateShareCode() {
  return randomId('rc_', 16);
}

export function generateReceiptCode() {
  return randomId('dg_', 16);
}

export function parseBearerToken(req) {
  const authorization = req.headers.authorization;
  if (typeof authorization !== 'string') return null;
  const match = /^Bearer[ \t]+(\S+)$/i.exec(authorization.trim());
  return match ? match[1] : null;
}

function normalizeIpValue(value) {
  if (typeof value !== 'string') return null;
  let candidate = value.trim();
  if (!candidate) return null;
  if (candidate.startsWith('[')) {
    const closing = candidate.indexOf(']');
    if (closing !== -1) candidate = candidate.slice(1, closing);
  }
  if (candidate.toLowerCase().startsWith('::ffff:')) {
    const mapped = candidate.slice(7);
    if (net.isIP(mapped) === 4) candidate = mapped;
  }
  if (net.isIP(candidate) === 0) return null;
  return candidate.toLowerCase();
}

export function getClientIp(req, trustProxy) {
  const socketIp = normalizeIpValue(req.socket?.remoteAddress ?? '') ?? 'unknown';
  if (!trustProxy) return socketIp;
  const forwarded = req.headers['x-forwarded-for'];
  if (typeof forwarded === 'string' && forwarded.length > 0) {
    const parts = forwarded.split(',').map((part) => part.trim()).filter(Boolean);
    // A trusted reverse proxy appends the peer address. Use the right-most
    // entry so a client-supplied prefix cannot pick its own quota bucket.
    const candidate = normalizeIpValue(parts[parts.length - 1] ?? '');
    if (candidate) return candidate;
  }
  return socketIp;
}

export function isPlainObject(value) {
  return value !== null && typeof value === 'object' && !Array.isArray(value);
}

export function parseJsonObject(buffer, { allowEmpty = false } = {}) {
  let text = buffer.toString('utf8');
  if (text.charCodeAt(0) === 0xfeff) text = text.slice(1);
  if (text.trim() === '') {
    if (allowEmpty) return {};
    throw new HttpError(400, 'invalid_json', '请求体不能为空');
  }
  let value;
  try {
    value = JSON.parse(text);
  } catch {
    throw new HttpError(400, 'invalid_json', '请求体必须是合法的 JSON');
  }
  if (!isPlainObject(value)) {
    throw new HttpError(400, 'invalid_json', '请求体必须是 JSON 对象');
  }
  return value;
}

export function addStringStats(stats, value) {
  if (typeof value !== 'string') return stats;
  for (const ch of value) {
    if (ch.codePointAt(0) <= 0x7f) stats.ascii += 1;
    else stats.nonAscii += 1;
  }
  return stats;
}

export function collectStringStats(value, stats = { ascii: 0, nonAscii: 0 }) {
  const stack = [value];
  while (stack.length > 0) {
    const item = stack.pop();
    if (typeof item === 'string') {
      addStringStats(stats, item);
    } else if (Array.isArray(item)) {
      for (const child of item) stack.push(child);
    } else if (item !== null && typeof item === 'object') {
      for (const child of Object.values(item)) stack.push(child);
    }
  }
  return stats;
}

// This is deliberately only a fallback for providers that do not return a
// usage object. It is an estimate, not a tokenizer.
export function estimateTokens(stats) {
  return Math.ceil(stats.ascii / 4 + stats.nonAscii / 1.5);
}

export function estimateRequestTokens(body) {
  return Math.max(1, estimateTokens(collectStringStats(body)) + 8);
}

export function completionStatsFromJson(payload) {
  const stats = { ascii: 0, nonAscii: 0 };
  if (!isPlainObject(payload) || !Array.isArray(payload.choices)) return stats;
  for (const choice of payload.choices) {
    if (!isPlainObject(choice)) continue;
    if (choice.message !== undefined) collectStringStats(choice.message, stats);
    if (typeof choice.text === 'string') addStringStats(stats, choice.text);
    if (typeof choice.reasoning_content === 'string') addStringStats(stats, choice.reasoning_content);
  }
  return stats;
}

export function addCompletionDeltaStats(chunk, stats) {
  if (!isPlainObject(chunk) || !Array.isArray(chunk.choices)) return stats;
  for (const choice of chunk.choices) {
    if (!isPlainObject(choice)) continue;
    if (choice.delta !== undefined) collectStringStats(choice.delta, stats);
    if (choice.message !== undefined) collectStringStats(choice.message, stats);
    if (typeof choice.text === 'string') addStringStats(stats, choice.text);
    if (typeof choice.reasoning_content === 'string') addStringStats(stats, choice.reasoning_content);
  }
  return stats;
}

function nonNegativeInteger(value) {
  if (!Number.isSafeInteger(value) || value < 0) return null;
  return value;
}

export function usageTokenCount(usage) {
  if (!isPlainObject(usage)) return null;
  const total = nonNegativeInteger(usage.total_tokens);
  if (total !== null) return total;
  const prompt = nonNegativeInteger(usage.prompt_tokens);
  const completion = nonNegativeInteger(usage.completion_tokens);
  if (prompt === null && completion === null) return null;
  return (prompt ?? 0) + (completion ?? 0);
}

export function redactText(value, secrets = []) {
  if (typeof value !== 'string') return '';
  let text = value;
  for (const secret of secrets) {
    if (typeof secret === 'string' && secret.length >= 4) {
      text = text.split(secret).join('[redacted]');
    }
  }
  text = text
    .replace(/Bearer\s+[A-Za-z0-9._~+/=-]+/gi, 'Bearer [redacted]')
    .replace(/\bsk-[A-Za-z0-9_-]{6,}\b/g, '[redacted]')
    .replace(/[\u0000-\u001f\u007f]+/g, ' ')
    .replace(/\s+/g, ' ')
    .trim();
  if (text.length > 300) text = `${text.slice(0, 300)}…`;
  return text;
}
