<template>
  <!-- 坞内后端切换：12 个同构后端任选一个。client 侧选择独立于 admin 后台(clientBackendId)，
       切换只影响 client 站点。方向/对齐/限高限宽按真实可用空间自定位，随坞收起被 v-if 卸载即重置 open -->
  <div ref="rootRef" class="relative">
    <button ref="triggerRef" @click="toggle"
      class="h-9 px-3 rounded-full backdrop-blur-xl flex items-center gap-1.5 transition-all active:scale-95 outline-none text-sm cursor-pointer" :style="pillStyle">
      <span class="w-2 h-2 rounded-full flex-shrink-0" :style="{ background: tagColor }"></span>
      <span class="font-medium">{{ customUrl ? 'Custom' : currentBackend.label }}</span>
      <span v-if="currentLatency != null" :style="{ color: backendConfig.latencyColor(currentLatency) }">{{ backendConfig.formatLatency(currentLatency) }}</span>
      <Icon icon="lucide:chevron-down" class="w-3 h-3 transition-transform opacity-60" :style="{ transform: open ? 'rotate(180deg)' : '' }" />
    </button>

    <Transition name="dock-menu">
      <div v-if="open" class="absolute p-1.5 rounded-xl shadow-xl flex flex-col gap-0.5 backdrop-blur-xl z-50"
        :class="[placeUp ? 'bottom-full mb-2' : 'top-full mt-2', alignLeft ? 'left-0' : 'right-0']"
        :style="{ background: glassBg, border: `1px solid ${glassBorder}`, width: `min(220px, ${maxWidth}px)`, maxHeight: `${maxHeight}px`, overflowY: 'auto' }">
        <button v-for="b in backends" :key="b.id"
          class="w-full px-3 py-2 rounded-lg text-left text-sm flex items-center gap-2 transition-all border-none outline-none"
          :class="b.disabled ? 'opacity-40 cursor-not-allowed' : 'cursor-pointer'"
          :style="optionStyle(b)"
          :disabled="b.disabled"
          @click="handleSwitch(b.id)">
          <span class="w-2 h-2 rounded-full flex-shrink-0" :style="{ background: b.color }"></span>
          <span class="flex-1 font-medium">{{ b.label }}</span>
          <span v-if="b.disabled">{{ t('t_backend_not_ready') }}</span>
          <template v-else>
            <span v-if="latencyMap[b.id] != null" :style="{ color: isActive(b) ? 'rgba(255,255,255,0.85)' : backendConfig.latencyColor(latencyMap[b.id]) }">{{ backendConfig.formatLatency(latencyMap[b.id]) }}</span>
            <Icon v-if="isActive(b)" icon="lucide:check" class="w-4 h-4 flex-shrink-0" />
          </template>
        </button>

        <div class="mx-2 my-1" :style="{ borderTop: `1px solid ${glassBorder}` }"></div>

        <div class="px-2 pb-1">
          <div class="text-sm mb-1.5 t-text-muted">{{ t('t_backend_custom_label') }}</div>
          <div class="flex gap-1.5">
            <input v-model="urlInput" type="text" placeholder="http://ip:port/api"
              class="t-input t-control flex-1 px-2 py-1 rounded-lg text-sm min-w-0 outline-none t-text"
              :style="{ background: inputBg }"
              @keyup.enter="applyCustomUrl" />
            <button class="t-btn t-control px-2 py-1 rounded-lg text-sm flex-shrink-0 cursor-pointer transition-all t-text-secondary"
              :style="{ background: btnBg }"
              @click="applyCustomUrl">{{ t('t_backend_custom_apply') }}</button>
          </div>
          <div v-if="customUrl" class="text-sm mt-1 flex items-center justify-between gap-2">
            <span class="truncate t-text-muted">{{ customUrl }}</span>
            <span v-if="latencyMap.clientCustom != null" class="flex-shrink-0" :style="{ color: backendConfig.latencyColor(latencyMap.clientCustom) }">{{ backendConfig.formatLatency(latencyMap.clientCustom) }}</span>
          </div>
        </div>

        <button class="w-full text-sm py-1 border-none cursor-pointer rounded-lg bg-transparent transition-colors t-text-muted"
          @click="backendConfig.refreshLatency()">{{ t('t_backend_refresh') }}</button>
      </div>
    </Transition>
  </div>
