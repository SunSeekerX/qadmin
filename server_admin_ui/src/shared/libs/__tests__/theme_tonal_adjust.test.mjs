import assert from 'node:assert/strict'
import test from 'node:test'

import {
  THEME_BRIGHTNESS_MIN,
  THEME_BRIGHTNESS_MAX,
  DEFAULT_THEME_BRIGHTNESS,
  THEME_CONTRAST_MIN,
  THEME_CONTRAST_MAX,
  DEFAULT_THEME_CONTRAST,
  normalizeThemeBrightness,
  normalizeThemeContrast,
  computeScreenDimAlpha,
  parseColorWithAlpha,
  getLuminance,
  applyTonalAdjustToAdminTokens,
} from '../theme_tonal_adjust.js'

const EYE_CARE_LIGHT_TOKENS = {
  '--t-bg-page': '#edf0f5',
  '--t-bg-surface': '#f8fafc',
  '--t-bg-surface-alt': '#e5eaf1',
  '--t-bg-hover': '#e1e7f0',
  '--t-bg-active': '#d7e0ed',
  '--t-sidebar-bg': '#e6eaf1',
  '--t-sidebar-bg-sub': '#e6eaf1',
  '--t-sidebar-bg-hover': 'rgba(37, 99, 235, 0.075)',
  '--t-sidebar-bg-active': '#f8fafc',
  '--t-sidebar-text': '#4b5568',
  '--t-sidebar-text-active': '#1d4ed8',
  '--t-sidebar-border': 'rgba(15, 23, 42, 0.055)',
  '--t-table-header-bg': '#eff3f8',
  '--t-table-stripe-bg': '#f3f6fa',
  '--t-text-primary': '#1e293b',
  '--t-text-secondary': '#475569',
  '--t-text-muted': '#64748b',
  '--t-border': 'rgba(15, 23, 42, 0.085)',
  '--t-border-light': 'rgba(15, 23, 42, 0.05)',
  '--t-border-hover': 'rgba(15, 23, 42, 0.17)',
}

const EYE_CARE_DARK_TOKENS = {
  '--t-bg-page': '#131823',
  '--t-bg-surface': '#1b2232',
  '--t-bg-surface-alt': '#161c2a',
  '--t-bg-hover': '#222b3e',
  '--t-bg-active': '#29354d',
  '--t-sidebar-bg': '#10151f',
  '--t-sidebar-bg-sub': '#10151f',
  '--t-sidebar-bg-hover': 'rgba(96, 165, 250, 0.09)',
  '--t-sidebar-bg-active': 'rgba(96, 165, 250, 0.16)',
  '--t-sidebar-text': '#96a7c2',
  '--t-sidebar-text-active': '#93c5fd',
  '--t-sidebar-border': 'rgba(148, 174, 214, 0.08)',
  '--t-table-header-bg': '#171e2d',
  '--t-table-stripe-bg': '#181f2e',
  '--t-text-primary': '#e6edf8',
  '--t-text-secondary': '#9fb0c8',
  '--t-text-muted': '#6f819c',
  '--t-border': 'rgba(148, 174, 214, 0.13)',
  '--t-border-light': 'rgba(148, 174, 214, 0.075)',
  '--t-border-hover': 'rgba(148, 174, 214, 0.24)',
}

const SLATE_LIGHT_DARK_SIDEBAR_TOKENS = {
  ...EYE_CARE_LIGHT_TOKENS,
  '--t-sidebar-bg': '#1e293b',
  '--t-sidebar-bg-sub': '#172031',
  '--t-sidebar-text': '#94a3b8',
}

test('normalizers clamp brightness (35..115) and contrast (80..135)', () => {
  assert.equal(normalizeThemeBrightness(10), THEME_BRIGHTNESS_MIN)
  assert.equal(THEME_BRIGHTNESS_MIN, 35)
  assert.equal(normalizeThemeBrightness(999), THEME_BRIGHTNESS_MAX)
  assert.equal(normalizeThemeBrightness('invalid'), DEFAULT_THEME_BRIGHTNESS)
  assert.equal(normalizeThemeBrightness(null), DEFAULT_THEME_BRIGHTNESS)
  assert.equal(normalizeThemeContrast(20), THEME_CONTRAST_MIN)
  assert.equal(normalizeThemeContrast(200), THEME_CONTRAST_MAX)
  assert.equal(normalizeThemeContrast(null), DEFAULT_THEME_CONTRAST)
})

