import { HttpError } from './errors.js';
import {
  generateFlowId,
  isPlainObject,
  sha256Hex,
} from './util.js';

const PROVIDER = 'github';
const GITHUB_USER_AGENT = 'liuguang-server/0.1';
const GITHUB_API_VERSION = '2022-11-28';

export function publicAccount(device, maxDevices) {
  if (!device.account) {
    return {
      bound: false,
      provider: null,
      login: null,
      max_devices: maxDevices,
    };
  }
  return {
    bound: true,
    provider: device.account.provider,
    login: device.account.login,
    max_devices: maxDevices,
  };
}

function requireNonEmptyString(value, maxLength = 2048) {
  return typeof value === 'string' && value.length > 0 && value.length <= maxLength;
}

function positiveInteger(value) {
  return typeof value === 'number' && Number.isInteger(value) && value > 0 ? value : null;
}

function safeVerificationUri(value) {
  if (!requireNonEmptyString(value, 2048)) return null;
  try {
    const url = new URL(value);
    if (url.protocol !== 'http:' && url.protocol !== 'https:') return null;
    return url.toString();
  } catch {
    return null;
  }
}

export class GithubOAuth {
  constructor({ config, store, fetchImpl, log, now }) {
    this.config = config;
    this.store = store;
    this.fetchImpl = fetchImpl;
    this.log = log;
    this.now = now;
  }

  get configured() {
    return this.config.github.configured;
  }

  pendingResponse(flow, flowId, nowMs, retryAfterSeconds) {
    return {
      status: 'pending',
      flow_id: flowId,
      user_code: flow.userCode,
      verification_uri: flow.verificationUri,
      expires_in: Math.max(1, Math.floor((flow.expiresAt - nowMs) / 1000)),
      interval: flow.intervalSeconds,
      retry_after: retryAfterSeconds ?? flow.intervalSeconds,
    };
  }

  githubHeaders(extra = {}) {
    return {
      Accept: 'application/json',
      'User-Agent': GITHUB_USER_AGENT,
      ...extra,
    };
  }

  async requestDeviceCode() {
    const { clientId, scope, oauthBaseUrl, timeoutMs } = this.config.github;
    const form = new URLSearchParams({ client_id: clientId });
    if (scope) form.set('scope', scope);
    let response;
    try {
      response = await this.fetchImpl(`${oauthBaseUrl}/login/device/code`, {
        method: 'POST',
        headers: this.githubHeaders({
          'Content-Type': 'application/x-www-form-urlencoded',
        }),
        body: form.toString(),
        signal: AbortSignal.timeout(timeoutMs),
      });
    } catch (error) {
      this.log.warn('github_device_code_failed', { error_name: error?.name ?? 'Error' });
      throw new HttpError(502, 'github_unavailable', 'GitHub 登录服务暂时不可用');
    }
    if (!response.ok) {
      this.log.warn('github_device_code_failed', { status: response.status });
      throw new HttpError(502, 'github_unavailable', 'GitHub 登录服务暂时不可用');
    }
    let data;
    try {
      data = await response.json();
    } catch {
      throw new HttpError(502, 'github_unavailable', 'GitHub 登录服务返回了无效响应');
    }
    if (!isPlainObject(data)) {
      throw new HttpError(502, 'github_unavailable', 'GitHub 登录服务返回了无效响应');
    }
    if (data.error) {
      this.log.warn('github_device_code_failed', {
        error_code: typeof data.error === 'string' ? data.error.slice(0, 80) : 'unknown',
      });
      throw new HttpError(502, 'github_oauth_failed', 'GitHub 登录服务拒绝了请求');
    }
    const verificationUri = safeVerificationUri(data.verification_uri);
    const expiresIn = positiveInteger(data.expires_in);
    const interval = positiveInteger(data.interval);
    if (
      !requireNonEmptyString(data.device_code, 512) ||
      !requireNonEmptyString(data.user_code, 200) ||
      !verificationUri ||
      !expiresIn ||
      !interval ||
      expiresIn > 24 * 60 * 60 ||
      interval > 300
    ) {
      throw new HttpError(502, 'github_unavailable', 'GitHub 登录服务返回了无效响应');
    }
    return {
      deviceCode: data.device_code,
      userCode: data.user_code,
      verificationUri,
      expiresIn,
      interval,
    };
  }

