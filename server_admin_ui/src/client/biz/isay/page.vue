<template>
  <div class="min-h-screen pt-15 px-4 pb-20 transition-all duration-300" :style="[bgStyle, cssVars]">
    <FloatingControlDock
      :themes="themes" :current-theme="currentTheme" :glass-bg="theme.glassBg" :glass-border="theme.glassBorder"
      :text-color="theme.textPrimary" :is-dark="isDark" :is-light-bg="isLightBg" :primary-color="theme.primary" :secondary-color="theme.secondary"
      show-backend @set-theme="setTheme" @toggle-dark="toggleDark"
    />

    <div class="max-w-700px mx-auto">
      <h1 class="text-center text-7 font-light tracking-4px mb-2 t-text">{{ t('t_isay_title') }}</h1>
      <p class="text-center text-sm t-text-muted mb-8">{{ t('t_isay_subtitle') }}</p>
    </div>

    <div class="max-w-700px mx-auto sticky top-0 z-20 backdrop-blur-12px py-3 px-3 mb-6 rounded-12px bg-[var(--glass-bg)]">
      <div class="flex flex-wrap items-center gap-2">
        <div class="basis-full sm:basis-0 flex-1 min-w-0 relative">
          <input
            v-model="keyword"
            class="t-input t-control w-full py-2 pl-3.5 pr-8 text-sm rounded-lg"
            :class="keywordPending ? 'is-filter-pending' : appliedKeyword ? 'is-filter-active' : ''"
            :placeholder="t('t_isay_search_placeholder')"
            @keyup.enter="handleSearch"
          />
          <button v-if="keyword" class="absolute right-2 top-1/2 -translate-y-1/2 w-5 h-5 flex items-center justify-center text-sm t-text-muted hover:t-text-secondary cursor-pointer bg-transparent border-none" @click="keyword = ''; handleSearch()">x</button>
        </div>
        <button class="isay-icon-btn" :class="{ 'is-filter-has-pending': keywordPending }" :title="t('t_isay_search')" @click="handleSearch">
          <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" class="w-4.5 h-4.5"><circle cx="11" cy="11" r="8"/><line x1="21" y1="21" x2="16.65" y2="16.65"/></svg><span>{{ t('t_isay_search') }}</span>
        </button>
        <button class="isay-icon-btn" :class="{ 'isay-spinning': refreshing }" :title="t('t_isay_refresh')" @click="handleRefresh">
          <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" class="w-4.5 h-4.5"><path d="M21 2v6h-6"/><path d="M3 12a9 9 0 0 1 15-6.7L21 8"/><path d="M3 22v-6h6"/><path d="M21 12a9 9 0 0 1-15 6.7L3 16"/></svg><span>{{ t('t_isay_refresh') }}</span>
        </button>
        <router-link to="/" class="isay-icon-btn" :title="t('t_isay_home')">
          <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" class="w-4.5 h-4.5"><path d="M3 9l9-7 9 7v11a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/><polyline points="9 22 9 12 15 12 15 22"/></svg><span>{{ t('t_isay_home') }}</span>
        </router-link>
      </div>
    </div>

    <div class="max-w-700px mx-auto">
      <div v-if="loading" class="text-center py-15 t-text-muted text-sm">
        <span class="inline-block w-5 h-5 border-2 border-current border-t-transparent rounded-full animate-spin"></span>
      </div>

      <div v-else-if="!list.length" class="text-center py-15 t-text-muted text-sm">{{ keyword ? t('t_isay_no_match') : t('t_isay_empty') }}</div>

      <div v-else class="flex flex-col gap-6">
        <div v-for="item in list" :key="item.id" class="isay-card">
          <div class="text-sm t-text-muted mb-3">{{ formatDate(item.createTime) }}</div>
          <div class="isay-body" v-html="renderMarkdown(item.content)"></div>
        </div>
      </div>

      <div v-if="!loading && hasMore" class="text-center py-8">
        <button class="isay-load-btn" :disabled="loadingMore" @click="loadMore">
          <span v-if="loadingMore" class="inline-block w-4 h-4 border-2 border-current border-t-transparent rounded-full animate-spin mr-2"></span>
          {{ loadingMore ? t('t_isay_loading') : t('t_isay_load_more') }}
        </button>
      </div>
    </div>
  </div>
</template>

<script setup>
import { ref, computed, onMounted, onUnmounted } from 'vue'
import { useI18n } from 'vue-i18n'
import { marked } from 'marked'
import DOMPurify from 'dompurify'

import { createHttp } from '@/shared/libs/http.js'
import { getClientBaseApi } from '@/shared/libs/backend_config.js'
import { clientBackendUnavailable, gateHttp, onBackendRecovered } from '@/shared/libs/backend_state.js'
import { formatDateTimeShort } from '@/shared/libs/lib.js'
import { useTheme } from '@/client/theme/index.js'
import FloatingControlDock from '@/client/components/floating_control_dock.vue'

const { t } = useI18n()
const { themes, currentTheme, isDark, isLightBg, theme, cssVars, bgStyle, setTheme, toggleDark } = useTheme()

