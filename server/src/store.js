import fs from 'node:fs';
import path from 'node:path';
import { DatabaseSync } from 'node:sqlite';

const SCHEMA_VERSION = 2;

const SCHEMA_SQL = `
CREATE TABLE IF NOT EXISTS accounts (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  provider TEXT NOT NULL,
  subject TEXT NOT NULL,
  login TEXT NOT NULL,
  created_at TEXT NOT NULL,
  updated_at TEXT NOT NULL,
  UNIQUE(provider, subject)
);

CREATE TABLE IF NOT EXISTS devices (
  id TEXT PRIMARY KEY,
  token_hash TEXT NOT NULL UNIQUE,
  created_at TEXT NOT NULL,
  account_id INTEGER REFERENCES accounts(id) ON DELETE SET NULL
);
CREATE INDEX IF NOT EXISTS idx_devices_account ON devices(account_id);

CREATE TABLE IF NOT EXISTS oauth_flows (
  id_hash TEXT PRIMARY KEY,
  device_id TEXT NOT NULL REFERENCES devices(id) ON DELETE CASCADE,
  provider TEXT NOT NULL,
  device_code TEXT NOT NULL,
  user_code TEXT NOT NULL,
  verification_uri TEXT NOT NULL,
  interval_seconds INTEGER NOT NULL,
  expires_at INTEGER NOT NULL,
  last_polled_at INTEGER NOT NULL DEFAULT 0,
  created_at INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_oauth_flows_device ON oauth_flows(device_id);
CREATE INDEX IF NOT EXISTS idx_oauth_flows_expires ON oauth_flows(expires_at);

CREATE TABLE IF NOT EXISTS daily_usage (
  day TEXT NOT NULL,
  scope TEXT NOT NULL,
  subject TEXT NOT NULL,
  amount INTEGER NOT NULL DEFAULT 0,
  updated_at TEXT NOT NULL,
  PRIMARY KEY (day, scope, subject)
) WITHOUT ROWID;

CREATE TABLE IF NOT EXISTS shared_recipes (
  code TEXT PRIMARY KEY,
  owner_account_id INTEGER NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
  owner_device_id TEXT NOT NULL,
  name TEXT NOT NULL,
  recipe_id TEXT,
  payload TEXT NOT NULL,
  size_bytes INTEGER NOT NULL,
  created_at TEXT NOT NULL,
  expires_at TEXT NOT NULL,
  fetch_count INTEGER NOT NULL DEFAULT 0,
  last_fetched_at TEXT
);
CREATE INDEX IF NOT EXISTS idx_shared_recipes_owner ON shared_recipes(owner_account_id, created_at);
CREATE INDEX IF NOT EXISTS idx_shared_recipes_expires ON shared_recipes(expires_at);

CREATE TABLE IF NOT EXISTS shared_diagnostics (
  code_hash TEXT PRIMARY KEY,
  owner_account_id INTEGER NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
  owner_device_id TEXT NOT NULL,
  sha256 TEXT NOT NULL,
  payload BLOB NOT NULL,
  size_bytes INTEGER NOT NULL,
  created_at TEXT NOT NULL,
  expires_at TEXT NOT NULL,
  fetch_count INTEGER NOT NULL DEFAULT 0,
  last_fetched_at TEXT
);
CREATE INDEX IF NOT EXISTS idx_shared_diagnostics_owner ON shared_diagnostics(owner_account_id, created_at);
CREATE INDEX IF NOT EXISTS idx_shared_diagnostics_expires ON shared_diagnostics(expires_at);
`;

function mapDevice(row) {
  if (!row) return null;
  return {
    id: row.id,
    createdAt: row.created_at,
    accountId: row.account_id === null ? null : Number(row.account_id),
    account:
      row.account_id === null
        ? null
        : {
            id: Number(row.account_id),
            provider: row.account_provider,
            subject: row.account_subject,
            login: row.account_login,
          },
  };
}

function mapFlow(row) {
  if (!row) return null;
  return {
    idHash: row.id_hash,
    deviceId: row.device_id,
    provider: row.provider,
    deviceCode: row.device_code,
    userCode: row.user_code,
    verificationUri: row.verification_uri,
    intervalSeconds: Number(row.interval_seconds),
    expiresAt: Number(row.expires_at),
    lastPolledAt: Number(row.last_polled_at),
    createdAt: Number(row.created_at),
  };
}

