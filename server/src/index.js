#!/usr/bin/env node
import { createApp, SERVICE_VERSION } from './app.js';
import { loadConfig } from './config.js';
import { createLogger } from './logger.js';

process.umask(0o077);

const [major, minor] = process.versions.node.split('.').map(Number);
if (major < 22 || (major === 22 && minor < 5)) {
  console.error('liuguang-server requires Node.js 22.5 or newer.');
  process.exit(1);
}

let config;
try {
  config = loadConfig(process.env);
} catch (error) {
  console.error(`配置错误：${error.message}`);
  process.exit(1);
}

const log = createLogger({ level: config.logLevel });
for (const warning of config.warnings) log.warn('config_warning', { message: warning });

let app;
try {
  app = createApp({ config, log });
} catch (error) {
  log.error('startup_failed', { error_name: error?.name ?? 'Error' });
  process.exit(1);
}

app.server.on('error', (error) => {
  log.error('server_error', { error_name: error?.name ?? 'Error', code: error?.code });
  process.exit(1);
});

app.server.listen(config.port, config.host, () => {
  log.info('server_started', {
    version: SERVICE_VERSION,
    host: config.host,
    port: config.port,
    db_path: config.dbPath,
    quota_timezone: config.quotaTimezone,
    trust_proxy: config.trustProxy,
    upstream_configured: config.upstream.configured,
    upstream_base_url: config.upstream.baseUrl || null,
    models: config.upstream.models,
    github_configured: config.github.configured,
  });
});

let shuttingDown = false;
async function shutdown(signal) {
  if (shuttingDown) return;
  shuttingDown = true;
  log.info('server_stopping', { signal });
  try {
    await app.close();
  } catch (error) {
    log.error('shutdown_failed', { error_name: error?.name ?? 'Error' });
  }
  process.exit(0);
}

process.on('SIGTERM', () => {
  void shutdown('SIGTERM');
});
process.on('SIGINT', () => {
  void shutdown('SIGINT');
});
