// [人工决策-2026-06-21 14:13:59] 入口文件:副作用导入顺序敏感(theme_boot 必须最先防闪屏、CSS 层叠、virtual:svg-icons-register),不适用导入分组规范,保持现状
import '@/admin/libs/theme_boot.js' // 必须最先：mount 前同步落地主题，消除刷新闪烁
import { createApp } from 'vue'
import ElementPlus from 'element-plus'
import zhCn from 'element-plus/dist/locale/zh-cn.mjs'
import { addCollection, Icon } from '@iconify/vue'
import 'element-plus/dist/index.css'
import 'element-plus/theme-chalk/dark/css-vars.css'
import '@/admin/assets/styles/index.scss' // global css
import 'element-plus/theme-chalk/index.css'
import 'virtual:uno.css'

import { ICON_SETS } from '@/admin/components/IconSelect/iconSets.js'
import { download } from '@/admin/libs/request.js'
import SvgIcon from '@/admin/components/SvgIcon/index.vue'
import MenuIcon from '@/admin/components/MenuIcon/index.vue'
import elementIcons from '@/admin/components/SvgIcon/svgicon.js'
import { useDict } from '@/admin/libs/dict.js'
import { storage, SysKeys } from '@/shared/libs/storage/index.js'
import * as utils from '@/admin/libs/utils.js'
import { startVersionCheck } from '@/shared/libs/version_check.js'
// 分页组件
import Pagination from '@/admin/components/Pagination/index.vue'
// 自定义表格工具组件
import RightToolbar from '@/admin/components/RightToolbar/index.vue'
// 富文本组件
import Editor from '@/admin/components/Editor/index.vue'
// 文件上传组件
import FileUpload from '@/admin/components/FileUpload/index.vue'
// 图片上传组件
import ImageUpload from '@/admin/components/ImageUpload/index.vue'
// 图片预览组件
import ImagePreview from '@/admin/components/ImagePreview/index.vue'
// 自定义树选择组件
import TreeSelect from '@/admin/components/TreeSelect/index.vue'
// 字典标签组件
import DictTag from '@/admin/components/DictTag/index.vue'
import App from './App.vue'
import store from './store/index.js'
import router from './router/index.js'
import directive from './directive/index.js' // directive
// 注册指令

// svg图标
import 'virtual:svg-icons-register'
import './permission.js' // permission control

const app = createApp(App)

// 离线注册 iconify 图标集, 让 <Icon icon="prefix:name" /> 不走网络
ICON_SETS.filter((set) => set.json).forEach((set) => addCollection(set.json))

// 全局方法挂载
app.config.globalProperties.useDict = useDict
app.config.globalProperties.download = download
app.config.globalProperties.parseTime = utils.parseTime
app.config.globalProperties.resetForm = utils.resetForm
app.config.globalProperties.handleTree = utils.handleTree
app.config.globalProperties.addDateRange = utils.addDateRange
app.config.globalProperties.selectDictLabel = utils.selectDictLabel
app.config.globalProperties.selectDictLabels = utils.selectDictLabels

// 全局组件挂载
app.component('DictTag', DictTag)
app.component('Pagination', Pagination)
app.component('TreeSelect', TreeSelect)
app.component('FileUpload', FileUpload)
app.component('ImageUpload', ImageUpload)
app.component('ImagePreview', ImagePreview)
app.component('RightToolbar', RightToolbar)
app.component('Editor', Editor)

app.use(router)
app.use(store)
app.use(elementIcons)
app.component('svg-icon', SvgIcon)
app.component('menu-icon', MenuIcon)
app.component('Icon', Icon)

directive(app)

// 使用element-plus 并且设置全局的大小
app.use(ElementPlus, {
  locale: zhCn,
  // 支持 large、default、small
  size: storage.get(SysKeys.size, 'default'),
})

app.mount('#app')

// 生产环境轮询 build-info.txt，发现新版本提示刷新（dev 不跑，见 version_check.js）
startVersionCheck()
