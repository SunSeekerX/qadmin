# CLAUDE.md - src/client

## 禁止使用 Element Plus

- 本目录（客户端前台）一律禁止使用 Element Plus：不 import element-plus（含 CSS/locale），不用 el-* / <ElXxx> 组件，不用 ElMessage/ElMessageBox/ElNotification/ElLoading 等 API，不用 --el-* CSS 变量
- 客户端 UI 用 UnoCSS 原子类 + 本目录自研组件（components/）实现，主题走 theme/ 体系
- 本规则仅限 src/client；管理端（src/ 其余目录）照常使用 Element Plus

## 后端切换与故障态

- client 的后端选择与 admin 后台各自独立：本目录一律用 getClientBaseApi()（shared/libs/backend_config.js 的 client 分区），禁止用 admin 侧的 getBaseApi()。两套 storage key 分开登记，首次访问由 migrateClientKey 从 admin key 拷一份
- 新增 client 页发请求必须套故障闸门：createHttp(...) 外面包一层 gateHttp(http, clientBackendUnavailable)（shared/libs/backend_state.js）。后端不可达时它短路请求并拉起 App.vue 常驻的 backend_unavailable.vue 蒙层，不套的话页面只会显示空数据、看不出是后端挂了
- 新增 client 页的控件坞一律传 show-backend，让访客能自己换一个能用的后端；坞的各 show* prop 默认全开、showBackend 默认关（首页另需 :show-home="false"）
