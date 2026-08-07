<!-- client 整站故障蒙层: 当前选中的后端不可用时盖住页面, 持续探测自动恢复, 并给出切换后端的出口 -->
<!-- 挂在 App.vue 常驻。故障态由 backend_state.js 的 gateHttp 在各 client 请求实例上置位 -->
<!-- 移植自同源 llysc client/components/backend_error.vue: 玻璃态自造件(client 禁用 Element Plus) + 文案走 i18n + 绑 client 侧后端选择 -->
<template>
  <Teleport to="body">
    <Transition name="cbu-fade">
      <div v-if="showOverlay" class="fixed inset-0 z-250 flex items-center justify-center p-4 bg-black/60 backdrop-blur-sm" :style="cssVars">
        <div class="glass-card !p-0 w-full max-w-md overflow-hidden">
          <div class="px-6 pt-8 pb-6 text-center">
            <div class="w-16 h-16 mx-auto mb-4 rounded-full flex items-center justify-center" :class="recovered ? 't-status-green' : 't-status-red'">
              <Icon :icon="recovered ? 'lucide:circle-check' : 'lucide:triangle-alert'" class="w-8 h-8" />
            </div>
            <div class="text-lg font-semibold t-text mb-2">{{ recovered ? t('t_be_recovered_title') : t('t_be_title') }}</div>
            <p v-if="recovered" class="text-sm t-text-secondary">{{ autoRecovered ? t('t_be_recovered_stale') : t('t_be_recovered_desc') }}</p>
            <!-- 整句一个 key + i18n-t 插槽塞徽章：拆成「前缀+徽章+后缀」三段在英/俄语里语序对不上，
                 后缀只能留空硬凑；插槽让各语言自己决定节点位置 -->
            <I18nT v-else keypath="t_be_desc" tag="p" class="text-sm t-text-secondary" scope="global">
              <template #backend>
                <span class="inline-flex items-center gap-1 mx-1 px-2 py-0.5 rounded" style="background: var(--btn-bg)">
                  <span class="w-2 h-2 rounded-full inline-block" :style="{ background: current.color }"></span>
                  {{ currentLabel }}
                </span>
              </template>
            </I18nT>
          </div>

          <!-- 12 端逐个列出，右侧图标表达实时探测结果；容器限高滚动，矮屏也不会把重试按钮顶出视口 -->
          <div class="px-6 flex flex-col gap-2 max-h-70 overflow-y-auto">
            <button v-for="item of backendConfig.BACKEND_OPTIONS" :key="item.id" type="button"
              class="t-btn flex items-center gap-3 w-full px-4 py-3 rounded-xl text-left text-sm"
              :class="[item.id === activeId ? 't-btn-active' : '', busy ? 'opacity-50 cursor-not-allowed' : '']"
              :disabled="busy"
              @click="switchTo(item.id)">
              <span class="w-2.5 h-2.5 rounded-full flex-shrink-0" :style="{ background: item.color }"></span>
              <!-- 竖排 label/URL：窄屏 URL 较长，与右侧图标同行会挤爆，min-w-0 + truncate 让它自行截断 -->
              <span class="flex flex-col min-w-0 flex-1">
                <span class="flex items-center gap-1.5 t-text">
                  {{ item.label }}
                  <span v-if="item.id === activeId" class="text-sm t-text-muted">{{ t('t_be_current') }}</span>
                </span>
                <span class="truncate text-sm t-text-muted">{{ getUrl(item) }}</span>
              </span>
              <!-- 常驻转圈表达「正在持续监测」，探通换绿勾；不绑单轮 probing——连接被拒时一轮探测只有几毫秒，绑上去等于永远看不见 -->
              <Icon v-if="isAlive(item)" icon="lucide:check" class="w-3.5 h-3.5 flex-shrink-0 t-stat-green" />
              <Icon v-else icon="lucide:loader-circle" class="w-3.5 h-3.5 flex-shrink-0 animate-spin t-text-muted" />
            </button>
          </div>

          <div class="px-6 pt-4 pb-6">
            <!-- 自动探测在后台持续跑，按钮上带出下一轮倒计时，用户知道不点也会自己恢复 -->
            <button type="button"
              class="t-btn-primary border-none w-full flex items-center justify-center gap-2 py-2.5 rounded-xl text-sm font-medium cursor-pointer"
              :class="busy ? 'opacity-70 cursor-not-allowed' : ''"
              :disabled="busy"
              @click="retry">
              <Icon v-if="retrying" icon="lucide:loader-circle" class="w-4 h-4 animate-spin" />
              {{ retrying ? t('t_be_connecting') : t('t_be_retry') }}
              <span v-if="!retrying && !recovered" class="opacity-60">（{{ countdown }}s）</span>
            </button>
            <p v-if="retryFailed" class="text-sm t-stat-red text-center mt-2">{{ t('t_be_retry_failed') }}</p>
          </div>
        </div>
      </div>
    </Transition>
  </Teleport>
