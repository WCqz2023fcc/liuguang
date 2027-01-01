import {
  ASSISTANT_PROMPT,
  ASSISTANT_REPLACEMENT,
  ASSISTANT_RETIREMENT,
  ASSISTANT_SECTION,
  ASSISTANT_SECTION_ORDER,
} from './prompt.js'

/** Plugin display name used by the Loader. */
export const name = 'liuguang-assistant-prompt'

/** Contribute only when the prompt registry is available. */
export const inject = ['systemPrompt']

/**
 * Validate config in `apply` instead of importing a schema library. This
 * keeps the bundle dependency-free and loadable offline. Unknown keys are
 * rejected so a typo such as `enable: false` cannot silently leave the
 * prompt active.
 */
function readEnabled(config) {
  if (config === undefined || config === null) return true
  if (typeof config !== 'object' || Array.isArray(config)) {
    throw new TypeError('liuguang-assistant-prompt: config must be an object with an optional boolean enabled field')
  }
  const unknown = Object.keys(config).filter(key => key !== 'enabled')
  if (unknown.length > 0) {
    throw new TypeError(`liuguang-assistant-prompt: unknown config field(s): ${unknown.join(', ')}`)
  }
  if (config.enabled === undefined) return true
  if (typeof config.enabled !== 'boolean') {
    throw new TypeError('liuguang-assistant-prompt: config.enabled must be a boolean')
  }
  return config.enabled
}

/**
 * Register the Liuguang instructions for the current scope. The global
 * registration made here reaches every session in this profile; Cordis
 * removes it when the plugin unloads or its config turns enabled off.
 */
export function apply(ctx, config) {
  if (!readEnabled(config)) return

  ctx.systemPrompt.section({
    name: ASSISTANT_SECTION,
    order: ASSISTANT_SECTION_ORDER,
    text: ASSISTANT_PROMPT,
    interpolate: false,
    replacement: ASSISTANT_REPLACEMENT,
    retirement: ASSISTANT_RETIREMENT,
  })
}
