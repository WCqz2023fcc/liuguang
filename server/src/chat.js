import {
  ClientClosedError,
  HttpError,
  UpstreamResponseTooLargeError,
  UpstreamTimeoutError,
  defaultErrorType,
} from './errors.js';
import {
  addCompletionDeltaStats,
  completionStatsFromJson,
  estimateRequestTokens,
  estimateTokens,
  isPlainObject,
  redactText,
  usageTokenCount,
} from './util.js';
import {
  findExceededLimit,
  publicQuota,
  resolveQuota,
  settleUsage,
} from './quota.js';

const UPSTREAM_USER_AGENT = 'liuguang-server/0.1';
const SCOPE_LABELS = {
  device: '设备额度',
  account: '账号额度',
  ip: 'IP 额度',
  global: '全局额度',
};

/**
 * Best-effort usage meter for SSE responses. It only extracts token counts and
 * character statistics; message content is never retained after an event is
 * processed.
 */
export class SseMeter {
  constructor() {
    this.decoder = new TextDecoder('utf-8');
    this.buffer = '';
    this.stats = { ascii: 0, nonAscii: 0 };
    this.usage = null;
    this.errorSeen = false;
  }

  push(chunk) {
    const text = this.decoder.decode(chunk, { stream: true });
    if (!text) return;
    this.buffer += text;
    if (this.buffer.length > 4 * 1024 * 1024) {
      // An upstream that never emits an event separator must not grow memory
      // without bound. Complete events were already drained above.
      this.buffer = this.buffer.slice(-64 * 1024);
    } else {
      this.drain();
    }
  }

  finish() {
    this.buffer += this.decoder.decode();
    this.drain();
    if (this.buffer.trim()) this.processBlock(this.buffer);
    this.buffer = '';
  }

  drain() {
    for (;;) {
      const match = /\r\n\r\n|\n\n|\r\r/.exec(this.buffer);
      if (!match) return;
      const block = this.buffer.slice(0, match.index);
      this.buffer = this.buffer.slice(match.index + match[0].length);
      this.processBlock(block);
    }
  }

  processBlock(block) {
    const dataLines = [];
    for (const line of block.split(/\r\n|\n|\r/)) {
      if (!line.startsWith('data:')) continue;
      dataLines.push(line.startsWith('data: ') ? line.slice(6) : line.slice(5));
    }
    if (dataLines.length === 0) return;
    const data = dataLines.join('\n').trim();
    if (!data || data === '[DONE]') return;
    let chunk;
    try {
      chunk = JSON.parse(data);
    } catch {
      return;
    }
    if (!isPlainObject(chunk)) return;
    if (chunk.error) this.errorSeen = true;
    if (chunk.usage !== undefined) {
      const count = usageTokenCount(chunk.usage);
      if (count !== null) this.usage = count;
    }
    addCompletionDeltaStats(chunk, this.stats);
  }
}

function abort(state, reason) {
  if (!state.controller.signal.aborted) state.controller.abort(reason);
}

function armTimer(state, ms, phase) {
  if (state.timer) clearTimeout(state.timer);
  state.timer = setTimeout(() => {
    abort(state, new UpstreamTimeoutError(phase));
  }, ms);
}

function clearTimer(state) {
  if (state.timer) {
    clearTimeout(state.timer);
    state.timer = null;
  }
}

function mapAbort(state, error) {
  const reason = state.controller.signal.reason;
  if (state.controller.signal.aborted && reason) return reason;
  return error;
}

async function readUpstreamBody(response, state, maxBytes, idleTimeoutMs, { truncate = false } = {}) {
  if (!response.body) return Buffer.alloc(0);
  const reader = response.body.getReader();
  const chunks = [];
  let total = 0;
  try {
    for (;;) {
      armTimer(state, idleTimeoutMs, 'body');
      let result;
      try {
        result = await reader.read();
      } finally {
        clearTimer(state);
      }
      if (result.done) break;
      total += result.value.byteLength;
      if (total > maxBytes) {
        if (truncate) {
          await reader.cancel().catch(() => {});
          return Buffer.concat(chunks);
        }
        abort(state, new UpstreamResponseTooLargeError());
        throw new UpstreamResponseTooLargeError();
      }
      chunks.push(Buffer.from(result.value));
    }
  } catch (error) {
    throw mapAbort(state, error);
  } finally {
    clearTimer(state);
    try {
      reader.releaseLock();
    } catch {
      // The lock may already be gone after cancellation.
    }
  }
  return Buffer.concat(chunks, total);
}

