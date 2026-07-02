import { defineConfig } from 'vitest/config'
import { fileURLToPath } from 'url'

// 路径别名 @/* → tests 根目录（与 tsconfig paths 对齐）
const root = fileURLToPath(new URL('.', import.meta.url))

export default defineConfig({
  resolve: {
    alias: { '@': root.replace(/\/$/, '') },
  },
  test: {
    globals: true,
    include: ['cases/**/*.test.ts'],
    testTimeout: 30000,
    hookTimeout: 30000,
    // 串行：多个 contract 共用 admin 登录态 + 清理同一批测试数据，避免并发互相干扰
    fileParallelism: false,
    sequence: { concurrent: false },
  },
})