function mapAccount(row) {
  if (!row) return null;
  return {
    id: Number(row.id),
    provider: row.provider,
    subject: row.subject,
    login: row.login,
    createdAt: row.created_at,
    updatedAt: row.updated_at,
  };
}

function mapSharedRecipe(row) {
  if (!row) return null;
  return {
    code: row.code,
    ownerAccountId: Number(row.owner_account_id),
    ownerDeviceId: row.owner_device_id,
    name: row.name,
    recipeId: row.recipe_id === undefined ? null : row.recipe_id,
    payload: row.payload === undefined ? null : row.payload,
    sizeBytes: Number(row.size_bytes),
    createdAt: row.created_at,
    expiresAt: row.expires_at,
    fetchCount: Number(row.fetch_count),
    lastFetchedAt: row.last_fetched_at,
  };
}

function mapSharedDiagnostic(row) {
  if (!row) return null;
  return {
    codeHash: row.code_hash,
    ownerAccountId: Number(row.owner_account_id),
    ownerDeviceId: row.owner_device_id,
    sha256: row.sha256,
    payload: row.payload === null ? null : Buffer.from(row.payload),
    sizeBytes: Number(row.size_bytes),
    createdAt: row.created_at,
    expiresAt: row.expires_at,
    fetchCount: Number(row.fetch_count),
    lastFetchedAt: row.last_fetched_at,
  };
}

function ensureDataDirectory(dbPath) {
  const directory = path.dirname(dbPath);
  const existed = fs.existsSync(directory);
  fs.mkdirSync(directory, { recursive: true, mode: 0o700 });
  if (!existed) {
    try {
      fs.chmodSync(directory, 0o700);
    } catch {
      // Best effort; the service unit also applies a 0077 umask.
    }
  }
}

export function openStore(dbPath) {
  ensureDataDirectory(dbPath);
  const db = new DatabaseSync(dbPath);
  db.exec('PRAGMA journal_mode = WAL');
  db.exec('PRAGMA synchronous = NORMAL');
  db.exec('PRAGMA busy_timeout = 5000');
  db.exec('PRAGMA foreign_keys = ON');

  const version = Number(db.prepare('PRAGMA user_version').get().user_version ?? 0);
  if (version > SCHEMA_VERSION) {
    db.close();
    throw new Error('数据库版本高于当前服务端支持的版本，请升级程序');
  }
  if (version < SCHEMA_VERSION) {
    db.exec('BEGIN IMMEDIATE');
    try {
      db.exec(SCHEMA_SQL);
      db.exec(`PRAGMA user_version = ${SCHEMA_VERSION}`);
      db.exec('COMMIT');
    } catch (error) {
      db.exec('ROLLBACK');
      db.close();
      throw error;
    }
  }
  try {
    fs.chmodSync(dbPath, 0o600);
  } catch {
    // Non-POSIX filesystems are fine; access is still restricted by the data dir.
  }
  return new Store(db);
}

export class Store {
  constructor(db) {
    this.db = db;
  }

  close() {
    this.db.close();
  }

  transaction(fn) {
    this.db.exec('BEGIN IMMEDIATE');
    try {
      const result = fn();
      this.db.exec('COMMIT');
      return result;
    } catch (error) {
      try {
        this.db.exec('ROLLBACK');
      } catch {
        // Preserve the original error.
      }
      throw error;
    }
  }

  insertDevice({ id, tokenHash, createdAt }) {
    this.db
      .prepare('INSERT INTO devices (id, token_hash, created_at) VALUES (?, ?, ?)')
      .run(id, tokenHash, createdAt);
  }

  findDeviceByTokenHash(tokenHash) {
    const row = this.db
      .prepare(
        `SELECT d.id, d.token_hash, d.created_at, d.account_id,
                a.provider AS account_provider,
                a.subject AS account_subject,
                a.login AS account_login
         FROM devices d
         LEFT JOIN accounts a ON a.id = d.account_id
         WHERE d.token_hash = ?`,
      )
      .get(tokenHash);
    return mapDevice(row);
  }

  findDeviceById(id) {
    const row = this.db
      .prepare(
        `SELECT d.id, d.token_hash, d.created_at, d.account_id,
                a.provider AS account_provider,
                a.subject AS account_subject,
                a.login AS account_login
         FROM devices d
         LEFT JOIN accounts a ON a.id = d.account_id
         WHERE d.id = ?`,
      )
      .get(id);
    return mapDevice(row);
  }