</template>

<script setup>
import { ref, computed, watch, onUnmounted } from 'vue'
import { useI18n, I18nT } from 'vue-i18n'
import { Icon } from '@iconify/vue'

import * as backendConfig from '@/shared/libs/backend_config.js'
import { clientBackendUnavailable } from '@/shared/libs/backend_state.js'
import { useTheme } from '@/client/theme/index.js'

const { t } = useI18n()
const { cssVars } = useTheme()

const showOverlay = computed(() => clientBackendUnavailable.value)

// 探测间隔退避（秒）：开局密集(比控件坞测速的 30s 灵敏得多，抖动恢复几乎无感)，连续失败后拉长封顶 15s——
// 停机发布可能持续十几分钟，固定 3s 会持续打上百次无效请求；停留在最后一档不再增长，恢复后最多等 15s
const PROBE_STEPS = [3, 3, 3, 5, 5, 8, 8, 15]
// 探测到恢复后停留时长，让用户看清「已恢复」再放行
const RECOVER_DELAY = 1500
// 手动操作的 loading 最短可见时长，见 attempt
const MIN_SPIN = 450

// 自定义地址生效时当前项显示那个地址，其余项显示各自的同源前缀
const getUrl = (item) => {
  if (item.id === backendConfig.clientBackendId.value && backendConfig.clientCustomUrl.value) return backendConfig.clientCustomUrl.value
  return location.origin + item.path
}

const current = computed(() => backendConfig.BACKEND_OPTIONS.find((b) => b.id === backendConfig.clientBackendId.value) || backendConfig.BACKEND_OPTIONS[0])
// 自定义地址生效时不高亮任何内置项，也不冒充某个后端的名字
const activeId = computed(() => (backendConfig.clientCustomUrl.value ? null : current.value.id))
const currentLabel = computed(() => (backendConfig.clientCustomUrl.value ? backendConfig.clientCustomUrl.value : current.value.label))

const retrying = ref(false)
const retryFailed = ref(false)
const probing = ref(false)
const probeCount = ref(0)
const countdown = ref(PROBE_STEPS[0])
const recovered = ref(false)
const autoRecovered = ref(false)

// 连续失败轮数决定退避档位，超出步长表停在最后一档；手动重试视为用户要求加急，归零回到最密档
const failStreak = ref(0)
const nextInterval = () => PROBE_STEPS[Math.min(failStreak.value, PROBE_STEPS.length - 1)]

// 手动操作与恢复动画期间锁按钮；自动探测不锁，否则每轮都闪一次没法点
const busy = computed(() => retrying.value || recovered.value)

// latencyMap 的键：client 自定义地址走 clientCustom（refreshLatency 单独 ping），否则用后端 id。
// probeCount===0 表示本蒙层还没跑完一轮：latencyMap 是全局共享态(控件坞测速也写)，
// 弹出瞬间里面可能是几十秒前的旧值，此时不采信
const statusKey = (item) => (item.id === backendConfig.clientBackendId.value && backendConfig.clientCustomUrl.value ? 'clientCustom' : item.id)
const isAlive = (item) => probeCount.value > 0 && backendConfig.latencyMap.value[statusKey(item)] >= 0
const currentAlive = computed(() => isAlive(current.value))

// client 是纯前端页面无占位路由，恢复只需收起蒙层。
// auto=true(自动探测)不 reload：用户没做任何操作，reload 会毁掉页面上未提交的输入；数据陈旧在提示里说明。
// 手动重试/切后端是显式动作，reload 拿干净状态（切后端还必须 reload 才能让各请求实例用上新 base）。
// 前提：自动恢复只收起遮罩、不重发任何请求，故障期间被闸门短路的主数据请求必须由页面自己补发——
// 各 client 页用 backend_state.js 的 onBackendRecovered(flag, refetch) 接住，漏接会稳定停在假空态
const recover = (auto) => {
  clientBackendUnavailable.value = false
  if (!auto) location.reload()
}

