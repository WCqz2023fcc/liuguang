import { ClientClosedError, HttpError } from './errors.js';

export function applyCommonHeaders(res, requestId) {
  res.setHeader('X-Content-Type-Options', 'nosniff');
  res.setHeader('Referrer-Policy', 'no-referrer');
  res.setHeader('X-Request-Id', requestId);
}

export function sendJson(res, status, body, headers = null) {
  if (res.writableEnded || res.destroyed) return false;
  const payload = Buffer.from(JSON.stringify(body), 'utf8');
  const finalHeaders = {
    'Content-Type': 'application/json; charset=utf-8',
    'Content-Length': String(payload.byteLength),
    'Cache-Control': 'no-store',
  };
  if (headers) {
    for (const [name, value] of Object.entries(headers)) {
      if (value !== undefined && value !== null) finalHeaders[name] = String(value);
    }
  }
  try {
    res.writeHead(status, finalHeaders);
    res.end(payload);
    return true;
  } catch {
    return false;
  }
}

export function errorResponseBody(error) {
  const body = {
    message: error.message,
    type: error.type,
    code: error.code,
  };
  if (error.extra) Object.assign(body, error.extra);
  return { error: body };
}

export function sendHttpError(res, error) {
  return sendJson(res, error.status, errorResponseBody(error), error.headers);
}

export function readClientRequestBody(req, maxBytes) {
  return new Promise((resolve, reject) => {
    const declaredHeader = req.headers['content-length'];
    if (declaredHeader !== undefined) {
      const declared = Number(declaredHeader);
      if (Number.isFinite(declared) && declared > maxBytes) {
        req.resume();
        reject(
          new HttpError(413, 'request_too_large', `请求体超过上限（${maxBytes} 字节）`),
        );
        return;
      }
    }

    const chunks = [];
    let total = 0;
    let finished = false;

    const cleanup = () => {
      req.off('data', onData);
      req.off('end', onEnd);
      req.off('error', onError);
      req.off('aborted', onAborted);
    };
    const fail = (error) => {
      if (finished) return;
      finished = true;
      cleanup();
      reject(error);
    };
    const onData = (chunk) => {
      if (finished) return;
      total += chunk.length;
      if (total > maxBytes) {
        fail(new HttpError(413, 'request_too_large', `请求体超过上限（${maxBytes} 字节）`));
        req.resume();
        return;
      }
      chunks.push(chunk);
    };
    const onEnd = () => {
      if (finished) return;
      finished = true;
      cleanup();
      resolve(Buffer.concat(chunks, total));
    };
    const onError = () => {
      fail(new ClientClosedError());
    };
    const onAborted = () => {
      fail(new ClientClosedError());
    };

    req.on('data', onData);
    req.on('end', onEnd);
    req.on('error', onError);
    req.on('aborted', onAborted);
  });
}