const onResponse = (res, json) => {
  if (!res) return json
  if (!res.ok) return { code: res.status, msg: 'error', data: null }
  return json
}
// 套故障闸门：后端不可达时短路请求并拉起整站蒙层，各调用点原有的 res.code === 200 守卫照常生效
const request = gateHttp(createHttp({ baseURL: getClientBaseApi, timeout: 30000, onResponse }), clientBackendUnavailable)

const renderMarkdown = (md) => DOMPurify.sanitize(marked.parse(md || ''))
const formatDate = (val) => formatDateTimeShort(val)

const list = ref([])
const loading = ref(true)
const loadingMore = ref(false)
const refreshing = ref(false)
const total = ref(0)
const pageNum = ref(1)
const pageSize = 20
const keyword = ref('')
const appliedKeyword = ref('')
const keywordPending = computed(() => keyword.value.trim() !== appliedKeyword.value)

const hasMore = computed(() => list.value.length < total.value)

const fetchList = async (append = false) => {
  const kw = keyword.value.trim()
  appliedKeyword.value = kw
  const params = { pageNum: pageNum.value, pageSize }
  if (kw) params.keyword = kw
  const res = await request({ url: '/isay/public', method: 'GET', params })
  if (res.code === 200 && res.data) {
    if (append) {
      list.value.push(...res.data.rows)
    } else {
      list.value = res.data.rows
    }
    total.value = res.data.total
  }
}

const handleSearch = () => {
  pageNum.value = 1
  loading.value = true
  fetchList().finally(() => { loading.value = false })
}

const handleRefresh = async () => {
  refreshing.value = true
  pageNum.value = 1
  await fetchList()
  refreshing.value = false
}

const loadMore = async () => {
  loadingMore.value = true
  const nextPage = pageNum.value + 1
  const params = { pageNum: nextPage, pageSize, ...(appliedKeyword.value ? { keyword: appliedKeyword.value } : {}) }
  const res = await request({ url: '/isay/public', method: 'GET', params })
  if (res.code === 200 && res.data) {
    list.value.push(...res.data.rows)
    total.value = res.data.total
    pageNum.value = nextPage
  }
  loadingMore.value = false
}

// 首屏拉取。用 handleSearch 而非裸 fetchList：它会重置页码并接管 loading，与「恢复后补发」共用同一入口
handleSearch()

// 后端恢复后补发主请求：故障期间闸门把请求短路成 503，list 仍是空数组且 loading 已关，
// 蒙层自动恢复只收起遮罩不 reload(有意为之，见 backend_unavailable.vue 的 recover 注释)，
// 不补这一发用户会一直看到「暂无内容」而不是真实数据
onBackendRecovered(clientBackendUnavailable, handleSearch)
</script>

<style scoped>
.isay-icon-btn {
  min-height: var(--client-control-height);
  padding: 0 10px;
  gap: 6px;
  display: flex;
  align-items: center;
  justify-content: center;
  border-radius: 8px;
  border: 1px solid var(--client-control-line);
  background: var(--glass-bg);
  color: var(--text-secondary);
  cursor: pointer;
  transition: color 0.2s, filter 0.2s;
  text-decoration: none;
  backdrop-filter: var(--glass-blur);
}
.isay-icon-btn:hover { color: var(--text-primary); filter: brightness(1.05); }
.isay-icon-btn.is-filter-has-pending { box-shadow: 0 0 0 2px color-mix(in srgb, var(--stat-amber, #f59e0b) 42%, transparent); }
.isay-spinning svg { animation: spin 0.6s linear; }
@keyframes spin { from { transform: rotate(0deg); } to { transform: rotate(360deg); } }

.isay-card {
  padding: 20px 24px;
  background: var(--glass-bg);
  border-radius: 12px;
  border: 1px solid var(--glass-border);
  backdrop-filter: var(--glass-blur);
  transition: transform 0.2s, filter 0.2s;
}
.isay-card:hover { transform: translateY(-2px); filter: brightness(1.05); }

.isay-body { font-size: 15px; line-height: 1.8; color: var(--text-primary); }
.isay-body :deep(p) { margin: 0 0 8px; }
.isay-body :deep(p:last-child) { margin-bottom: 0; }
.isay-body :deep(blockquote) { margin: 8px 0; padding: 8px 16px; border-left: 3px solid var(--glass-border); color: var(--text-secondary); background: var(--code-bg); border-radius: 0 8px 8px 0; }
.isay-body :deep(code) { padding: 2px 6px; background: var(--code-bg); border-radius: 4px; font-size: 14px; }
.isay-body :deep(pre) { padding: 12px 16px; background: var(--code-bg); border-radius: 8px; overflow-x: auto; }
.isay-body :deep(pre code) { padding: 0; background: none; }
.isay-body :deep(img) { max-width: 100%; border-radius: 8px; }
.isay-body :deep(ul), .isay-body :deep(ol) { padding-left: 20px; margin: 8px 0; }

.isay-load-btn {
  display: inline-flex;
  align-items: center;
  padding: 8px 24px;
  border-radius: 8px;
  border: 1px solid var(--glass-border);
  background: var(--glass-bg);
  color: var(--text-primary);
  font-size: 14px;
  cursor: pointer;
  transition: filter 0.2s;
  backdrop-filter: var(--glass-blur);
}
.isay-load-btn:hover:not(:disabled) { filter: brightness(1.05); }
.isay-load-btn:disabled { opacity: 0.6; cursor: not-allowed; }
</style>