function writeStreamChunk(res, chunk) {
  return new Promise((resolve, reject) => {
    if (res.destroyed || res.writableEnded) {
      reject(new ClientClosedError());
      return;
    }
    let ok;
    try {
      ok = res.write(chunk);
    } catch {
      reject(new ClientClosedError());
      return;
    }
    if (ok) {
      resolve();
      return;
    }
    let settled = false;
    const cleanup = () => {
      res.off('drain', onDrain);
      res.off('close', onClose);
      res.off('error', onError);
    };
    const finish = (error) => {
      if (settled) return;
      settled = true;
      cleanup();
      if (error) reject(error);
      else resolve();
    };
    const onDrain = () => finish();
    const onClose = () => finish(new ClientClosedError());
    const onError = () => finish(new ClientClosedError());
    res.once('drain', onDrain);
    res.once('close', onClose);
    res.once('error', onError);
  });
}

function quotaError(quota, exceeded) {
  const label = SCOPE_LABELS[exceeded.scope] ?? exceeded.scope;
  const message = `今日${label}已用完（上限 ${exceeded.limit} tokens），额度将在 ${quota.resetsAt} 重置`;
  return new HttpError(429, 'daily_quota_exceeded', message, {
    type: 'insufficient_quota',
    extra: {
      scope: exceeded.scope,
      quota: publicQuota(quota),
    },
    headers: { 'Retry-After': String(quota.retryAfterSeconds) },
  });
}

function extractUpstreamMessage(buffer, upstreamKey) {
  if (!buffer || buffer.length === 0) return '';
  let message = '';
  try {
    const parsed = JSON.parse(buffer.toString('utf8'));
    if (isPlainObject(parsed)) {
      if (isPlainObject(parsed.error) && typeof parsed.error.message === 'string') {
        message = parsed.error.message;
      } else if (typeof parsed.error === 'string') {
        message = parsed.error;
      } else if (typeof parsed.message === 'string') {
        message = parsed.message;
      }
    }
  } catch {
    // Do not forward non-JSON upstream error bodies.
  }
  return redactText(message, [upstreamKey]);
}

function mapUpstreamFailure(status, buffer, upstreamKey, headers) {
  if (status === 401 || status === 403) {
    return new HttpError(502, 'upstream_auth_failed', '上游模型服务鉴权失败，请联系服务管理员');
  }
  if (status === 429) {
    const retryAfter = headers?.get('retry-after') ?? '';
    const safeRetry = /^\d{1,4}$/.test(retryAfter) && Number(retryAfter) > 0 && Number(retryAfter) <= 3600
      ? retryAfter
      : null;
    return new HttpError(429, 'upstream_rate_limited', '上游模型服务当前限流，请稍后重试', {
      headers: safeRetry ? { 'Retry-After': safeRetry } : null,
    });
  }
  if (status >= 400 && status < 500) {
    const extracted = extractUpstreamMessage(buffer, upstreamKey);
    return new HttpError(
      status,
      'upstream_request_rejected',
      extracted
        ? `上游模型服务拒绝了请求：${extracted}`
        : `上游模型服务拒绝了请求（HTTP ${status}）`,
      { type: defaultErrorType(status) },
    );
  }
  return new HttpError(502, 'upstream_error', '上游模型服务暂时不可用');
}

function sendUpstreamJson(res, response, buffer, upstreamContentType) {
  if (res.writableEnded || res.destroyed) return;
  const contentType =
    typeof upstreamContentType === 'string' && upstreamContentType.toLowerCase().includes('application/json')
      ? upstreamContentType
      : 'application/json; charset=utf-8';
  try {
    res.writeHead(response.status, {
      'Content-Type': contentType,
      'Content-Length': String(buffer.byteLength),
      'Cache-Control': 'no-store',
    });
    res.end(buffer);
  } catch {
    // The client went away. Usage has already been settled for this request.
  }
}

