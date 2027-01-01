// src/admin/libs/table_popper.js
// 表格弹层单实例复用：整表共用 1 个 tooltip / 1 个 popconfirm，替代每行每个单元格各建一份
//
// 为什么要有这层：
//   el-tooltip / el-popconfirm / el-popover 都是「99% 时间不可见、却在初始渲染就占一份组件实例」。
//   kiro_keys 一行有 5 tooltip + 3 popover + 3 popconfirm，100 行 = 1100 个常年隐身的组件实例。
//   更坑的是 el-popover 与 el-dropdown 的 persistent 默认是 true（tooltip/popconfirm 默认 false），
//   所以 popover 里那张「按模型统计」表（thead + v-for 模型行 + tfoot）在初始渲染就为每一行建好了，
//   鼠标从没碰过也建。
//
// 做法与 Element Plus 自己一致：EP 的 show-overflow-tooltip 就是这么实现的
//   （table/src/util.mjs createTablePopper：hover 时才 createVNode(ElTooltip, { virtualTriggering, virtualRef })，
//     且 removePopper.trigger === trigger 时复用同一实例只 merge props）。
//   这里把同一手法开放给业务单元格：一个常驻实例，虚拟锚点指向当前 hover/点击的那个 DOM 元素。
//
// 关键判据（改这个文件前必读）：
//   ① 必须走 :visible + 不给 @update:visible。EP 的 controlled 判定是
//      controlled = isBoolean(props.visible) && !hasUpdateHandler（tooltip.vue…mjs:46）；
//      controlled 为真时 EP 内部所有自发的开关（hover 进出、点击外部）全部短路，开关权完全归我们。
//      漏给 :visible 会退化成 EP 自管，虚拟锚点换行时不重定位；给了 @update:visible 则 controlled=false，
//      EP 会自己关掉弹层，与我们的状态打架（表现为闪一下就消失）。
//   ② virtualRef 必须传 DOM 元素本身，不能传 ref 包装。popper 的 trigger 是
//      watch(() => props.virtualRef, el => triggerRef.value = unrefElement(el))，
//      再由 triggerRef 的 watch 去 addEventListener/removeEventListener。传同一个元素不会重绑。
//   ③ el-popover 不转发 virtualRef（只有 tooltip/popconfirm 转发），所以单实例只能建在 ElTooltip 上，
//      popover 的观感靠 popper-class 复刻。别改成 ElPopover，会静默失去锚点能力（弹层定位到左上角）。
//
// 用法见文件尾。
import { computed, reactive, ref } from 'vue'

// ========== tooltip 单实例 ==========

// 全表共用的一份状态。content 支持字符串或渲染函数（复杂内容用后者，见 useTablePopper 注释）
const tooltipState = reactive({
  visible: false,
  triggerEl: null,
  content: '',
  render: null,
  placement: 'top',
  popperClass: '',
  maxWidth: null,
})

// 打开：把锚点换成当前元素。同一元素重复调用只更新内容不重建
// options.render 传函数时优先于 content，用于表格统计这类多行结构
export const openTableTooltip = (el, content, options = {}) => {
  if (!el) return
  tooltipState.triggerEl = el
  tooltipState.content = typeof content === 'string' ? content : ''
  tooltipState.render = typeof content === 'function' ? content : (options.render ?? null)
  tooltipState.placement = options.placement ?? 'top'
  tooltipState.popperClass = options.popperClass ?? ''
  tooltipState.maxWidth = options.maxWidth ?? null
  tooltipState.visible = true
}

// 关闭只置 visible，保留 triggerEl：EP 的离场过渡还要读锚点算位置，立刻清会让弹层跳到左上角再消失
export const closeTableTooltip = () => {
  tooltipState.visible = false
}

// 行数据被整表替换（翻页/重拉）时锚点 DOM 已被卸载，必须清掉，否则单实例指向游离节点
export const resetTableTooltip = () => {
  tooltipState.visible = false
  tooltipState.triggerEl = null
  tooltipState.render = null
}

export const getTableTooltipState = () => tooltipState

// ========== popconfirm 单实例 ==========

// 破坏性操作的二次确认。onConfirm 存在 state 里而不是每行绑一份组件，回调在确认时才取
const confirmState = reactive({
  visible: false,
  triggerEl: null,
  title: '',
  width: 240,
  confirmButtonText: '确定',
  cancelButtonText: '取消',
  confirmButtonType: 'primary',
  onConfirm: null,
})