test('computeScreenDimAlpha uniformly dims entire viewport for <100% and disables at >=100%', () => {
  assert.equal(computeScreenDimAlpha(100), 0)
  assert.equal(computeScreenDimAlpha(115), 0)
  assert.equal(computeScreenDimAlpha(75), 0.25)
  assert.equal(computeScreenDimAlpha(50), 0.5)
  assert.equal(computeScreenDimAlpha(35), 0.65)
  assert.equal(computeScreenDimAlpha(10), 0.65)
})

test('applyTonalAdjustToAdminTokens avoids double-dimming when brightness <= 100 and lifts cleanly when > 100', () => {
  assert.deepEqual(applyTonalAdjustToAdminTokens(EYE_CARE_LIGHT_TOKENS, false, 100, 100), {})
  assert.deepEqual(applyTonalAdjustToAdminTokens(EYE_CARE_DARK_TOKENS, true, 55, 100), {})
  assert.deepEqual(applyTonalAdjustToAdminTokens(EYE_CARE_LIGHT_TOKENS, false, 35, 100), {})

  const brightLight = applyTonalAdjustToAdminTokens(EYE_CARE_LIGHT_TOKENS, false, 115, 100)
  assert.ok(
    getLuminance(brightLight['--t-bg-surface']) > getLuminance(EYE_CARE_LIGHT_TOKENS['--t-bg-surface']),
    '115% light mode lifts card surface cleanly',
  )
  const brightDark = applyTonalAdjustToAdminTokens(EYE_CARE_DARK_TOKENS, true, 115, 100)
  assert.ok(
    getLuminance(brightDark['--t-bg-surface']) > getLuminance(EYE_CARE_DARK_TOKENS['--t-bg-surface']),
    '115% dark mode lifts obsidian surface gently',
  )
})

test('light mode contrast slider (135%) widens page-vs-surface tonal gap without harsh borders', () => {
  const highContrast = applyTonalAdjustToAdminTokens(EYE_CARE_LIGHT_TOKENS, false, 100, 135)
  const baseGap = Math.abs(
    getLuminance(EYE_CARE_LIGHT_TOKENS['--t-bg-surface']) - getLuminance(EYE_CARE_LIGHT_TOKENS['--t-bg-page']),
  )
  const nextGap = Math.abs(
    getLuminance(highContrast['--t-bg-surface']) - getLuminance(highContrast['--t-bg-page']),
  )
  const borderChannels = parseColorWithAlpha(highContrast['--t-border'])
  const baseTextLum = getLuminance(EYE_CARE_LIGHT_TOKENS['--t-text-primary'])
  const nextTextLum = getLuminance(highContrast['--t-text-primary'])

  assert.ok(nextGap > baseGap, `expected wider tonal gap: ${baseGap} -> ${nextGap}`)
  assert.ok(nextTextLum < baseTextLum, 'primary ink should sharpen when contrast rises')
  assert.ok(borderChannels && borderChannels[3] <= 0.28, `border alpha must stay gentle: ${borderChannels?.[3]}`)
})

test('dark-sidebar light theme (e.g. slate) keeps dark sidebar dark while adjusting light contrast', () => {
  const adjusted = applyTonalAdjustToAdminTokens(SLATE_LIGHT_DARK_SIDEBAR_TOKENS, false, 100, 125)
  const sidebarLum = getLuminance(adjusted['--t-sidebar-bg'])
  const pageLum = getLuminance(adjusted['--t-bg-page'])
  const basePageLum = getLuminance(SLATE_LIGHT_DARK_SIDEBAR_TOKENS['--t-bg-page'])

  assert.ok(sidebarLum < 65, `dark sidebar should remain dark: ${sidebarLum}`)
  assert.ok(pageLum < basePageLum, 'light page canvas deepens gently for contrast without touching dark sidebar')
})
