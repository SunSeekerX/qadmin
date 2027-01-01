import { addCollection } from '@iconify/vue'
import { reactive, ref } from 'vue'

const svgModules = import.meta.glob('./../../components/SvgIcon/svg/*.svg')
const svgNames = Object.keys(svgModules)
  .map((path) => path.match(/\/([^/]+)\.svg$/)?.[1])
  .filter(Boolean)

const loaders = {
  lucide: () => import('@iconify-json/lucide/icons.json'),
  tabler: () => import('@iconify-json/tabler/icons.json'),
}

export const iconSetVersion = ref(0)

// 离线图标集配置：完整 iconify 图标集按需懒加载，避免首屏打包 3MB+ 全量 JSON
export const ICON_SETS = reactive([
  { prefix: 'lucide', label: 'Lucide', type: 'iconify', loaded: false, loading: false, names: [] },
  { prefix: 'tabler', label: 'Tabler', type: 'iconify', loaded: false, loading: false, names: [] },
  { prefix: 'svg', label: '本地', type: 'svg', loaded: true, loading: false, names: svgNames },
])

const pendingLoads = new Map()

export async function ensureIconSet(prefix) {
  const set = ICON_SETS.find((item) => item.prefix === prefix)
  if (!set || set.type !== 'iconify' || set.loaded) return set
  if (pendingLoads.has(prefix)) return pendingLoads.get(prefix)
  const loader = loaders[prefix]
  if (!loader) return set
  set.loading = true
  const task = loader()
    .then((mod) => {
      const json = mod.default || mod
      addCollection(json)
      set.names = Object.keys(json.icons || {})
      set.loaded = true
      iconSetVersion.value += 1
      return set
    })
    .finally(() => {
      set.loading = false
      pendingLoads.delete(prefix)
    })
  pendingLoads.set(prefix, task)
  return task
}