  getOrCreateAccount({ provider, subject, login, now }) {
    this.db
      .prepare(
        `INSERT INTO accounts (provider, subject, login, created_at, updated_at)
         VALUES (?, ?, ?, ?, ?)
         ON CONFLICT(provider, subject) DO UPDATE SET
           login = excluded.login,
           updated_at = excluded.updated_at`,
      )
      .run(provider, subject, login, now, now);
    const row = this.db
      .prepare('SELECT * FROM accounts WHERE provider = ? AND subject = ?')
      .get(provider, subject);
    return mapAccount(row);
  }

  findAccountById(id) {
    return mapAccount(this.db.prepare('SELECT * FROM accounts WHERE id = ?').get(id));
  }

  countDevicesForAccount(accountId) {
    const row = this.db
      .prepare('SELECT COUNT(*) AS count FROM devices WHERE account_id = ?')
      .get(accountId);
    return Number(row.count);
  }

  bindDevice({ deviceId, accountId }) {
    this.db
      .prepare('UPDATE devices SET account_id = ? WHERE id = ?')
      .run(accountId, deviceId);
  }

  unbindDevice(deviceId) {
    this.db.prepare('UPDATE devices SET account_id = NULL WHERE id = ?').run(deviceId);
  }

  deleteDevice(deviceId) {
    this.db.prepare('DELETE FROM devices WHERE id = ?').run(deviceId);
  }

  deleteOAuthFlowsForDevice(deviceId, provider) {
    this.db
      .prepare('DELETE FROM oauth_flows WHERE device_id = ? AND provider = ?')
      .run(deviceId, provider);
  }

  insertOAuthFlow(flow) {
    this.db
      .prepare(
        `INSERT INTO oauth_flows
           (id_hash, device_id, provider, device_code, user_code, verification_uri,
            interval_seconds, expires_at, last_polled_at, created_at)
         VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`,
      )
      .run(
        flow.idHash,
        flow.deviceId,
        flow.provider,
        flow.deviceCode,
        flow.userCode,
        flow.verificationUri,
        flow.intervalSeconds,
        flow.expiresAt,
        flow.lastPolledAt,
        flow.createdAt,
      );
  }

  findOAuthFlow(idHash) {
    return mapFlow(this.db.prepare('SELECT * FROM oauth_flows WHERE id_hash = ?').get(idHash));
  }

  touchOAuthFlow(idHash, lastPolledAt) {
    this.db
      .prepare('UPDATE oauth_flows SET last_polled_at = ? WHERE id_hash = ?')
      .run(lastPolledAt, idHash);
  }

  setOAuthFlowInterval(idHash, intervalSeconds, lastPolledAt) {
    this.db
      .prepare(
        'UPDATE oauth_flows SET interval_seconds = ?, last_polled_at = ? WHERE id_hash = ?',
      )
      .run(intervalSeconds, lastPolledAt, idHash);
  }

  deleteOAuthFlow(idHash) {
    this.db.prepare('DELETE FROM oauth_flows WHERE id_hash = ?').run(idHash);
  }

  deleteExpiredOAuthFlows(nowMs) {
    this.db.prepare('DELETE FROM oauth_flows WHERE expires_at <= ?').run(nowMs);
  }

  getUsage(day, scope, subject) {
    const row = this.db
      .prepare('SELECT amount FROM daily_usage WHERE day = ? AND scope = ? AND subject = ?')
      .get(day, scope, subject);
    return row ? Number(row.amount) : 0;
  }

  addUsage(day, scope, subject, amount, updatedAt) {
    if (!Number.isSafeInteger(amount) || amount <= 0) return;
    this.db
      .prepare(
        `INSERT INTO daily_usage (day, scope, subject, amount, updated_at)
         VALUES (?, ?, ?, ?, ?)
         ON CONFLICT(day, scope, subject) DO UPDATE SET
           amount = amount + excluded.amount,
           updated_at = excluded.updated_at`,
      )
      .run(day, scope, subject, amount, updatedAt);
  }

  listUsage(day) {
    return this.db
      .prepare('SELECT * FROM daily_usage WHERE day = ? ORDER BY scope, subject')
      .all(day)
      .map((row) => ({
        day: row.day,
        scope: row.scope,
        subject: row.subject,
        amount: Number(row.amount),
        updatedAt: row.updated_at,
      }));
  }

