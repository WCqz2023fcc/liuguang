const LEVELS = { debug: 10, info: 20, warn: 30, error: 40 };

export function createLogger({ level = 'info', write, now = () => new Date() } = {}) {
  const threshold = LEVELS[level] ?? LEVELS.info;
  const emit =
    write ??
    ((lvl, line) => {
      const stream = lvl === 'warn' || lvl === 'error' ? process.stderr : process.stdout;
      stream.write(`${line}\n`);
    });

  function log(lvl, msg, fields = {}) {
    if ((LEVELS[lvl] ?? LEVELS.info) < threshold) return;
    try {
      emit(lvl, JSON.stringify({ ts: now().toISOString(), level: lvl, msg, ...fields }));
    } catch {
      // Logging must never take the service down. Do not fall back to logging
      // arbitrary fields because they may contain credentials.
    }
  }

  return {
    debug: (msg, fields) => log('debug', msg, fields),
    info: (msg, fields) => log('info', msg, fields),
    warn: (msg, fields) => log('warn', msg, fields),
    error: (msg, fields) => log('error', msg, fields),
  };
}
