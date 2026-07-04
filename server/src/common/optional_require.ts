import { Logger } from '@nestjs/common'

// 按需加载可选依赖（云存储/邮件 SDK 等），未安装时抛清晰报错而非编译期硬依赖
// 仅在真正使用对应能力时调用，本地存储/默认路径不依赖任何可选包
export const optionalRequire = (moduleName: string): any => {
  try {
    return require(moduleName)
  } catch (e) {
    Logger.warn(e instanceof Error ? (e.stack || e.message) : String(e), 'OptionalRequire')
    throw new Error(`缺少可选依赖 ${moduleName}，请先安装：pnpm add ${moduleName}`)
  }
}
