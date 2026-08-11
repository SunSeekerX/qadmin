<!--
  表格弹层单实例宿主：整表共用的 1 个 tooltip + 1 个 popconfirm 就渲染在这里。
  放在 el-table 同级（不在 v-for 内），一个表格挂一个，替代每行每格各建一份弹层组件。
  机制、判据与用法见 @/admin/views/biz/libs/table_popper.js 头注释。

  两处刻意写法：
    ① :visible + 不给 @update:visible ——
       EP 的 controlled = isBoolean(props.visible) && !hasUpdateHandler（tooltip.vue…mjs:46）。
       controlled 为真时 EP 内部自发的开关全部短路，开关权完全归 table_popper.js 的状态。
       补上 @update:visible 会让 controlled 变 false，EP 自己关弹层，与我们的状态打架（闪一下就没）。
    ② 建在 ElTooltip 而非 ElPopover ——
       popover 不转发 virtualRef（只有 tooltip/popconfirm 转发），换成它会静默失去虚拟锚点能力，
       弹层定位到左上角。popover 的观感靠 popper-class 复刻即可。
-->
<template>
  <!-- 只有「第一个挂载的」实例真正渲染，见 script 里 isPrimary 的注释 -->
  <template v-if="isPrimary">
  <!-- 共用 tooltip：内容支持纯文本与渲染函数两种，后者用于「按模型统计」这类多行结构 -->
  <el-tooltip
    :visible="tooltipState.visible"
    :virtual-ref="tooltipState.triggerEl"
    virtual-triggering
    :placement="tooltipState.placement"
    :popper-class="tooltipState.popperClass"
    :show-arrow="true"
    :offset="8"
    :persistent="false"
  >
    <template #content>
      <div :style="tooltipState.maxWidth ? { maxWidth: `${tooltipState.maxWidth}px` } : null">
        <component :is="tooltipState.render" v-if="tooltipState.render" />
        <!-- white-space:pre-line 让后端带 \n 的错误原因按行显示，不用调用方自己拆 -->
        <span v-else class="whitespace-pre-line">{{ tooltipState.content }}</span>
      </div>
    </template>
  </el-tooltip>

  <!-- 共用 popconfirm：破坏性操作二次确认。DOM 结构照 EP 的 el-popconfirm 复刻，样式直接命中它的 CSS -->
  <el-tooltip
    :visible="confirmState.visible"
    :virtual-ref="confirmState.triggerEl"
    virtual-triggering
    trigger="click"
    effect="light"
    placement="top"
    popper-class="el-popover"
    :popper-style="{ width: typeof confirmState.width === 'number' ? `${confirmState.width}px` : confirmState.width }"
    :fallback-placements="['bottom', 'top', 'right', 'left']"
    :persistent="false"
  >
    <template #content>
      <div class="el-popconfirm">
        <div class="el-popconfirm__main">
          <el-icon class="el-popconfirm__icon" style="color: #f90"><QuestionFilled /></el-icon>
          {{ confirmState.title }}
        </div>
        <div class="el-popconfirm__action">
          <el-button text @click="closeConfirm">{{ confirmState.cancelButtonText }}</el-button>
          <el-button :type="confirmState.confirmButtonType" @click="runConfirm">{{ confirmState.confirmButtonText }}</el-button>
        </div>
      </div>
    </template>
  </el-tooltip>
  </template>
</template>

<script setup>
import { computed, onMounted, onUnmounted } from 'vue'

import {
  getTableTooltipState,
  getTableConfirmState,
  closeTableConfirm,
  runTableConfirm,
  resetTableTooltip,
  resetTableConfirm,
  registerPopperHost,
  unregisterPopperHost,
  isPrimaryHost,
  popperHostCount,
} from '@/admin/views/biz/libs/table_popper.js'

const tooltipState = getTableTooltipState()
const confirmState = getTableConfirmState()
const closeConfirm = closeTableConfirm
const runConfirm = runTableConfirm

// 同时挂载多份本组件时只让最早那份干活 [人工决策-2026-08-08 12:54:53]。
// 为什么需要：多 tab 页常用「v-if(loadedTabs) + v-show」——访问过的 tab 全部保持挂载，
// 于是页面上同时活着 2~3 份 host，而它们渲染的是同一份模块级状态。
// 弹层 teleport 到 body，父容器的 display:none 挡不住它，所以会有 2~3 个一模一样的弹层
// 叠在同一坐标（半透明背景叠加后颜色变深、文字发虚）；更坏的是任一 tab 卸载就 reset 共享状态，
// 把别的 tab 正在显示的弹层一起清掉。
// 注册表放在 table_popper.js 而不是这里：<script setup> 的顶层声明是【每实例】执行的，
// 在这里写 let 拿不到跨实例的共享状态（这正是本 bug 的同类陷阱）。
// isPrimary 用 computed 而非一次性求值：当值那份卸载后，接班的那份要立刻开始渲染。
// 登记放 onMounted 而不是 setup 顶层：setup 跑完却没挂载的组件（Suspense 回退、父级渲染抛错）
// 不会走 onUnmounted，token 会永久占着当值位，结果是全站一个弹层都不渲染 —— 静默的全量失效。
// 代价只是首帧 isPrimary 为 false，而那一帧弹层本来就是关着的（visible 初值 false）
const token = Symbol('table-popper-host')
const isPrimary = computed(() => isPrimaryHost(token))

// 点击别处收起确认气泡。EP 自带的 onClickOutside 在 controlled 模式下被短路（见 content.vue 的 stopWhenControlled），
// 所以要自己接。捕获阶段监听：业务按钮的 click 在冒泡阶段跑，冒泡阶段判断会把「刚点开」当成「点了外面」立刻关掉
const onDocClick = (event) => {
  if (!confirmState.visible) return
  if (event.target.closest('.el-popconfirm')) return
  if (confirmState.triggerEl?.contains(event.target)) return
  closeTableConfirm()
}
// 滚动时锚点跟着走但弹层不重算位置，会飘在半空；表格内滚动很常见，直接收起
const onScroll = () => {
  if (confirmState.visible) closeTableConfirm()
  if (tooltipState.visible) resetTableTooltip()
}

// 监听器每份实例都挂：它们只操作共享状态、幂等，且 primary 换人时不必重新接。
// 唯一代价是同一次点击/滚动被处理 N 次，而 closeTableConfirm 重复调用无副作用
onMounted(() => {
  registerPopperHost(token)
  document.addEventListener('click', onDocClick, true)
  document.addEventListener('scroll', onScroll, true)
})
onUnmounted(() => {
  document.removeEventListener('click', onDocClick, true)
  document.removeEventListener('scroll', onScroll, true)
  // 先读当值状态再注销：注销后 isPrimaryHost 已经指向接班的那份，读到的必然是 false
  const wasPrimary = isPrimaryHost(token)
  unregisterPopperHost(token)
  // 只有「最后一份」卸载、或卸载的正是当值那份时才清共享状态：state 是模块级单例，
  // 不清会把已卸载的 DOM 锚点留给下一张表。反过来，多 host 共存时不能无条件清 ——
  // 那会把别的 tab 正在显示的弹层一起关掉。当值者交接时也清：锚点 DOM 大概率随那个 tab 一起没了
  if (popperHostCount() === 0 || wasPrimary) {
    resetTableTooltip()
    resetTableConfirm()
  }
})
</script>