async function relayStream({
  upstreamResponse,
  res,
  state,
  config,
  promptEstimate,
  quotaDay,
  device,
  ipHash,
  store,
  log,
  billingTime,
  requestId,
}) {
  const reader = upstreamResponse.body?.getReader() ?? null;
  const meter = new SseMeter();
  let failure = null;

  try {
    res.writeHead(200, {
      'Content-Type': 'text/event-stream; charset=utf-8',
      'Cache-Control': 'no-cache, no-transform',
      'X-Accel-Buffering': 'no',
    });
    res.flushHeaders();
  } catch {
    failure = new ClientClosedError();
    state.clientClosed = true;
    abort(state, failure);
  }

  if (!reader) {
    failure ??= new Error('missing upstream stream body');
  } else if (!failure) {
    try {
      for (;;) {
        armTimer(state, config.upstream.idleTimeoutMs, 'body');
        let result;
        try {
          result = await reader.read();
        } finally {
          clearTimer(state);
        }
        if (result.done) break;
        const chunk = Buffer.from(result.value);
        meter.push(chunk);
        await writeStreamChunk(res, chunk);
      }
    } catch (error) {
      failure = mapAbort(state, error);
    } finally {
      clearTimer(state);
      try {
        reader.releaseLock();
      } catch {
        // Already released or cancelled.
      }
    }
  }

  meter.finish();
  const usage = meter.usage;
  const billedTokens =
    usage ?? promptEstimate + estimateTokens(meter.stats);
  const metering = usage === null ? 'estimated' : 'usage';

  try {
    settleUsage({
      store,
      device,
      ipHash,
      quotaDay,
      tokens: billedTokens,
      now: billingTime,
    });
  } catch (error) {
    log.error('chat_quota_settle_failed', {
      request_id: requestId,
      device_id: device.id,
      error_name: error?.name ?? 'Error',
    });
  }

  const clientClosed =
    state.clientClosed ||
    failure instanceof ClientClosedError ||
    res.destroyed;
  let outcome = 'complete';
  if (failure) {
    if (clientClosed) outcome = 'client_closed';
    else if (failure instanceof UpstreamTimeoutError) outcome = 'upstream_timeout';
    else outcome = 'upstream_error';
  }

  if (failure && !clientClosed && !meter.errorSeen) {
    const event = {
      error: {
        message:
          outcome === 'upstream_timeout'
            ? '上游模型服务响应超时'
            : '上游流式响应中断',
        type: 'upstream_error',
        code: outcome === 'upstream_timeout' ? 'upstream_timeout' : 'upstream_stream_error',
      },
    };
    try {
      await writeStreamChunk(res, Buffer.from(`data: ${JSON.stringify(event)}\n\n`, 'utf8'));
    } catch {
      // Client disappeared while writing the error event.
    }
  }

  if (!res.destroyed && !res.writableEnded) {
    try {
      res.end();
    } catch {
      // Client disappeared.
    }
  }

  const fields = {
    request_id: requestId,
    device_id: device.id,
    stream: true,
    outcome,
    usage_tokens: billedTokens,
    metering,
  };
  if (failure && !clientClosed) {
    log.warn('chat_stream_failed', { ...fields, error_name: failure.name ?? 'Error' });
  } else if (clientClosed) {
    log.info('chat_stream_client_closed', fields);
  } else {
    log.info('chat_completed', fields);
  }
}