  listDevices() {
    return this.db
      .prepare(
        `SELECT d.id, d.created_at, d.account_id,
                a.provider AS account_provider,
                a.subject AS account_subject,
                a.login AS account_login
         FROM devices d
         LEFT JOIN accounts a ON a.id = d.account_id
         ORDER BY d.created_at, d.id`,
      )
      .all()
      .map(mapDevice);
  }

  listAccounts() {
    return this.db
      .prepare(
        `SELECT a.*, COUNT(d.id) AS device_count
         FROM accounts a
         LEFT JOIN devices d ON d.account_id = a.id
         GROUP BY a.id
         ORDER BY a.id`,
      )
      .all()
      .map((row) => ({ ...mapAccount(row), deviceCount: Number(row.device_count) }));
  }

  deleteExpiredShares(nowIso) {
    const recipes = this.db
      .prepare('DELETE FROM shared_recipes WHERE expires_at <= ?')
      .run(nowIso).changes;
    const diagnostics = this.db
      .prepare('DELETE FROM shared_diagnostics WHERE expires_at <= ?')
      .run(nowIso).changes;
    return { recipes: Number(recipes), diagnostics: Number(diagnostics) };
  }

  insertSharedRecipe(recipe) {
    this.db
      .prepare(
        `INSERT INTO shared_recipes
           (code, owner_account_id, owner_device_id, name, recipe_id, payload,
            size_bytes, created_at, expires_at)
         VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)`,
      )
      .run(
        recipe.code,
        recipe.ownerAccountId,
        recipe.ownerDeviceId,
        recipe.name,
        recipe.recipeId ?? null,
        recipe.payload,
        recipe.sizeBytes,
        recipe.createdAt,
        recipe.expiresAt,
      );
  }

  countSharedRecipes(ownerAccountId) {
    const row = this.db
      .prepare('SELECT COUNT(*) AS count FROM shared_recipes WHERE owner_account_id = ?')
      .get(ownerAccountId);
    return Number(row.count);
  }

  listSharedRecipes(ownerAccountId) {
    return this.db
      .prepare(
        `SELECT code, owner_account_id, owner_device_id, name, recipe_id,
                size_bytes, created_at, expires_at, fetch_count, last_fetched_at
         FROM shared_recipes
         WHERE owner_account_id = ?
         ORDER BY created_at DESC, code`,
      )
      .all(ownerAccountId)
      .map(mapSharedRecipe);
  }

  findSharedRecipeByCode(code) {
    return mapSharedRecipe(
      this.db.prepare('SELECT * FROM shared_recipes WHERE code = ?').get(code),
    );
  }

  incrementSharedRecipeFetch(code, fetchedAt) {
    this.db
      .prepare(
        `UPDATE shared_recipes
         SET fetch_count = fetch_count + 1, last_fetched_at = ?
         WHERE code = ?`,
      )
      .run(fetchedAt, code);
  }

  deleteSharedRecipe(code) {
    const result = this.db.prepare('DELETE FROM shared_recipes WHERE code = ?').run(code);
    return Number(result.changes);
  }

  insertSharedDiagnostic(diagnostic) {
    this.db
      .prepare(
        `INSERT INTO shared_diagnostics
           (code_hash, owner_account_id, owner_device_id, sha256, payload,
            size_bytes, created_at, expires_at)
         VALUES (?, ?, ?, ?, ?, ?, ?, ?)`,
      )
      .run(
        diagnostic.codeHash,
        diagnostic.ownerAccountId,
        diagnostic.ownerDeviceId,
        diagnostic.sha256,
        diagnostic.payload,
        diagnostic.sizeBytes,
        diagnostic.createdAt,
        diagnostic.expiresAt,
      );
  }

  countSharedDiagnostics(ownerAccountId) {
    const row = this.db
      .prepare('SELECT COUNT(*) AS count FROM shared_diagnostics WHERE owner_account_id = ?')
      .get(ownerAccountId);
    return Number(row.count);
  }

  findSharedDiagnosticByCodeHash(codeHash) {
    return mapSharedDiagnostic(
      this.db.prepare('SELECT * FROM shared_diagnostics WHERE code_hash = ?').get(codeHash),
    );
  }

  incrementSharedDiagnosticFetch(codeHash, fetchedAt) {
    this.db
      .prepare(
        `UPDATE shared_diagnostics
         SET fetch_count = fetch_count + 1, last_fetched_at = ?
         WHERE code_hash = ?`,
      )
      .run(fetchedAt, codeHash);
  }
}