</template>

<script setup>
import { ref, computed, onMounted, onUnmounted } from 'vue'
import { useI18n } from 'vue-i18n'
import { Icon } from '@iconify/vue'

import * as backendConfig from '@/shared/libs/backend_config.js'
import { useDropdownPlacement } from './use_dropdown_placement.js'

const props = defineProps({
  glassBg: { type: String, required: true },
  glassBorder: { type: String, required: true },
  textColor: { type: String, required: true },
  isLightBg: { type: Boolean, required: true },
  // 供「某域只在部分后端实现」时禁掉未实现的节点(如某页只有 nest/go 有对应接口)
  disabledIds: { type: Array, default: () => [] },
})

const { t } = useI18n()
const pillStyle = computed(() => ({ background: props.glassBg, border: `1px solid ${props.glassBorder}`, color: props.textColor }))

// 命名空间对象上的 ref 不会被模板自动解包，暴露成顶层绑定供模板使用
const customUrl = backendConfig.clientCustomUrl
const latencyMap = backendConfig.latencyMap

const disabledSet = computed(() => new Set(props.disabledIds))
const backends = computed(() => backendConfig.BACKEND_OPTIONS.map((b) => ({ ...b, disabled: disabledSet.value.has(b.id) })))

const currentBackend = computed(() => backendConfig.BACKEND_OPTIONS.find((b) => b.id === backendConfig.clientBackendId.value) || backendConfig.BACKEND_OPTIONS[0])
const currentLatency = computed(() => (customUrl.value ? latencyMap.value.clientCustom : latencyMap.value[backendConfig.clientBackendId.value]))
const tagColor = computed(() => (customUrl.value ? '#E6A23C' : currentBackend.value.color))

const inputBg = computed(() => (props.isLightBg ? 'rgba(0,0,0,0.06)' : 'rgba(255,255,255,0.08)'))
const btnBg = computed(() => (props.isLightBg ? 'rgba(0,0,0,0.06)' : 'rgba(255,255,255,0.1)'))

const isActive = (b) => !customUrl.value && b.id === backendConfig.clientBackendId.value

const optionStyle = (b) => {
  if (isActive(b)) return { background: `linear-gradient(135deg, ${b.color}cc, ${b.color}88)`, color: '#fff' }
  return { background: 'transparent', color: props.textColor }
}

const open = ref(false)
const rootRef = ref(null)
const triggerRef = ref(null)
const urlInput = ref(customUrl.value)
const { placeUp, maxHeight, alignLeft, maxWidth, measure } = useDropdownPlacement(open, triggerRef)

// 打开前按真实可用空间定位，避免越界
const toggle = () => {
  if (!open.value) measure()
  open.value = !open.value
}

// 整页 reload 而非就地切换：client 各页在 setup 阶段就发首屏请求(isay 的 fetchList)，
// 只改 ref 不重载会留着上一后端的数据，reload 最省心也最不容易漏
const handleSwitch = (id) => {
  if (disabledSet.value.has(id)) return
  if (id === backendConfig.clientBackendId.value && !customUrl.value) return
  backendConfig.setClientCustomUrl('')
  urlInput.value = ''
  backendConfig.setClientBackendId(id)
  location.reload()
}

// 输入为空即清除自定义地址、回落到内置选项(setClientCustomUrl 内部对空值走 storage.remove)
const applyCustomUrl = () => {
  backendConfig.setClientCustomUrl(urlInput.value)
  location.reload()
}

// 用 pointerdown 而非 click：触摸端点外/按住手柄拖坞时也能立即关闭
const handleClickOutside = (e) => {
  if (rootRef.value && !rootRef.value.contains(e.target)) open.value = false
}

// 启动延迟测速循环(引用计数，与故障蒙层等其他消费方共享，最后一个卸载才停)
onMounted(() => {
  document.addEventListener('pointerdown', handleClickOutside)
  backendConfig.startPingLoop()
})
onUnmounted(() => {
  document.removeEventListener('pointerdown', handleClickOutside)
  backendConfig.stopPingLoop()
})
</script>

<style scoped>
.dock-menu-enter-active,
.dock-menu-leave-active {
  transition: all 0.15s ease;
}
.dock-menu-enter-from,
.dock-menu-leave-to {
  opacity: 0;
  transform: translateY(8px);
}
</style>