// 点击破坏性按钮时调用。同一元素再点一次＝收起（对齐 el-popconfirm 的点击切换语义）
export const openTableConfirm = (el, title, onConfirm, options = {}) => {
  if (!el) return
  if (confirmState.visible && confirmState.triggerEl === el) {
    closeTableConfirm()
    return
  }
  confirmState.triggerEl = el
  confirmState.title = title
  confirmState.width = options.width ?? 240
  confirmState.confirmButtonText = options.confirmButtonText ?? '确定'
  confirmState.cancelButtonText = options.cancelButtonText ?? '取消'
  confirmState.confirmButtonType = options.confirmButtonType ?? 'primary'
  confirmState.onConfirm = onConfirm
  confirmState.visible = true
}

export const closeTableConfirm = () => {
  confirmState.visible = false
  confirmState.onConfirm = null
}

// 确认：先关弹层再执行。顺序反了的话业务回调里若弹 ElMessageBox，会与本弹层的离场过渡叠在一起
export const runTableConfirm = () => {
  const handler = confirmState.onConfirm
  closeTableConfirm()
  if (handler) handler()
}

export const resetTableConfirm = () => {
  confirmState.visible = false
  confirmState.triggerEl = null
  confirmState.onConfirm = null
}

export const getTableConfirmState = () => confirmState

// ========== 宿主单例注册 ==========
//
// 同一时刻页面上可能挂着多份 TablePopperHost：多 tab 页常用「v-if(loadedTabs) + v-show」，
// 访问过的 tab 全部保持挂载。它们渲染的是上面这同一份状态，
// 而弹层 teleport 到 body、父容器 display:none 挡不住，于是同一坐标叠 2~3 个一模一样的弹层
// （半透明背景叠加后颜色变深、文字发虚）；任一 tab 卸载还会 reset 共享状态，
// 把别的 tab 正在显示的弹层一起清掉。
//
// 故这里做「先到者当值」的登记：只有 primary 那份渲染弹层、也只有它在卸载时清状态。
// primary 卸载后位子让给还活着的下一份（按注册序，数组保序）。
//
// 两处刻意写法：
//   ① 注册表放本模块而不是组件内 —— <script setup> 顶层是【每实例】执行的，
//      在组件里写 let 拿不到跨实例状态（这正是本 bug 的同类陷阱）。
//   ② 用 ref 数组而不是普通 Set —— 当值者变化必须让其余实例重新渲染，
//      普通数据结构改了没人知道，接班的那份永远不会开始渲染。
const hostTokens = ref([])

export const registerPopperHost = (token) => {
  if (!hostTokens.value.includes(token)) hostTokens.value = [...hostTokens.value, token]
}

export const unregisterPopperHost = (token) => {
  hostTokens.value = hostTokens.value.filter((t) => t !== token)
}

// 该 token 是否当值。组件里用 computed 包一层即可随注册表变化重算
export const isPrimaryHost = (token) => hostTokens.value[0] === token

export const popperHostCount = () => hostTokens.value.length

// ========== 单元格事件委托 ==========

// 操作列/标签列的整列一个监听器，靠 data-* 分发到具体动作，替代每个按钮各绑一个 @click
//
// handlers: { [动作名]: (row, el, event) => void }
// rowOf:    (el) => row   由调用方从 DOM 反查行数据（通常读 data-row-id 再查 list）
//
// 判据：委托必须用 closest('[data-act]') 而不是 event.target.dataset，
//       因为按钮内可能嵌 <span>/<i>（图标+文字），点在子元素上时 target 不带 data-act
export const createCellDelegate = (handlers, rowOf) => (event) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  const act = actEl.dataset.act
  const handler = handlers[act]
  if (!handler) return
  const row = rowOf(actEl)
  if (!row) return
  handler(row, actEl, event)
}

export const createRowActionHandler = (handlers) => (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  handlers[actEl.dataset.act]?.(row, actEl)
}

// hover 委托：进出带 data-tip 的元素时开关共用 tooltip。
// 用 mouseover/mouseout（冒泡）而非 mouseenter/mouseleave（不冒泡，委托拿不到）
export const createTipDelegate = (resolveTip) => ({
  onMouseover: (event) => {
    const el = event.target.closest('[data-tip]')
    if (!el) return
    const tip = resolveTip ? resolveTip(el) : el.dataset.tip
    if (!tip) return
    openTableTooltip(el, tip, {
      placement: el.dataset.tipPlacement ?? 'top',
      maxWidth: el.dataset.tipMaxWidth ? Number(el.dataset.tipMaxWidth) : null,
    })
  },
  onMouseout: (event) => {
    if (event.target.closest('[data-tip]')) closeTableTooltip()
  },
})