export async function handleChat({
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
}) {
  const requestTime = now();
  if (body.stream !== undefined && typeof body.stream !== 'boolean') {
    throw new HttpError(400, 'invalid_stream', 'stream 必须是布尔值');
  }
  const streamRequested = body.stream === true;
  if (typeof body.model !== 'string' || body.model.trim() === '') {
    throw new HttpError(400, 'invalid_model', '缺少 model 字段');
  }
  if (!config.upstream.modelsSet.has(body.model)) {
    throw new HttpError(404, 'model_not_found', '请求的模型不在服务端模型清单中', {
      extra: { param: 'model', available_models: config.upstream.models },
    });
  }
  if (!config.upstream.configured) {
    throw new HttpError(503, 'upstream_not_configured', '上游模型服务尚未配置，请联系服务管理员');
  }

  const quota = resolveQuota({ store, config, device, ipHash, now: requestTime });
  const exceeded = findExceededLimit(quota);
  if (exceeded) throw quotaError(quota, exceeded);

  let upstreamBody = rawBody;
  if (
    streamRequested &&
    config.upstream.forceStreamUsage &&
    body.stream_options?.include_usage !== true
  ) {
    let streamOptions = body.stream_options;
    if (streamOptions === undefined || streamOptions === null) {
      streamOptions = {};
    } else if (!isPlainObject(streamOptions)) {
      throw new HttpError(400, 'invalid_stream_options', 'stream_options 必须是 JSON 对象');
    }
    upstreamBody = Buffer.from(
      JSON.stringify({
        ...body,
        stream_options: { ...streamOptions, include_usage: true },
      }),
      'utf8',
    );
  }

  const promptEstimate = estimateRequestTokens(body);
  const state = {
    controller: new AbortController(),
    timer: null,
    clientClosed: false,
  };
  const onClose = () => {
    if (res.writableEnded) return;
    state.clientClosed = true;
    abort(state, new ClientClosedError());
  };
  res.once('close', onClose);

  try {
    armTimer(state, config.upstream.headersTimeoutMs, 'headers');
    let upstreamResponse;
    try {
      upstreamResponse = await fetchImpl(`${config.upstream.baseUrl}/chat/completions`, {
        method: 'POST',
        headers: {
          Authorization: `Bearer ${config.upstream.apiKey}`,
          'Content-Type': 'application/json',
          Accept: streamRequested ? 'text/event-stream' : 'application/json',
          'User-Agent': UPSTREAM_USER_AGENT,
        },
        body: upstreamBody,
        signal: state.controller.signal,
      });
    } catch (error) {
      clearTimer(state);
      const reason = state.controller.signal.reason;
      if (reason instanceof ClientClosedError) throw reason;
      if (reason instanceof UpstreamTimeoutError) {
        log.warn('chat_upstream_timeout', {
          request_id: requestId,
          device_id: device.id,
        });
        throw new HttpError(504, 'upstream_timeout', '上游模型服务响应超时，请稍后重试');
      }
      if (state.controller.signal.aborted) throw reason ?? error;
      log.warn('chat_upstream_unavailable', {
        request_id: requestId,
        device_id: device.id,
        error_name: error?.name ?? 'Error',
      });
      throw new HttpError(502, 'upstream_unavailable', '上游模型服务连接失败');
    }
    clearTimer(state);

    if (!upstreamResponse.ok) {
      let errorBody = Buffer.alloc(0);
      try {
        errorBody = await readUpstreamBody(
          upstreamResponse,
          state,
          64 * 1024,
          config.upstream.idleTimeoutMs,
          { truncate: true },
        );
      } catch (error) {
        const reason = mapAbort(state, error);
        if (reason instanceof ClientClosedError) throw reason;
        // An error body that cannot be read is not essential. Map the status.
      }
      log.warn('chat_upstream_error', {
        request_id: requestId,
        device_id: device.id,
        upstream_status: upstreamResponse.status,
      });
      throw mapUpstreamFailure(
        upstreamResponse.status,
        errorBody,
        config.upstream.apiKey,
        upstreamResponse.headers,
      );
    }

    const upstreamContentType = upstreamResponse.headers.get('content-type') ?? '';
    const isSse =
      streamRequested && upstreamContentType.toLowerCase().includes('text/event-stream');

    if (isSse) {
      if (state.clientClosed || res.destroyed) throw new ClientClosedError();
      await relayStream({
        upstreamResponse,
        res,
        state,
        config,
        promptEstimate,
        quotaDay: quota.day,
        device,
        ipHash,
        store,
        log,
        billingTime: requestTime,
        requestId,
      });
      return;
    }

    let responseBody;
    try {
      responseBody = await readUpstreamBody(
        upstreamResponse,
        state,
        config.upstream.maxResponseBytes,
        config.upstream.idleTimeoutMs,
      );
    } catch (error) {
      const reason = mapAbort(state, error);
      if (reason instanceof ClientClosedError) throw reason;
      if (reason instanceof UpstreamTimeoutError) {
        log.warn('chat_upstream_timeout', {
          request_id: requestId,
          device_id: device.id,
        });
        throw new HttpError(504, 'upstream_timeout', '上游模型服务响应超时，请稍后重试');
      }
      if (reason instanceof UpstreamResponseTooLargeError) {
        log.warn('chat_upstream_response_too_large', {
          request_id: requestId,
          device_id: device.id,
        });
        throw new HttpError(502, 'upstream_error', '上游模型服务返回内容过大');
      }
      log.warn('chat_upstream_read_failed', {
        request_id: requestId,
        device_id: device.id,
        error_name: error?.name ?? 'Error',
      });
      throw new HttpError(502, 'upstream_error', '读取上游模型响应失败');
    }

    let parsed;
    try {
      parsed = JSON.parse(responseBody.toString('utf8'));
    } catch {
      log.warn('chat_upstream_invalid_json', {
        request_id: requestId,
        device_id: device.id,
      });
      throw new HttpError(502, 'upstream_error', '上游模型服务返回了无效响应');
    }

    const usage = usageTokenCount(parsed?.usage);
    let billedTokens;
    let metering;
    if (usage !== null) {
      billedTokens = usage;
      metering = 'usage';
    } else {
      billedTokens = promptEstimate + estimateTokens(completionStatsFromJson(parsed));
      metering = 'estimated';
    }
    settleUsage({
      store,
      device,
      ipHash,
      quotaDay: quota.day,
      tokens: billedTokens,
      now: requestTime,
    });
    log.info('chat_completed', {
      request_id: requestId,
      device_id: device.id,
      stream: false,
      outcome: 'complete',
      usage_tokens: billedTokens,
      metering,
    });
    sendUpstreamJson(res, upstreamResponse, responseBody, upstreamContentType);
  } finally {
    clearTimer(state);
    res.off('close', onClose);
  }
}
