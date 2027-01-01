export function defaultErrorType(status) {
  if (status === 400 || status === 405 || status === 413) return 'invalid_request_error';
  if (status === 401) return 'authentication_error';
  if (status === 403) return 'permission_error';
  if (status === 404) return 'not_found_error';
  if (status === 409) return 'conflict_error';
  if (status === 410) return 'gone_error';
  if (status === 429) return 'rate_limit_error';
  if (status === 502) return 'upstream_error';
  if (status === 503) return 'service_unavailable_error';
  if (status === 504) return 'upstream_timeout';
  return 'server_error';
}

/**
 * An error that is safe to expose to API clients. Messages must never contain
 * bearer tokens, upstream keys, raw request bodies or upstream error bodies.
 */
export class HttpError extends Error {
  constructor(status, code, message, options = {}) {
    super(message);
    this.name = 'HttpError';
    this.status = status;
    this.code = code;
    this.type = options.type ?? defaultErrorType(status);
    this.extra = options.extra ?? null;
    this.headers = options.headers ?? null;
  }
}

export function loginRequiredError(
  message = '每日使用需先登录 GitHub，或联系作者开号',
) {
  return new HttpError(403, 'login_required', message, {
    type: 'authentication_error',
  });
}

export class ClientClosedError extends Error {
  constructor() {
    super('client closed the connection');
    this.name = 'ClientClosedError';
  }
}

export class UpstreamTimeoutError extends Error {
  constructor(phase) {
    super(`upstream timeout (${phase})`);
    this.name = 'UpstreamTimeoutError';
    this.phase = phase;
  }
}

export class UpstreamResponseTooLargeError extends Error {
  constructor() {
    super('upstream response too large');
    this.name = 'UpstreamResponseTooLargeError';
  }
}
