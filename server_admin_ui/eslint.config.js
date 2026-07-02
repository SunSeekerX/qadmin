import js from '@eslint/js'
import pluginVue from 'eslint-plugin-vue'
import skipFormatting from '@vue/eslint-config-prettier/skip-formatting'
import globals from 'globals'
import fs from 'node:fs'
import path from 'node:path'

// 读取 .gitignore 作为 eslint 忽略规则
const gitignorePath = path.resolve(import.meta.dirname, '.gitignore')
const gitignorePatterns = fs
  .readFileSync(gitignorePath, 'utf-8')
  .split('\n')
  .map((line) => line.trim())
  .filter((line) => line && !line.startsWith('#') && !line.startsWith('!'))

// 读取 unplugin-auto-import 生成的全局变量
const autoImportPath = path.resolve(import.meta.dirname, '.eslintrc-auto-import.json')
const autoImportGlobals = fs.existsSync(autoImportPath)
  ? JSON.parse(fs.readFileSync(autoImportPath, 'utf-8')).globals
  : {}

export default [
  {
    ignores: [
      ...gitignorePatterns,
      '**/*.sh',
      '**/*.md',
      '**/*.woff',
      '**/*.ttf',
      'public/**',
      'docs/**',
      '.husky/**',
      'bin/**',
      'Dockerfile',
      // 原 .eslintignore 独有项(flat config 不读 .eslintignore, 迁移并入此处)
      '**/auto-imports.d.ts',
      '**/my-tickets.vue',
    ],
  },
  js.configs.recommended,
  ...pluginVue.configs['flat/essential'],
  skipFormatting,
  {
    languageOptions: {
      ecmaVersion: 'latest',
      sourceType: 'module',
      globals: {
        ...globals.browser,
        ...globals.node,
        ...autoImportGlobals,
      },
    },
  },
  {
    rules: {
      'vue/multi-word-component-names': 'off',
    },
  },
]
