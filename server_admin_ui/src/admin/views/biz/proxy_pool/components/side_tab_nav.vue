<!-- proxy_pool 侧边导航: 分组(默认锁定不可折叠, 顶部"配置"解锁后可折叠) + 移动端抽屉, 数据驱动 -->
<!-- 用法: <SideTabNav :groups="navGroups" :active-tab="activeTab" @switch="switchTab" /> -->
<!-- groups: [{ key, label, icon?, items: [{ name, label, icon? }] }], icon 形如 i-lucide-layers，经 MenuIcon 走 @iconify/vue 运行时渲染(不依赖 UnoCSS 构建扫描，任意文件定义都能显示) -->
<template>
  <!-- 移动端左下角悬浮菜单按钮 -->
  <button v-show="!navVisible" class="md:hidden fixed bottom-6 left-4 z-40 w-12 h-12 rounded-full bg-t-primary text-white shadow-lg flex items-center justify-center active:scale-95 transition-transform" @click="navVisible = true">
    <el-icon class="text-xl"><Menu /></el-icon>
  </button>
  <!-- 移动端遮罩 -->
  <div v-if="navVisible" class="md:hidden fixed inset-0 bg-black/30 z-20 transition-opacity" :style="headerOffsetStyle" @click="navVisible = false" />
  <!-- 侧边导航 -->
  <nav ref="navRef" class="side-tab-nav shrink-0 border-r border-[var(--t-border)] overflow-y-auto bg-t-surface-alt rounded-l-lg shadow-[inset_-1px_0_3px_rgba(0,0,0,0.04)]"
       :class="[width || 'admin-business-nav', navVisible ? 'fixed left-0 bottom-0 z-30 shadow-xl rounded-none md:static md:z-auto md:shadow-[inset_-1px_0_3px_rgba(0,0,0,0.04)] md:rounded-l-lg' : 'hidden md:block']"
       :style="navVisible ? headerOffsetStyle : {}">
    <!-- 当前 tab 指示: 吸顶常驻, 导航滚动后仍知道当前在哪; 点击定位滚动到激活项(折叠组先展开) -->
    <div class="sticky top-0 z-10 px-2 pt-2 pb-1.5 bg-t-surface-alt border-b border-[var(--t-border)] flex items-center gap-1">
      <div class="group flex-1 min-w-0 flex items-center gap-1.5 px-2.5 py-1.5 text-xs rounded-full cursor-pointer select-none bg-[var(--el-color-primary-light-9)] text-[var(--t-color-primary)] ring-1 ring-[var(--el-color-primary-light-7)] hover:ring-[var(--el-color-primary-light-5)] hover:shadow-sm active:scale-95 transition-all"
           title="定位到当前 tab" @click="locateActive">
        <Icon icon="lucide:crosshair" class="w-3.5 h-3.5 shrink-0 transition-transform duration-300 group-hover:rotate-90" />
        <span class="min-w-0 flex-1 truncate font-medium" :title="activeTabLabel">{{ activeTabLabel }}</span>
      </div>
      <!-- 分组折叠开关: 默认锁定, 点开才允许折叠分组; 轻量文本按钮, 不与左侧定位 chip 争视觉重量 -->
      <!-- bg-transparent border-none: 原生 button 的 UA 底色/边框会盖过主题色, 必须显式清掉 -->
      <button class="shrink-0 flex items-center gap-0.5 px-1 py-0.5 text-xs font-medium rounded cursor-pointer select-none bg-transparent border-none text-[var(--t-color-primary)] transition-opacity"
              :class="configMode ? '' : 'opacity-65 hover:opacity-100'"
              :title="configMode ? '退出配置: 分组头恢复锁定' : '配置: 允许点击分组头折叠/展开'" @click="configMode = !configMode">
        <Icon icon="lucide:settings-2" class="w-3 h-3 shrink-0 transition-transform duration-300" :class="configMode ? 'rotate-90' : ''" />
        <span>配置</span>
      </button>
    </div>
    <div class="py-3">
      <div v-for="(group, gi) in groups" :key="group.key" :class="gi > 0 ? 'mt-2 pt-2 border-t border-[var(--t-border)]' : ''">
        <!-- 锁定态是纯标题: 不给手型/hover/焦点等"可点"暗示, 免得点了没反应; 解锁后才是可折叠按钮 -->
        <!-- 分组头禁止用主题色底块 [人工决策-2026-07-31 17:14:58 ssx 拍板]: 本导航里主题色浅底已被顶部定位 chip 与
             选中项占为"当前位置"语义, 分组头再用同色就被读成"这一行选中了"(且底块+圆角+同宽让它形态上就是一行 item)。
             分组感改用"实色粗字 + 右侧延伸横线" [人工决策-2026-07-31 17:19:44 ssx 拍板]: 只淡化成灰字则分组感不足;
             横线是 section 标记不是块, 形态上不可能被读成 item 且不占色相。主题色仅在解锁后 hover 出现, 表示"可点折叠"。 -->
        <div class="flex items-center gap-2 mx-2 px-2.5 py-1.5 rounded-md text-sm font-bold text-t tracking-wider uppercase select-none transition-colors"
             :class="configMode ? 'cursor-pointer hover:bg-[var(--el-color-primary-light-9)] hover:text-[var(--t-color-primary)]' : ''" :tabindex="configMode ? 0 : -1"
             @click="toggleGroup(group.key)" @keydown.enter="toggleGroup(group.key)" @keydown.space.prevent="toggleGroup(group.key)">
          <span class="min-w-0 max-w-full shrink-0 flex items-center gap-1.5"><MenuIcon v-if="group.icon" :icon-class="group.icon" class="w-4 h-4 shrink-0 opacity-80" /><span class="min-w-0 whitespace-normal break-words" :title="group.label">{{ group.label }}</span></span>
          <span class="min-w-0 flex-1 h-px bg-[var(--t-border)]" />
          <!-- 箭头只在解锁(可折叠)时出现: 不能折叠还挂箭头是误导 -->
          <Icon v-if="configMode" icon="lucide:chevron-right" class="shrink-0 w-3 h-3 transition-transform duration-200" :class="expandedGroups[group.key] ? 'rotate-90' : ''" />
        </div>
        <div v-show="expandedGroups[group.key]" class="pb-1 space-y-0.5 px-2">
          <div v-for="item in group.items" :key="item.name"
               class="py-1.5 pl-2.5 pr-2 text-sm cursor-pointer select-none transition-all duration-150 rounded-md" tabindex="0"
               :class="activeTab === item.name
                 ? 'nav-item-active text-[var(--t-color-primary)] font-medium bg-t-surface shadow-sm ring-1 ring-[var(--t-border)]'
                 : 'text-t-secondary hover:text-t hover:bg-t-surface/60'"
               @click="onSwitch(item.name)" @keydown.enter="onSwitch(item.name)" @keydown.space.prevent="onSwitch(item.name)">
            <span class="flex items-start gap-2 min-w-0">
              <MenuIcon v-if="item.icon" :icon-class="item.icon" class="w-4 h-4 shrink-0 mt-0.5" />
              <span class="min-w-0 flex-1 whitespace-normal break-words leading-snug" :title="item.label">{{ item.label }}</span>
            </span>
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

import MenuIcon from '@/admin/components/MenuIcon/index.vue'

const props = defineProps({
  groups: { type: Array, required: true },
  activeTab: { type: String, default: '' },
  width: { type: String, default: '' },
})
const emit = defineEmits(['switch'])

// 移动抽屉顶部偏移: --admin-header-height 由 layout/index.vue 按标签栏位置派生
const headerOffsetStyle = { top: 'var(--admin-header-height)' }

const navVisible = ref(false)
// 默认全部展开, 按 groups key 派生(groups 为静态配置)
const expandedGroups = reactive(Object.fromEntries(props.groups.map(group => [group.key, true])))

// [人工决策-2026-07-25 11:26:46] 分组头默认锁定不可折叠(误触折叠找不到 tab), 顶部"配置"按钮解锁后才可点击折叠。
// 自 llysc 同步
const configMode = ref(false)

const toggleGroup = (key) => { if (configMode.value) expandedGroups[key] = !expandedGroups[key] }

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