  async startFlow(device) {
    if (!this.configured) {
      throw new HttpError(503, 'github_not_configured', 'GitHub 登录暂未启用');
    }
    if (device.account) {
      throw new HttpError(409, 'device_already_bound', '当前设备已绑定 GitHub 账号，请先解除绑定');
    }
    const nowMs = this.now().getTime();
    const code = await this.requestDeviceCode();
    const flowId = generateFlowId();
    const flow = {
      idHash: sha256Hex(flowId),
      deviceId: device.id,
      provider: PROVIDER,
      deviceCode: code.deviceCode,
      userCode: code.userCode,
      verificationUri: code.verificationUri,
      intervalSeconds: code.interval,
      expiresAt: nowMs + code.expiresIn * 1000,
      lastPolledAt: 0,
      createdAt: nowMs,
    };
    this.store.transaction(() => {
      this.store.deleteExpiredOAuthFlows(nowMs);
      this.store.deleteOAuthFlowsForDevice(device.id, PROVIDER);
      this.store.insertOAuthFlow(flow);
    });
    return this.pendingResponse(flow, flowId, nowMs, code.interval);
  }

  async exchangeDeviceCode(deviceCode) {
    const { clientId, oauthBaseUrl, timeoutMs } = this.config.github;
    const form = new URLSearchParams({
      client_id: clientId,
      device_code: deviceCode,
      grant_type: 'urn:ietf:params:oauth:grant-type:device_code',
    });
    let response;
    try {
      response = await this.fetchImpl(`${oauthBaseUrl}/login/oauth/access_token`, {
        method: 'POST',
        headers: this.githubHeaders({
          'Content-Type': 'application/x-www-form-urlencoded',
        }),
        body: form.toString(),
        signal: AbortSignal.timeout(timeoutMs),
      });
    } catch (error) {
      this.log.warn('github_token_exchange_failed', { error_name: error?.name ?? 'Error' });
      throw new HttpError(502, 'github_unavailable', 'GitHub 登录服务暂时不可用');
    }
    let data;
    try {
      data = await response.json();
    } catch {
      throw new HttpError(502, 'github_unavailable', 'GitHub 登录服务返回了无效响应');
    }
    if (!isPlainObject(data)) {
      throw new HttpError(502, 'github_unavailable', 'GitHub 登录服务返回了无效响应');
    }
    if (!response.ok && !data.error) {
      this.log.warn('github_token_exchange_failed', { status: response.status });
      throw new HttpError(502, 'github_unavailable', 'GitHub 登录服务暂时不可用');
    }
    return data;
  }

  async fetchGithubUser(accessToken) {
    const { apiBaseUrl, timeoutMs } = this.config.github;
    let response;
    try {
      response = await this.fetchImpl(`${apiBaseUrl}/user`, {
        method: 'GET',
        headers: this.githubHeaders({
          Authorization: `Bearer ${accessToken}`,
          Accept: 'application/vnd.github+json',
          'X-GitHub-Api-Version': GITHUB_API_VERSION,
        }),
        signal: AbortSignal.timeout(timeoutMs),
      });
    } catch (error) {
      this.log.warn('github_user_fetch_failed', { error_name: error?.name ?? 'Error' });
      throw new HttpError(502, 'github_unavailable', 'GitHub 登录服务暂时不可用');
    }
    if (!response.ok) {
      this.log.warn('github_user_fetch_failed', { status: response.status });
      throw new HttpError(502, 'github_unavailable', 'GitHub 登录服务暂时不可用');
    }
    let data;
    try {
      data = await response.json();
    } catch {
      throw new HttpError(502, 'github_unavailable', 'GitHub 登录服务返回了无效响应');
    }
    if (!isPlainObject(data) || data.id === undefined || data.id === null) {
      throw new HttpError(502, 'github_unavailable', 'GitHub 登录服务返回了无效响应');
    }
    const subject = String(data.id);
    const login = typeof data.login === 'string' ? data.login : '';
    if (
      !/^[0-9]{1,30}$/.test(subject) ||
      !requireNonEmptyString(login, 200) ||
      /[\s\u0000-\u001f\u007f]/.test(login)
    ) {
      throw new HttpError(502, 'github_unavailable', 'GitHub 登录服务返回了无效响应');
    }
    return { subject, login };
  }

  async bindAccount(device, accountInfo, flowIdHash) {
    const nowIso = this.now().toISOString();
    const result = this.store.transaction(() => {
      const currentDevice = this.store.findDeviceById(device.id);
      if (!currentDevice) {
        return { status: 'device_missing' };
      }
      if (currentDevice.accountId !== null) {
        if (currentDevice.account.subject === accountInfo.subject) {
          const account = this.store.getOrCreateAccount({
            provider: PROVIDER,
            subject: accountInfo.subject,
            login: accountInfo.login,
            now: nowIso,
          });
          this.store.deleteOAuthFlow(flowIdHash);
          return { status: 'already', account };
        }
        this.store.deleteOAuthFlow(flowIdHash);
        return { status: 'device_bound' };
      }
      const account = this.store.getOrCreateAccount({
        provider: PROVIDER,
        subject: accountInfo.subject,
        login: accountInfo.login,
        now: nowIso,
      });
      const count = this.store.countDevicesForAccount(account.id);
      if (count >= this.config.accountMaxDevices) {
        this.store.deleteOAuthFlow(flowIdHash);
        return { status: 'limit_reached', account };
      }
      this.store.bindDevice({ deviceId: device.id, accountId: account.id });
      this.store.deleteOAuthFlow(flowIdHash);
      return { status: 'bound', account };
    });

    if (result.status === 'bound' || result.status === 'already') {
      return result.account;
    }
    if (result.status === 'limit_reached') {
      throw new HttpError(
        409,
        'account_device_limit',
        `该 GitHub 账号最多绑定 ${this.config.accountMaxDevices} 台设备`,
      );
    }
    if (result.status === 'device_bound') {
      throw new HttpError(409, 'device_already_bound', '该设备已绑定其他 GitHub 账号，请先解除绑定');
    }
    throw new HttpError(404, 'device_not_found', '设备不存在');
  }

