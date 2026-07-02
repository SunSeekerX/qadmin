import { createI18n } from 'vue-i18n'

import zhCN from './locales/zh-CN.json'
import en from './locales/en.json'
import zhHK from './locales/zh-HK.json'
import zhTW from './locales/zh-TW.json'
import ru from './locales/ru.json'

export const locales = [
  { code: 'zh-CN', name: '简体中文', flag: '🇨🇳' },
  { code: 'en', name: 'English', flag: '🇺🇸' },
  { code: 'zh-HK', name: '繁體中文(香港)', flag: '🇭🇰' },
  { code: 'zh-TW', name: '繁體中文(台灣)', flag: '🇹🇼' },
  { code: 'ru', name: 'Русский', flag: '🇷🇺' },
]

// client 端语言偏好用 raw localStorage（与 theme 层 keyQuery* 同风格，不进 schema 登记）
const LANG_KEY = 'qadminClientLang'
const storage = typeof window !== 'undefined' && window.localStorage ? window.localStorage : null

const getSavedLocale = () => {
  const saved = storage?.getItem(LANG_KEY)
  if (saved && locales.some((l) => l.code === saved)) return saved
  return 'zh-CN'
}

export const saveLocale = (code) => storage?.setItem(LANG_KEY, code)

export const i18n = createI18n({
  legacy: false,
  locale: getSavedLocale(),
  fallbackLocale: 'zh-CN',
  messages: { 'zh-CN': zhCN, en, 'zh-HK': zhHK, 'zh-TW': zhTW, ru },
})

export const useClientI18n = () => ({ i18n, locales, saveLocale })
