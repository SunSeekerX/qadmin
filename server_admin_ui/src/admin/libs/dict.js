import useDictStore from '@/admin/store/modules/dict.js'
import { getDicts } from '@/admin/libs/http_api.js'

/**
 * 获取字典数据
 */
export function useDict(...args) {
  const res = ref({})
  return (() => {
    args.forEach(async (dictType, index) => {
      res.value[dictType] = []
      const dicts = useDictStore().getDict(dictType)
      if (dicts) {
        res.value[dictType] = dicts
      } else {
        const resp = await getDicts(dictType)
        if (!resp) return
        res.value[dictType] = resp.data.map((p) => ({
          label: p.dictLabel,
          value: p.dictValue,
          elTagType: p.listClass,
          elTagClass: p.cssClass,
        }))
        useDictStore().setDict(dictType, res.value[dictType])
      }
    })
    return toRefs(res.value)
  })()
}
