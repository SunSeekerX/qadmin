<!-- 可复制文本(共享)：表格/详情里的标识值(单号、key、AK、来源标记、令牌前缀…)【点文本本身即复制】。
     与 copy_json_btn 的分工：那个是「配置块的复制按钮」(整块 JSON，独立成一个按钮)，
     这个是行内文本，用在密集表格里不占额外列宽。

     [人工决策-2026-08-02 16:20:41] 为什么抽共享件而不是各页面写行内复制：
     行内写法必然演变成把 `navigator.clipboard.writeText + ElMessage` 手抄 N 份(本项目多处页面已如此)，
     与 admin/libs/modal.js 里的全局 copyToClipboard 并存，属于「同一能力两个实现」。
     复制实现一律走 modal.js 的 copyToClipboard(单一入口，含失败提示与降级)，本组件不自己碰剪贴板 API。

     [人工决策-2026-08-02 17:02:35] 点击区是【整块文本】，不是旁边的小图标：
     初版把点击区收窄成一个悬停浮出的图标(顾虑「拖选文字会误触发复制」)，实测是本末倒置 ——
     后台表格里这些值 99% 的用途就是「拿去别处搜/贴」，为了 1% 的选词场景让主操作多一次瞄准，
     反而每次都要找那个图标。改成整块可点：
       ① 图标仍在(视觉提示「这里能点」)，但不再是唯一点击区，且悬停才浮出、不占常驻宽度；
       ② 「想选词」的退路是 mousedown 位移判定 —— 拖动超过 4px 视为选择文本、不触发复制
          (没有这层的话任何一次拖选都会在 mouseup 时复制掉整个值，比误触发更烦)。 -->
<template>
  <!-- inline-flex + align-middle: 与同格里的 el-tag / 其他文本基线对齐，不把行高顶高 -->
  <span
    class="copy-text inline-flex items-start gap-1 max-w-full align-middle"
    :class="hasValue && preferences.interaction === 'copy' ? 'copy-text--clickable' : ''"
    :title="hasValue ? preferences.interaction === 'select' ? display : title : ''"
    :role="hasValue && preferences.interaction === 'copy' ? 'button' : undefined"
    :tabindex="hasValue && preferences.interaction === 'copy' ? 0 : undefined"
    @keydown="onKeyDown"
    @mousedown="onMouseDown"
    @click.stop="onClick"
  >
    <!-- break-all 而非 break-word: 单号/key/AK 都是无空格长串，break-word 对它们不生效仍会溢出 -->
    <span :class="nowrap ? 'truncate min-w-0' : 'break-all'">{{ display }}</span>
    <!-- 空值不给复制入口：复制一个 '-' 占位符没有意义，还会让人以为复制成功了
         (判据用 hasValue 而不是 display，display 是补了占位符之后的展示值) -->
    <el-button v-if="hasValue && preferences.interaction === 'select'" plain class="shrink-0" @mousedown.stop @click.stop="copyTextValue">复制</el-button>
    <el-icon v-if="hasValue && preferences.interaction === 'copy'" class="copy-text__icon shrink-0 mt-0.5">
      <CopyDocument />
    </el-icon>
  </span>
</template>

<script setup>
import { computed } from 'vue'

import { copyToClipboard } from '@/admin/libs/modal.js'
import { useAdminDisplay } from '@/admin/libs/display.js'
import { hasTextSelection } from '@/shared/libs/display_preferences.js'

const { preferences } = useAdminDisplay()
const props = defineProps({
  // 要复制的值。number 也收：表格里的 id/数量列同样有复制需求，调用方不必自己 String()
  copyValue: { type: [String, Number], default: undefined },
  nowrap: { type: Boolean, default: false },
  value: { type: [String, Number], default: '' },
  // 值为空时的占位符，与项目里表格空值的既有显示一致
  placeholder: { type: String, default: '-' },
  title: { type: String, default: '点击复制' },
  // silent=false 时提示里会带上复制的内容(短值更直观)；长值(单号/key)默认静默只说「已复制」
  silent: { type: Boolean, default: true },
})

const text = computed(() => (props.value === null || props.value === undefined ? '' : String(props.value).trim()))
const hasValue = computed(() => !!text.value)
const display = computed(() => (hasValue.value ? text.value : props.placeholder))

// 拖选判定：按下时记坐标，松开(click)时位移超阈值就认为用户在选文本、不复制。
// 4px 是「手抖」与「真的在拖」的经验分界；不用 window.getSelection() 判是因为
// 单击也可能残留上一次的选区，那样会把正常单击也判成选择
let downX = 0
let downY = 0
const DRAG_THRESHOLD_PX = 4

const onMouseDown = (e) => {
  downX = e.clientX
  downY = e.clientY
}

const copyTextValue = () => { if (hasValue.value) copyToClipboard(String(props.copyValue ?? text.value), { silent: props.silent }) }
const onKeyDown = (event) => {
  if (event.target !== event.currentTarget || preferences.interaction !== 'copy' || !['Enter', ' '].includes(event.key)) return
  event.preventDefault()
  event.stopPropagation()
  copyTextValue()
}
const onClick = (e) => {
  if (preferences.interaction === 'select' || e.detail > 1 || hasTextSelection(e.currentTarget)) return
  if (!hasValue.value) return
  if (Math.abs(e.clientX - downX) > DRAG_THRESHOLD_PX || Math.abs(e.clientY - downY) > DRAG_THRESHOLD_PX) return
  copyTextValue()
}
</script>

<style scoped>
/* 整块可点：光标明确给 pointer，让「这里能点」不依赖那个图标被看见 */
.copy-text--clickable {
  cursor: pointer;
}
/* 图标只作视觉提示、悬停才浮出: 密集表格里每格都挂一个实心图标会很吵。
   用 opacity 而不是 v-show/display: 后者会在悬停时改变布局宽度、让文本抖一下。
   pointer-events:none —— 点击一律由外层 span 接管，避免图标吃掉事件后走不到拖选判定 */
.copy-text__icon {
  opacity: 0;
  pointer-events: none;
  transition: opacity 0.15s;
}
.copy-text--clickable:hover .copy-text__icon {
  opacity: 0.75;
}
/* 触屏没有 hover: 恒显示一点，让人知道这里可点 */
@media (hover: none) {
  .copy-text__icon {
    opacity: 0.5;
  }
}
</style>