let tickTimer = null
let recoverTimer = null

const markRecovered = (auto = false) => {
  if (recovered.value) return
  recovered.value = true
  autoRecovered.value = auto
  recoverTimer = setTimeout(() => recover(auto), RECOVER_DELAY)
}

// 一轮探测：走 refreshLatencyFresh（并发 ping 全部后端 + 自定义地址；不复用在途旧轮，见其注释）
const probeOnce = async () => {
  if (probing.value || recovered.value) return
  probing.value = true
  // 手动重试失败的提示在下一轮自动探测时清掉，避免与实时状态冲突
  retryFailed.value = false
  try {
    await backendConfig.refreshLatencyFresh()
    probeCount.value++
  } finally {
    probing.value = false
  }
  if (currentAlive.value) {
    markRecovered(true)
    return
  }
  failStreak.value++
}

const tick = () => {
  if (recovered.value || probing.value || retrying.value) return
  // 后台标签页暂停倒计时，切回来由 visibilitychange 立即补一轮
  if (document.hidden) return
  countdown.value--
  if (countdown.value > 0) return
  probeOnce().then(() => { countdown.value = nextInterval() }).catch((e) => console.error(e))
}

// 标签页切回前台：用户在看这一页，重置退避立刻补一轮（后台期间倒计时是暂停的，不算退避进度）
const onVisible = () => {
  if (document.visibilityState !== 'visible' || !clientBackendUnavailable.value) return
  failStreak.value = 0
  probeOnce().then(() => { countdown.value = nextInterval() }).catch((e) => console.error(e))
}

const startProbing = () => {
  if (tickTimer) return
  retryFailed.value = false
  recovered.value = false
  autoRecovered.value = false
  probeCount.value = 0
  failStreak.value = 0
  countdown.value = PROBE_STEPS[0]
  probeOnce().then(() => { countdown.value = nextInterval() }).catch((e) => console.error(e))
  tickTimer = setInterval(tick, 1000)
  document.addEventListener('visibilitychange', onVisible)
}

const stopProbing = () => {
  if (tickTimer) clearInterval(tickTimer)
  tickTimer = null
  document.removeEventListener('visibilitychange', onVisible)
  // 成功态不在此清：蒙层此刻正在淡出，清了会闪回红色错误态；下次故障由 startProbing 归零
}

watch(clientBackendUnavailable, (unavailable) => {
  if (unavailable) startProbing()
  else stopProbing()
}, { immediate: true })

onUnmounted(() => {
  stopProbing()
  if (recoverTimer) clearTimeout(recoverTimer)
})

// 手动动作统一走一轮探测（不另写一份 probe），aliveOf 决定「通了没」，onAlive 决定通了之后做什么
const attempt = async (aliveOf, onAlive) => {
  retrying.value = true
  retryFailed.value = false
  failStreak.value = 0
  countdown.value = PROBE_STEPS[0]
  // 最短可见时长：连接被拒时 ping 只要几毫秒，不垫一下按钮的「连接中」根本闪不出来，
  // 用户会以为点击没生效而反复点。Promise.all 而非串行，不额外拖慢真实探测
  await Promise.all([backendConfig.refreshLatencyFresh(), new Promise((r) => setTimeout(r, MIN_SPIN))])
  probeCount.value++
  retrying.value = false
  if (!aliveOf()) {
    retryFailed.value = true
    return
  }
  onAlive()
  markRecovered()
}

// 切到目标内置后端：延迟按目标自己的 id 取（不走 statusKey——当前若有自定义地址会错读 clientCustom）；
// 切换必须清掉自定义地址，否则 getClientBaseApi 仍优先返回它，点了等于没切
const switchTo = (id) => attempt(
  () => backendConfig.latencyMap.value[id] >= 0,
  () => {
    if (backendConfig.clientCustomUrl.value) backendConfig.setClientCustomUrl('')
    backendConfig.setClientBackendId(id)
  },
)

// 重试当前生效地址（自定义地址生效时目标就是它，currentAlive 已按 statusKey 读 clientCustom），不改任何偏好
const retry = () => attempt(() => currentAlive.value, () => {})
</script>

<style scoped>
.cbu-fade-enter-active,
.cbu-fade-leave-active {
  transition: opacity 0.25s ease;
}
.cbu-fade-enter-from,
.cbu-fade-leave-to {
  opacity: 0;
}
</style>
