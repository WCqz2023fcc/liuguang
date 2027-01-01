import assert from 'node:assert/strict';
import test from 'node:test';

import { quotaDayInfo } from '../src/quota.js';

test('quota day uses the configured time zone and resets at local midnight', () => {
  const beforeMidnight = quotaDayInfo(
    new Date('2026-12-27T15:59:59.000Z'),
    'Asia/Shanghai',
  );
  assert.equal(beforeMidnight.day, '2026-12-27');
  assert.equal(beforeMidnight.resetsAt, '2026-12-27T16:00:00.000Z');
  assert.equal(beforeMidnight.retryAfterSeconds, 1);

  const afterMidnight = quotaDayInfo(
    new Date('2026-12-27T16:00:00.000Z'),
    'Asia/Shanghai',
  );
  assert.equal(afterMidnight.day, '2026-12-28');
  assert.equal(afterMidnight.resetsAt, '2026-12-28T16:00:00.000Z');
});

test('quota day follows a DST transition at the next local midnight', () => {
  // 2026-03-08 is the US DST start date. At noon EDT, the next midnight is
  // 04:00 UTC on March 9, not 05:00 UTC.
  const info = quotaDayInfo(new Date('2026-03-08T12:00:00.000Z'), 'America/New_York');
  assert.equal(info.day, '2026-03-08');
  assert.equal(info.resetsAt, '2026-03-09T04:00:00.000Z');
});

test('quota day handles the UTC time zone directly', () => {
  const info = quotaDayInfo(new Date('2026-12-31T23:59:59.000Z'), 'UTC');
  assert.equal(info.day, '2026-12-31');
  assert.equal(info.resetsAt, '2027-01-01T00:00:00.000Z');
  assert.equal(info.retryAfterSeconds, 1);
});