// ========== 纯 HTML 按钮/标签的 class 组装 ==========
//
// 为什么不用 el-button/el-tag：它们渲染出来分别就是 <button class="el-button"> 与 <span class="el-tag">，
// 纯 HTML 加同样的 class 视觉完全一致，但 0 个组件实例。
// el-button 单个要建 useDeprecated 的 watch + 3 次 inject + useFormSize/useFormItem + 8 个 computed
// + useButtonCustomStyle 一个 computed，约 12+ 响应式单元；一行 24 个按钮就是 288 个。
//
// 尺寸档位刻意不写死 [对齐 server_admin_ui/CLAUDE.md 的「组件尺寸禁止写死」]：
//   EP 的尺寸是 .el-button--small / --large 这类 modifier class，写死等于让导航栏的尺寸开关对这些按钮失效。
//   这里从 appStore.size 派生，与 main.js 的 app.use(ElementPlus, computed(() => ({ size: appStore.size })))
//   读同一个源，换档时一起变。
//   注意 small 档 EP 输出的就是 .el-button--small，default 档不输出 modifier（用基类），故 default 要跳过。

// 由 useTableCellClass 注入，避免这个纯函数模块直接依赖 store
const sizeModifier = (size, base) => (size && size !== 'default' ? `${base}--${size}` : '')

// 纯 HTML 按钮的 class。type/plain/link/danger 与 el-button 同名同义
// loading 用 class 顶：EP 的 .el-button.is-loading 只做 pointer-events:none + 半透明遮罩，纯 CSS 可复刻，
// 唯一失去的是转圈图标（表格里一行 24 个按钮，转圈本就不是主要反馈手段，按钮变灰+不可点已足够）
export const buttonClass = (size, options = {}) => {
  const { type = '', plain = false, link = false, loading = false, disabled = false } = options
  const classes = ['el-button', sizeModifier(size, 'el-button')]
  if (type) classes.push(`el-button--${type}`)
  if (plain) classes.push('is-plain')
  if (link) classes.push('is-link')
  if (loading) classes.push('is-loading')
  if (disabled || loading) classes.push('is-disabled')
  return classes.filter(Boolean).join(' ')
}

// 纯 HTML 标签的 class。effect 默认 light，与 el-tag 的默认值一致
export const tagClass = (size, options = {}) => {
  const { type = 'primary', effect = 'light', round = false } = options
  const classes = ['el-tag', sizeModifier(size, 'el-tag'), `el-tag--${type}`, `el-tag--${effect}`]
  if (round) classes.push('is-round')
  return classes.filter(Boolean).join(' ')
}

// ========== 组合式入口 ==========
//
// 在表格组件里：
//   const { tooltip, confirm, btn, tag, tipDelegate } = useTablePopper()
//
// 模板（表格同级，只有这一份，不在 v-for 里）：
//   <TablePopperHost />
//
// 单元格里按钮不再用 el-button：
//   <div class="action-cell" @click="onAction">
//     <button :class="btn({ type: 'primary' })" data-act="edit">编辑</button>
//     <button :class="btn({ type: 'danger', plain: true })" data-act="del">删除</button>
//   </div>
//
// 需要 tooltip 的元素只挂 data-tip，不包 el-tooltip：
//   <span data-tip="自动禁用，需手动恢复" :class="tag({ type: 'danger' })">自动禁用</span>
export const useTablePopper = (appSize) => {
  const size = computed(() => (typeof appSize === 'function' ? appSize() : appSize?.value ?? appSize))
  return {
    tooltipState,
    confirmState,
    openTooltip: openTableTooltip,
    closeTooltip: closeTableTooltip,
    resetTooltip: resetTableTooltip,
    openConfirm: openTableConfirm,
    closeConfirm: closeTableConfirm,
    runConfirm: runTableConfirm,
    resetConfirm: resetTableConfirm,
    btn: (options) => buttonClass(size.value, options),
    tag: (options) => tagClass(size.value, options),
    delegate: createCellDelegate,
    tipDelegate: createTipDelegate,
  }
}