  async pollFlow(device, flowId) {
    if (!this.configured) {
      throw new HttpError(503, 'github_not_configured', 'GitHub 登录暂未启用');
    }
    if (!requireNonEmptyString(flowId, 200)) {
      throw new HttpError(400, 'invalid_flow_id', '缺少 flow_id');
    }
    if (device.account) {
      throw new HttpError(409, 'device_already_bound', '当前设备已绑定 GitHub 账号，请先解除绑定');
    }
    const idHash = sha256Hex(flowId);
    const flow = this.store.findOAuthFlow(idHash);
    if (!flow || flow.deviceId !== device.id) {
      throw new HttpError(404, 'github_flow_not_found', 'GitHub 登录流程不存在，请重新发起');
    }
    const nowMs = this.now().getTime();
    if (flow.expiresAt <= nowMs) {
      this.store.deleteOAuthFlow(idHash);
      throw new HttpError(410, 'github_flow_expired', 'GitHub 授权已过期，请重新发起登录');
    }

    const elapsed = nowMs - flow.lastPolledAt;
    if (flow.lastPolledAt > 0 && elapsed < flow.intervalSeconds * 1000) {
      const retryAfter = Math.max(1, Math.ceil((flow.intervalSeconds * 1000 - elapsed) / 1000));
      return this.pendingResponse(flow, flowId, nowMs, retryAfter);
    }

    // Record the poll before the outbound call so concurrent polls cannot
    // hammer GitHub and so the client can be told when to poll again.
    this.store.touchOAuthFlow(idHash, nowMs);
    flow.lastPolledAt = nowMs;

    const token = await this.exchangeDeviceCode(flow.deviceCode);
    if (token.error) {
      const errorCode = typeof token.error === 'string' ? token.error : '';
      if (errorCode === 'authorization_pending') {
        return this.pendingResponse(flow, flowId, nowMs, flow.intervalSeconds);
      }
      if (errorCode === 'slow_down') {
        const intervalSeconds = flow.intervalSeconds + 5;
        this.store.setOAuthFlowInterval(idHash, intervalSeconds, nowMs);
        flow.intervalSeconds = intervalSeconds;
        return this.pendingResponse(flow, flowId, nowMs, intervalSeconds);
      }
      if (errorCode === 'expired_token' || errorCode === 'bad_verification_code') {
        this.store.deleteOAuthFlow(idHash);
        throw new HttpError(410, 'github_flow_expired', 'GitHub 授权已过期，请重新发起登录');
      }
      if (errorCode === 'access_denied') {
        this.store.deleteOAuthFlow(idHash);
        throw new HttpError(403, 'github_access_denied', 'GitHub 授权被取消');
      }
      this.log.warn('github_token_exchange_failed', {
        error_code: errorCode.slice(0, 80) || 'unknown',
      });
      throw new HttpError(502, 'github_oauth_failed', 'GitHub 登录失败，请稍后重试');
    }
    if (!requireNonEmptyString(token.access_token, 4096) || /[\r\n\u0000-\u001f\u007f]/.test(token.access_token)) {
      this.store.deleteOAuthFlow(idHash);
      throw new HttpError(502, 'github_oauth_failed', 'GitHub 登录失败，请稍后重试');
    }

    let accountInfo;
    try {
      accountInfo = await this.fetchGithubUser(token.access_token);
    } catch (error) {
      // The device code is single-use; make the client start a fresh flow.
      this.store.deleteOAuthFlow(idHash);
      throw error;
    }
    const account = await this.bindAccount(device, accountInfo, idHash);
    return {
      status: 'bound',
      account: publicAccount({ account }, this.config.accountMaxDevices),
    };
  }

  unbind(device) {
    this.store.transaction(() => {
      this.store.unbindDevice(device.id);
      this.store.deleteOAuthFlowsForDevice(device.id, PROVIDER);
    });
    return {
      status: 'unbound',
      account: publicAccount({}, this.config.accountMaxDevices),
    };
  }
}
