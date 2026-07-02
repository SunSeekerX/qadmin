import lucide from '@iconify-json/lucide/icons.json'
import tabler from '@iconify-json/tabler/icons.json'

import svgNames from './requireIcons.js'

// 离线图标集配置: 新增 iconify 集合在此加一行 + 安装对应 @iconify-json/* 包
// type=iconify 用 <Icon> 渲染、存 prefix:name; type=svg 用本地 svg-icon 渲染、存图标名
export const ICON_SETS = [
  { prefix: 'lucide', label: 'Lucide', type: 'iconify', json: lucide, names: Object.keys(lucide.icons) },
  { prefix: 'tabler', label: 'Tabler', type: 'iconify', json: tabler, names: Object.keys(tabler.icons) },
  { prefix: 'svg', label: '本地', type: 'svg', json: null, names: svgNames },
]
