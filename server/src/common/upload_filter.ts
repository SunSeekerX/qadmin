import { ApiException } from 'src/common/types'

export const UPLOAD_MAX_FILE_SIZE = 20 * 1024 * 1024

// 扩展名白名单过滤工厂：非白名单一律拒绝（含无扩展名）
const makeExtFilter = (allowed: Set<string>) => (_req: any, file: any, callback: (error: Error | null, acceptFile: boolean) => void) => {
  const name = String(file?.originalname || '')
  const dot = name.lastIndexOf('.')
  const ext = dot >= 0 ? name.slice(dot + 1).toLowerCase() : ''
  if (allowed.has(ext)) return callback(null, true)
  callback(new ApiException(`不支持的上传文件类型: ${ext ? '.' + ext : '无扩展名'}`), false)
}

// 通用上传白名单：图片 + 常见文档；显式挡 .html/.svg/.js/可执行等（同源静态托管下可被利用做 XSS/钓鱼）
export const uploadFileFilter = makeExtFilter(new Set([
  'jpg', 'jpeg', 'png', 'gif', 'webp', 'bmp', 'ico',
  'pdf', 'doc', 'docx', 'xls', 'xlsx', 'ppt', 'pptx', 'csv', 'txt', 'zip',
]))

// 用户导入等场景：只允许 Excel / CSV
export const excelImportFilter = makeExtFilter(new Set(['xlsx', 'xls', 'csv']))
