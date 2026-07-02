<template>
  <!-- 右下角控件坞外壳：竖排 + 可收起 + 可拖动 + 位置记忆。按钮内容放默认 slot（菜单开合方向由各菜单组件按真实空间自定位，外壳不参与）[人工决策-2026-05-31 23:35:27] -->
  <div ref="dockRef" class="fixed z-50 flex flex-col items-end gap-2" :style="dockPosStyle">
    <!-- v-if 而非 v-show：收起即卸载内部按钮/下拉子组件，状态自然重置，再展开不会带出旧的展开菜单 -->
    <div v-if="open" class="flex flex-col items-end gap-2">
      <slot :open="open" />
    </div>
    <!-- 收起/展开 + 拖动手柄：轻点切换，按住拖动移整坞 -->
    <button @pointerdown="onPointerDown"
      class="w-11 h-11 rounded-full backdrop-blur-xl flex items-center justify-center transition-all active:scale-95 outline-none shadow-lg touch-none cursor-grab active:cursor-grabbing" :style="pillStyle"
      :title="open ? t('t_dock_collapse') : t('t_dock_expand')">
      <Icon icon="lucide:chevron-down" class="w-6 h-6 transition-transform" :style="{ transform: open ? '' : 'rotate(180deg)' }" />
    </button>
  </div>
</template>

<script setup>
import { ref, reactive, computed, watch, nextTick, onMounted, onUnmounted } from 'vue'
import { useI18n } from 'vue-i18n'
import { Icon } from '@iconify/vue'

const props = defineProps({
  glassBg: { type: String, required: true },
  glassBorder: { type: String, required: true },
  textColor: { type: String, required: true },
  // 不同内容/尺寸的坞必须用不同 key，否则互相污染位置
  storageKey: { type: String, default: 'relay_dock_pos' },
})

const { t } = useI18n()
const pillStyle = computed(() => ({ background: props.glassBg, border: `1px solid ${props.glassBorder}`, color: props.textColor }))

// 桌面默认展开；移动端（≤sm 639px）默认收起，只露手柄，避免压住卡片
const open = ref(!window.matchMedia('(max-width: 639px)').matches)
const toggleOpen = () => { open.value = !open.value }
// 暴露 open 给调用方：收起时坞内 slot 被卸载，依赖坞内显示版本号的逻辑需据此切换
defineExpose({ open })

// ========== 位置 + 拖动 ==========
// anchor = 用户选定的右下坐标（持久化）；pos = 按当前坞实测尺寸夹取后的有效坐标（驱动样式）
const dockRef = ref(null)
const vh = ref(window.innerHeight)
const anchor = reactive({ right: 16, bottom: 16 })
try {
  const saved = JSON.parse(localStorage.getItem(props.storageKey) || 'null')
  if (saved && Number.isFinite(saved.right) && Number.isFinite(saved.bottom)) {
    anchor.right = saved.right
    anchor.bottom = saved.bottom
  }
} catch (e) { console.error(e) }
const pos = reactive({ right: anchor.right, bottom: anchor.bottom })
const dockPosStyle = computed(() => ({ right: `${pos.right}px`, bottom: `${pos.bottom}px` }))

// 按整坞实测尺寸把 anchor 夹进视口写入 pos：展开后更高/更宽的内容也不会跑出屏幕
const clampToFit = () => {
  const el = dockRef.value
  if (!el) return
  const maxRight = Math.max(8, window.innerWidth - el.offsetWidth - 8)
  const maxBottom = Math.max(8, vh.value - el.offsetHeight - 8)
  pos.right = Math.min(Math.max(8, anchor.right), maxRight)
  pos.bottom = Math.min(Math.max(8, anchor.bottom), maxBottom)
}

let dragStart = null
let moved = false

const onPointerMove = (e) => {
  if (!dragStart) return
  const dx = e.clientX - dragStart.x
  const dy = e.clientY - dragStart.y
  if (!moved && Math.abs(dx) + Math.abs(dy) > 5) moved = true
  if (!moved) return
  // right/bottom 从右下边缘算，指针右移要减 right、下移要减 bottom；clampToFit 按整坞尺寸限位
  anchor.right = dragStart.right - dx
  anchor.bottom = dragStart.bottom - dy
  clampToFit()
}

const endDrag = () => {
  window.removeEventListener('pointermove', onPointerMove)
  window.removeEventListener('pointerup', onPointerUp)
  window.removeEventListener('pointercancel', endDrag)
  dragStart = null
}

const onPointerUp = () => {
  const wasMoved = moved
  endDrag()
  if (!wasMoved) { toggleOpen(); return }
  // 落到夹取后的有效坐标再存，避免把越界值写进 localStorage
  anchor.right = pos.right
  anchor.bottom = pos.bottom
  try { localStorage.setItem(props.storageKey, JSON.stringify({ right: anchor.right, bottom: anchor.bottom })) } catch (e) { console.error(e) }
}

const onPointerDown = (e) => {
  // 从当前可见的 pos 起拖（不是 anchor）：展开被夹偏后再拖不会有死区
  dragStart = { x: e.clientX, y: e.clientY, right: pos.right, bottom: pos.bottom }
  moved = false
  window.addEventListener('pointermove', onPointerMove)
  window.addEventListener('pointerup', onPointerUp)
  window.addEventListener('pointercancel', endDrag)
}

const onResize = () => { vh.value = window.innerHeight; clampToFit() }
// 展开/收起改变坞高度，必须按新尺寸重新夹取（收起后回到用户选定的 anchor，展开后内容全可见）
watch(open, () => nextTick(clampToFit))

onMounted(() => {
  nextTick(clampToFit)
  window.addEventListener('resize', onResize)
})
onUnmounted(() => {
  window.removeEventListener('resize', onResize)
  endDrag()
})
</script>
