# qadmin 前端交互与分页规则

修改界面、表单或分页行为时读取。以下 Element Plus 尺寸和分页条款用于管理端；client 另读 server_admin_ui/src/client/CLAUDE.md，不将管理端组件或偏好策略套给客户端。

- 前端 CSS 优先用原子 CSS（Tailwind）：能用原子类（flex、mb-4、text-sm、任意值类 text-[var(--xxx)] 等）就用原子类直接写在模板上，不新增 <style scoped>。仅当原子类表达不了（复杂选择器、::v-deep、关键帧动画、:deep() 穿透组件库样式）才写 scss；改现有 scss 文件时跟随现有风格
- 组件尺寸禁止写死 [人工决策-2026-07-30]：Element Plus 尺寸单点收口在 main.js 的 app.use(ElementPlus, computed(() => ({ size: appStore.size })))——必须传 computed 不传普通对象，因为 ElMessage/ElMessageBox/ElNotification/ElLoading 四个函数式服务 install 时把 _context 固定到 app._context，只在组件树里套 el-config-provider 它们看不见、切挡位后弹窗尺寸不跟随。默认 small=后台紧凑设计语言。禁止在组件上写 size="small|default"、禁止 el-pagination 的 small 布尔属性、禁止封装组件给 size prop 具体兜底值（自造件要按挡位变形就用 element-plus 的 useFormSize() 逐级回落）。唯一例外 size="large"（登录/注册页刻意大控件）。判据是「这个属性会不会盖掉全局值」，不是「现在看着对不对」。与 llysc/pi_node 同源同规则
- 交互控件宽度用 field-w-N 不用 w-N [人工决策-2026-07-30]：换档时 EP 的横向 padding 与字号一起长（select 16→24→32px、字 12→14px），硬上限 w-N 会截断占位符与选项文本。凡输入/选择类控件（el-input/el-select/el-input-number/el-date-picker 及其封装）的宽度写 field-w-28 或 field-w-[200px]，随 --admin-field-scale 等比缩放；纯展示容器（div/span）仍用 w-N。推导与系数见 tokens/_base.scss。el-table-column 列宽有意不缩放（放大档靠 EP 自带换行/tooltip 优雅降级）
- 后台密集表格与筛选条豁免全局「文字最小 14px」[人工决策-2026-07-30]：默认 small 档 = EP 原生 12px，后台是高信息密度的术业界面，一屏行数优先；用户要大字号自己切尺寸开关
- 长表单配置页(内容超一屏、保存在底部)保存按钮统一用共享件 server_admin_ui/src/admin/views/biz/components/save_fab.vue：作为内容区顶部第一个元素进文档流占位，sticky 吸附滚动容器顶常驻右侧；禁止 fixed 挂视口、禁止把保存埋在表单尾部；坑=el-tabs__content 是 overflow:hidden，pane 内 sticky 失效退化为普通行。侧边导航 side_tab_nav.vue 顶部带吸顶「当前 tab 指示 + 定位」pill（点击滚动定位激活项），自 llysc 同步 [人工决策-2026-07-16]

## 分页器（挡位配置 + 按位置记忆）[人工决策-2026-06-11 16:00:39]

- 挡位全集 10/20/30/50/100/200/300/500/1000；实际显示哪些挡位由系统配置 key pagination_page_sizes_admin 控制（系统配置页可改），配置缺失/非法时前端用全集兜底
- 保存语义 [人工决策-2026-06-11 17:31:00]：本项目纯管理后台无用户侧，偏好只用单一表 sys_ui_pref（登录用户存 DB，跨设备生效）；不做匿名 localStorage 路径，不做用户自定义挡位
- 按位置记忆：每个分页位置一个唯一 storage key（<域>:<位置> 风格，按 views 路径取名，如 system:user、monitor:job、system:dict_data），用户切换挡位后记住该位置的选择，下次进入用记忆值
- 机制 src/utils/page_pref.js：登录后 permission.js 拉一次（挡位配置 + 偏好映射）；页面 pageSize 初始化必须包 pagePref.initPageSize('<key>', 默认值)；统一分页组件 <pagination> 传 storage-key 自动保存；裸 el-pagination 绑 :page-sizes="pagePref.pageSizes" + @size-change 调 pagePref.savePageSize
- 新增表格分页必须接入：initPageSize + storage-key（或 el-pagination 三件套）；禁止再写死 :page-sizes="[...]"
- 切换挡位后必须重查：已用 @pagination 回调的天然满足（size-change 只做保存）；只有 @current-change 的要在 size-change 中回第 1 页并重拉
