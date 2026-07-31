<!-- src/views/biz/components/side_tab_nav.vue -->
<!-- biz 管理页通用侧边导航: 折叠分组 + 移动端抽屉, 数据驱动 -->
<!-- 用法: <SideTabNav :groups="navGroups" :active-tab="activeTab" @switch="switchTab" /> -->
<!-- groups: [{ key, label, icon?, items: [{ name, label, icon? }] }], icon 用 UnoCSS 图标类如 i-lucide-layers -->
<template>
  <!-- 移动端左下角悬浮菜单按钮 -->
  <button v-show="!navVisible" class="md:hidden fixed bottom-6 left-4 z-40 w-12 h-12 rounded-full bg-t-primary text-white shadow-lg flex items-center justify-center active:scale-95 transition-transform" @click="navVisible = true">
    <el-icon class="text-xl"><Menu /></el-icon>
  </button>
  <!-- 移动端遮罩 -->
  <div v-if="navVisible" class="md:hidden fixed inset-0 bg-black/30 z-20 transition-opacity" :style="headerOffsetStyle" @click="navVisible = false" />
  <!-- 侧边导航 -->
  <nav ref="navRef" class="side-tab-nav shrink-0 border-r border-[var(--t-border)] overflow-y-auto bg-t-surface-alt rounded-l-lg shadow-[inset_-1px_0_3px_rgba(0,0,0,0.04)]"
       :class="[width, navVisible ? 'fixed left-0 bottom-0 z-30 shadow-xl rounded-none md:static md:z-auto md:shadow-[inset_-1px_0_3px_rgba(0,0,0,0.04)] md:rounded-l-lg' : 'hidden md:block']"
       :style="navVisible ? headerOffsetStyle : {}">
    <!-- 当前 tab 指示: 吸顶常驻, 导航滚动后仍知道当前在哪; 点击定位滚动到激活项(折叠组先展开) -->
    <div class="sticky top-0 z-10 px-2 pt-2 pb-1.5 bg-t-surface-alt border-b border-[var(--t-border)]">
      <div class="group flex items-center gap-1.5 px-2.5 py-1.5 text-xs rounded-full cursor-pointer select-none bg-[var(--el-color-primary-light-9)] text-[var(--t-color-primary)] ring-1 ring-[var(--el-color-primary-light-7)] hover:ring-[var(--el-color-primary-light-5)] hover:shadow-sm active:scale-95 transition-all"
           title="定位到当前 tab" @click="locateActive">
        <Icon icon="lucide:crosshair" class="w-3.5 h-3.5 shrink-0 transition-transform duration-300 group-hover:rotate-90" />
        <span class="truncate font-medium">{{ activeTabLabel }}</span>
      </div>
    </div>
    <div class="py-3">
      <div v-for="(group, gi) in groups" :key="group.key" :class="gi > 0 ? 'mt-2 pt-2 border-t border-[var(--t-border)]' : ''">
        <!-- 分组头视觉"实色粗字 + 右侧延伸横线", 自 llysc 同步 [人工决策-2026-07-31 17:22:42 ssx 拍板]:
             分组感靠线不靠底块——主题色浅底在本导航里已是"当前位置"语义(顶部定位 pill 与选中项), 分组头用同色底块会被
             读成"这一行选中了"; 但纯灰字又分组感不足, 故用横线做 section 标记, 形态上不可能被读成 item 且不占色相。 -->
        <div class="flex items-center gap-2 px-4 py-2 text-sm font-bold text-t tracking-wider uppercase cursor-pointer select-none hover:text-[var(--t-color-primary)] transition-colors" tabindex="0"
             @click="toggleGroup(group.key)" @keydown.enter="toggleGroup(group.key)" @keydown.space.prevent="toggleGroup(group.key)">
          <span class="shrink-0 flex items-center gap-1.5"><span v-if="group.icon" :class="group.icon" class="w-3.5 h-3.5 opacity-60" />{{ group.label }}</span>
          <span class="flex-1 h-px bg-[var(--t-border)]" />
          <Icon icon="lucide:chevron-right" class="shrink-0 w-3 h-3 transition-transform duration-200" :class="expandedGroups[group.key] ? 'rotate-90' : ''" />
        </div>
        <div v-show="expandedGroups[group.key]" class="pb-1 space-y-1 px-2">
          <div v-for="item in group.items" :key="item.name"
               class="py-2 pl-2.5 pr-2 text-sm cursor-pointer select-none transition-all duration-150 rounded-md" tabindex="0"
               :class="activeTab === item.name
                 ? 'nav-item-active text-[var(--t-color-primary)] font-medium bg-t-surface shadow-sm ring-1 ring-[var(--t-border)]'
                 : 'text-t-secondary hover:text-t hover:bg-t-surface/60'"
               @click="onSwitch(item.name)" @keydown.enter="onSwitch(item.name)" @keydown.space.prevent="onSwitch(item.name)">
            <span class="flex items-center gap-2"><span v-if="item.icon" :class="item.icon" class="w-4 h-4 shrink-0" /><span>{{ item.label }}</span></span>
          </div>
        </div>
      </div>
    </div>
  </nav>
</template>

<script setup>
import { ref, reactive, computed, watch, nextTick, onMounted, onUnmounted } from 'vue'
import { Menu } from '@element-plus/icons-vue'
import { Icon } from '@iconify/vue'

import useSettingsStore from '@/admin/store/modules/settings.js'

const props = defineProps({
  groups: { type: Array, required: true },
  activeTab: { type: String, default: '' },
  width: { type: String, default: 'w-40' },
})
const emit = defineEmits(['switch'])

const settingsStore = useSettingsStore()
// 头部高度: navbar 50px + tagsView 34px(可选), 仅用于移动抽屉顶部偏移
const headerOffsetStyle = computed(() => ({ top: settingsStore.tagsView ? '84px' : '50px' }))

const navVisible = ref(false)
// 默认全部展开, 按 groups key 派生(groups 为静态配置)
const expandedGroups = reactive(Object.fromEntries(props.groups.map(group => [group.key, true])))

const toggleGroup = (key) => { expandedGroups[key] = !expandedGroups[key] }

// 当前激活 tab 标签 + 定位: 点击顶部指示条滚动到激活项
const navRef = ref(null)
const activeTabLabel = computed(() => {
  for (const group of props.groups) {
    const item = group.items.find(item => item.name === props.activeTab)
    if (item) return item.label
  }
  return ''
})
const locateActive = () => {
  const group = props.groups.find(group => group.items.some(item => item.name === props.activeTab))
  if (group) expandedGroups[group.key] = true
  nextTick(() => {
    navRef.value?.querySelector('.nav-item-active')?.scrollIntoView({ block: 'center', behavior: 'smooth' })
  })
}

const onSwitch = (name) => {
  emit('switch', name)
  navVisible.value = false
}

// activeTab 变化(含浏览器前进后退等外部切换)时收起移动抽屉
watch(() => props.activeTab, () => { navVisible.value = false })

// 跨断点回到桌面端时复位抽屉
const onResize = () => { if (window.innerWidth >= 768) navVisible.value = false }

onMounted(() => { window.addEventListener('resize', onResize) })
onUnmounted(() => { window.removeEventListener('resize', onResize) })
</script>

<style scoped lang="scss">
// scrollbar 美化(UnoCSS 无法覆盖)
.side-tab-nav {
  scrollbar-width: thin;
  scrollbar-color: #cbd5e1 transparent;
}
html.dark .side-tab-nav {
  scrollbar-color: #555 transparent;
}
</style>
