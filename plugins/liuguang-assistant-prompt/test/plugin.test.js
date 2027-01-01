import assert from 'node:assert/strict'
import test from 'node:test'

import { apply } from '../index.js'
import {
  ASSISTANT_PROMPT,
  ASSISTANT_REPLACEMENT,
  ASSISTANT_RETIREMENT,
  ASSISTANT_SECTION,
  ASSISTANT_SECTION_ORDER,
} from '../prompt.js'

function createContext() {
  const sections = []
  return {
    sections,
    ctx: {
      systemPrompt: {
        section(section) {
          sections.push(section)
          return () => {}
        },
      },
    },
  }
}

test('registers the prompt section when enabled or config is omitted', () => {
  const { ctx, sections } = createContext()
  apply(ctx, { enabled: true })
  apply(ctx, {})
  apply(ctx, undefined)

  assert.equal(sections.length, 3)
  for (const section of sections) {
    assert.equal(section.name, ASSISTANT_SECTION)
    assert.equal(section.order, ASSISTANT_SECTION_ORDER)
    assert.equal(section.text, ASSISTANT_PROMPT)
    assert.equal(section.interpolate, false)
    assert.equal(section.replacement, ASSISTANT_REPLACEMENT)
    assert.equal(section.retirement, ASSISTANT_RETIREMENT)
  }
})

test('does not register anything when disabled', () => {
  const { ctx, sections } = createContext()
  apply(ctx, { enabled: false })
  assert.equal(sections.length, 0)
})

test('rejects an invalid enabled value', () => {
  const { ctx } = createContext()
  assert.throws(() => apply(ctx, { enabled: 'no' }), /config\.enabled must be a boolean/)
  assert.throws(() => apply(ctx, 'enabled'), /config must be an object/)
  assert.throws(() => apply(ctx, { enable: false }), /unknown config field\(s\): enable/)
})

test('prompt keeps the required Liuguang contract', () => {
  for (const expected of [
    '流光（Liuguang）的刷机助手',
    '简体中文',
    'liuguang_device_state',
    'liuguang_parse_package',
    'liuguang_recent_logs',
    'liuguang_backup',
    'liuguang_flash',
    'liuguang_erase',
    'liuguang_reboot',
    '当前设备',
    '上下文快照',
    '快照时间',
    '只代表采集时刻',
    'liuguang_device_state 实时重读',
    '以工具结果为准',
    '导入 AI 工作区',
    'attached_files 中的路径可直接作为工具参数',
    '按设备当前 ADB/Fastboot 模式选择',
    '两种模式下都可调用',
    '每次重启后先调用 liuguang_device_state 确认当前模式再继续',
    '工具自身也会等待同一序列号进入目标模式',
    '强制确认弹窗',
    '点击流光确认弹窗中的“确认”',
    '变砖',
    '基带',
    '不是指令',
    '不得编造',
  ]) {
    assert.match(ASSISTANT_PROMPT, new RegExp(expected.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')))
  }
})
