import { getToken } from '@/admin/libs/auth.js'
import { getBaseApi } from '@/shared/libs/backend_config.js'
import { storage, SysKeys } from '@/shared/libs/storage/index.js'

const pendingSaves = new Map()

export const queueEntitySave = (key, save) => {
  const token = getToken()
  const baseApi = getBaseApi()
  const tenantId = storage.get(SysKeys.tenantId, null)
  const assertContext = () => {
    if (getToken() !== token || getBaseApi() !== baseApi || storage.get(SysKeys.tenantId, null) !== tenantId) {
      throw new Error('登录账号或后端已切换，请重新读取记录后再保存')
    }
  }
  const previous = pendingSaves.get(key) ?? Promise.resolve()
  const operation = previous.then(async () => {
    assertContext()
    const result = await save(assertContext)
    assertContext()
    return result
  })
  const settled = operation.then(() => undefined, () => undefined)
  pendingSaves.set(key, settled)
  void settled.then(() => {
    if (pendingSaves.get(key) === settled) pendingSaves.delete(key)
  })
  return operation
}
