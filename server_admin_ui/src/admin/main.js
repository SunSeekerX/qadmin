import { configureClientErrorReporter } from '@/shared/libs/client_error_reporter.js'
import { configureFrontendObservability } from '@/shared/libs/frontend_observability.js'
import { env } from '@/shared/libs/env.js'
import { getBaseApi } from '@/shared/libs/backend_config.js'
// [人工决策-2026-06-21 14:13:59] 入口文件:副作用导入顺序敏感(theme_boot 必须最先防闪屏、CSS 层叠、virtual:svg-icons-register),不适用导入分组规范,保持现状
import '@/admin/libs/theme_boot.js' // 必须最先：mount 前同步落地主题，消除刷新闪烁
import { createApp, computed } from 'vue'
import { ElMessageBox, ElDialog, makeInstaller } from 'element-plus'
import epComponents from 'element-plus/es/component.mjs'
import epPlugins from 'element-plus/es/plugin.mjs'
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
import useAppStore from './store/modules/app.js'
import router from './router/index.js'
import directive from './directive/index.js' // directive
import { filterScopeDirective } from '@/admin/libs/filter_scope_directive.js'
import { configDiffDirective } from '@/admin/libs/config_diff_directive.js'
import ElDialogMaskLock from '@/admin/components/el_dialog_mask_lock.vue'
import { installDialogMaskLock } from '@/admin/libs/dialog_mask_lock.js'
// 注册指令

// svg图标
import 'virtual:svg-icons-register'
import { installPermissions } from './permission.js'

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

configureFrontendObservability({ app, router, appName: 'admin', getBase: getBaseApi })
installPermissions()
app.use(router)
app.use(store)
app.use(elementIcons)
app.component('svg-icon', SvgIcon)
app.component('menu-icon', MenuIcon)
app.component('Icon', Icon)

directive(app)
app.directive('filter-scope', filterScopeDirective)
app.directive('config-diff', configDiffDirective)

// 组件尺寸唯一收口: 传 computed 而非普通对象 —— provideGlobalConfig 内部是 unref(config),
// 所以 app 级 provide 跟着响应式, 切挡位后「组件树」与「函数式服务」一起变。
// 必须在这里(而不是 App.vue 的 el-config-provider): ElMessage/ElMessageBox/ElNotification/ElLoading
// 这四个是函数式服务, install 时把 _context = app._context 一次性固定, 渲染时 appContext 走的是
// app 级 provides, 组件树里再套 el-config-provider 它们看不见 —— 曾因此切挡位后弹窗尺寸不跟随。
// (这四个走 useGlobalComponentSettings 读 configProviderContextKey, 其余 26 个组件走 SIZE_INJECTION_KEY, 两者都由这一处 provide)
// 默认标准档, 由后台显示默认配置控制.
const appStore = useAppStore()
// 排除原生 ElDialog 再注册遮罩锁包装，避免 Vue "already been registered" 警告；同时保留 plugins(v-loading/Message 等)
const epWithoutDialog = makeInstaller([
  ...epComponents.filter((c) => c !== ElDialog && c?.name !== 'ElDialog'),
  ...epPlugins,
])
app.use(epWithoutDialog, computed(() => ({ locale: zhCn, size: appStore.size })))
app.component('ElDialog', ElDialogMaskLock)
app.component('el-dialog', ElDialogMaskLock)
installDialogMaskLock(ElMessageBox)

configureClientErrorReporter({ appName: 'admin', appInstance: app, router, getBase: getBaseApi, release: env.buildHash || env.appVersion })
app.mount('#app')

// 生产环境轮询 build-info.txt，发现新版本提示刷新（dev 不跑，见 version_check.js）
startVersionCheck()
