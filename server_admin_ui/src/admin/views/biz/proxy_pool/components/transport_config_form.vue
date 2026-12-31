<template>
  <div v-config-diff="diff" :inert="saving" class="space-y-4">
    <div v-if="showInheritHint" class="text-sm text-t-muted">"默认"表示使用上级配置的值，数字输入框留空同理；全局配置层无上级，留空/默认使用系统内置值</div>

    <!-- 连接池 -->
    <div>
      <div class="text-sm font-medium text-t-secondary mb-2 flex items-center gap-1.5">
        <span>连接池</span>
        <span v-if="diff.sectionCount('pool') > 0" class="config-diff-badge">{{ diff.sectionCount('pool') }}</span>
      </div>
      <div class="grid grid-cols-2 gap-x-6 gap-y-2">
        <div class="config-field flex items-center justify-between py-0.5" data-config-key="connections">
          <span class="config-field-label text-sm">最大连接数</span>
          <el-input-number v-model="local.connections" :min="1" :placeholder="String(inherited.connections ?? 240)" class="field-w-32" controls-position="right" @change="emit" />
        </div>
        <div class="config-field flex items-center justify-between py-0.5" data-config-key="pipelining">
          <span class="config-field-label text-sm">管线化深度</span>
          <el-input-number v-model="local.pipelining" :min="1" :placeholder="String(inherited.pipelining ?? 1)" class="field-w-32" controls-position="right" @change="emit" />
        </div>
        <div class="config-field flex items-center justify-between py-0.5" data-config-key="allowH2">
          <span class="config-field-label text-sm">启用 HTTP/2</span>
          <el-select :model-value="local.allowH2 ?? ''" class="field-w-28" @change="v => { local.allowH2 = v === '' ? undefined : v; emit() }">
            <el-option label="默认" value="" />
            <el-option label="开" :value="true" />
            <el-option label="关" :value="false" />
          </el-select>
        </div>
        <div class="config-field flex items-center justify-between py-0.5" data-config-key="keepAliveTimeout">
          <span class="config-field-label text-sm">空闲超时 (s)</span>
          <el-input-number v-model="local.keepAliveTimeout" :min="0" :placeholder="String((inherited.keepAliveTimeout ?? 90000) / 1000)" class="field-w-32" controls-position="right" @change="emit" />
        </div>
        <div class="config-field flex items-center justify-between py-0.5" data-config-key="keepAliveMaxTimeout">
          <span class="config-field-label text-sm">最大生存 (s)</span>
          <el-input-number v-model="local.keepAliveMaxTimeout" :min="0" :placeholder="String((inherited.keepAliveMaxTimeout ?? 600000) / 1000)" class="field-w-32" controls-position="right" @change="emit" />
        </div>
      </div>
    </div>

    <!-- 超时 -->
    <div>
      <div class="text-sm font-medium text-t-secondary mb-2 flex items-center gap-1.5">
        <span>超时</span>
        <span v-if="diff.sectionCount('timeout') > 0" class="config-diff-badge">{{ diff.sectionCount('timeout') }}</span>
      </div>
      <div class="grid grid-cols-2 gap-x-6 gap-y-2">
        <div class="config-field flex items-center justify-between py-0.5" data-config-key="headersTimeout">
          <span class="config-field-label text-sm">响应头超时 (s)</span>
          <el-input-number v-model="local.headersTimeout" :min="0" :placeholder="String((inherited.headersTimeout ?? 120000) / 1000)" class="field-w-32" controls-position="right" @change="emit" />
        </div>
        <div class="config-field flex items-center justify-between py-0.5" data-config-key="bodyTimeout">
          <span class="config-field-label text-sm">响应体超时 (s)</span>
          <el-input-number v-model="local.bodyTimeout" :min="0" :placeholder="String((inherited.bodyTimeout ?? 600000) / 1000)" class="field-w-32" controls-position="right" @change="emit" />
        </div>
        <div class="config-field flex items-center justify-between py-0.5" data-config-key="socksTimeout">
          <span class="config-field-label text-sm">SOCKS 握手超时 (s) <el-tag type="info" class="ml-1">SOCKS</el-tag></span>
          <el-input-number v-model="local.socksTimeout" :min="0" :placeholder="String((inherited.socksTimeout ?? 10000) / 1000)" class="field-w-32" controls-position="right" @change="emit" />
        </div>
      </div>
    </div>

    <!-- TCP -->
    <div>
      <div class="text-sm font-medium text-t-secondary mb-2 flex items-center gap-1.5">
        <span>TCP</span>
        <span v-if="diff.sectionCount('tcp') > 0" class="config-diff-badge">{{ diff.sectionCount('tcp') }}</span>
      </div>
      <div class="grid grid-cols-2 gap-x-6 gap-y-2">
        <div class="config-field flex items-center justify-between py-0.5" data-config-key="tcpNoDelay">
          <span class="config-field-label text-sm">禁用 Nagle (NoDelay)</span>
          <el-select :model-value="local.tcpNoDelay ?? ''" class="field-w-28" @change="v => { local.tcpNoDelay = v === '' ? undefined : v; emit() }">
            <el-option label="默认" value="" />
            <el-option label="开" :value="true" />
            <el-option label="关" :value="false" />
          </el-select>
        </div>
        <div class="config-field flex items-center justify-between py-0.5" data-config-key="tcpKeepAlive">
          <span class="config-field-label text-sm">TCP KeepAlive</span>
          <el-select :model-value="local.tcpKeepAlive ?? ''" class="field-w-28" @change="v => { local.tcpKeepAlive = v === '' ? undefined : v; emit() }">
            <el-option label="默认" value="" />
            <el-option label="开" :value="true" />
            <el-option label="关" :value="false" />
          </el-select>
        </div>
        <div class="config-field flex items-center justify-between py-0.5" data-config-key="tcpKeepAliveInitialDelay">
          <span class="config-field-label text-sm">KeepAlive 延迟 (s)</span>
          <el-input-number v-model="local.tcpKeepAliveInitialDelay" :min="0" :placeholder="String((inherited.tcpKeepAliveInitialDelay ?? 30000) / 1000)" class="field-w-32" controls-position="right" @change="emit" />
        </div>
      </div>
    </div>

    <!-- TLS -->
    <div>
      <div class="text-sm font-medium text-t-secondary mb-2 flex items-center gap-1.5">
        <span>TLS</span>
        <span v-if="diff.sectionCount('tls') > 0" class="config-diff-badge">{{ diff.sectionCount('tls') }}</span>
      </div>
      <div class="grid grid-cols-2 gap-x-6 gap-y-2">
        <div class="config-field flex items-center justify-between py-0.5" data-config-key="maxCachedSessions">
          <span class="config-field-label text-sm">Session 缓存数</span>
          <el-input-number v-model="local.maxCachedSessions" :min="0" :placeholder="String(inherited.maxCachedSessions ?? 100)" class="field-w-32" controls-position="right" @change="emit" />
        </div>
        <div class="config-field flex items-center justify-between py-0.5" data-config-key="tlsFingerprintProfileId">
          <span class="config-field-label text-sm">TLS 指纹</span>
          <el-select v-model="local.tlsFingerprintProfileId" placeholder="不启用" clearable class="field-w-48" :disabled="tlsProfilesUnavailable" @change="emit">
            <el-option :value="0" label="不启用" />
            <el-option :value="-1" label="随机 (每次创建连接池时随机选)" />
            <el-option v-for="p in tlsProfiles" :key="p.id" :value="p.id" :label="p.name" />
          </el-select>
        </div>
        <div v-if="tlsProfilesUnavailable" class="col-span-2 text-sm text-yellow-600">
          TLS 指纹列表暂不可用，当前仅可选择“不启用”或保留已有值
        </div>
        <div class="config-field flex items-center justify-between py-0.5" data-config-key="socksTlsVerify">
          <span class="config-field-label text-sm">SOCKS5+TLS 证书校验 <el-tag type="info" class="ml-1">SOCKS+TLS</el-tag></span>
          <el-select :model-value="local.socksTlsVerify ?? ''" class="field-w-28" @change="v => { local.socksTlsVerify = v === '' ? undefined : v; emit() }">
            <el-option label="默认" value="" />
            <el-option label="开" :value="true" />
            <el-option label="关" :value="false" />
          </el-select>
        </div>
      </div>
    </div>
  </div>
</template>

<script setup>
import { computed, reactive, ref, watch, onMounted } from 'vue'

import { useConfigDiff } from '@/admin/libs/config_diff.js'
import { listTlsProfilesApi } from '../http_api.js'

const props = defineProps({
  modelValue: { type: Object, default: () => ({}) },
  inherited: { type: Object, default: () => ({}) },
  showInheritHint: { type: Boolean, default: true },
  saving: Boolean,
})

const emits = defineEmits(['update:modelValue'])

const tlsProfiles = ref([])
const tlsProfilesUnavailable = ref(false)
onMounted(async () => {
  const res = await listTlsProfilesApi()
  if (!res) {
    tlsProfiles.value = []
    tlsProfilesUnavailable.value = true
    return
  }
  if (res.code === 200) {
    tlsProfiles.value = res.data?.rows ?? res.data ?? []
    tlsProfilesUnavailable.value = false
  } else {
    tlsProfiles.value = []
    tlsProfilesUnavailable.value = true
  }
})

const MS_FIELDS = ['keepAliveTimeout', 'keepAliveMaxTimeout', 'headersTimeout', 'bodyTimeout', 'socksTimeout', 'tcpKeepAliveInitialDelay']
const msToS = (val) => (val != null ? val / 1000 : val)
const sToMs = (val) => (val != null ? val * 1000 : val)

const fromModel = (val) => {
  const r = { ...val }
  for (const f of MS_FIELDS) { if (r[f] != null) r[f] = msToS(r[f]) }
  return r
}

const local = reactive(fromModel(props.modelValue))

// 系统内置默认值（与后端默认传输配置同源，秒级展示）
const BUILTIN_DEFAULTS = {
  connections: 240,
  pipelining: 1,
  allowH2: false,
  keepAliveTimeout: 90,
  keepAliveMaxTimeout: 600,
  headersTimeout: 120,
  bodyTimeout: 600,
  socksTimeout: 10,
  tcpNoDelay: true,
  tcpKeepAlive: true,
  tcpKeepAliveInitialDelay: 30,
  maxCachedSessions: 100,
  tlsFingerprintProfileId: 0,
  socksTlsVerify: false,
}

const baseline = computed(() => {
  const inh = fromModel(props.inherited ?? {})
  const out = {}
  for (const [k, defVal] of Object.entries(BUILTIN_DEFAULTS)) {
    out[k] = inh[k] != null && inh[k] !== '' ? inh[k] : defVal
  }
  return out
})

const effective = computed(() => {
  const base = baseline.value
  const out = {}
  for (const k of Object.keys(BUILTIN_DEFAULTS)) {
    const v = local[k]
    out[k] = v != null && v !== '' ? v : base[k]
  }
  return out
})

const diff = useConfigDiff(effective, baseline, {
  editSource: local,
  saving: () => props.saving,
  onRevert: () => emit(),
  sections: {
    pool: ['connections', 'pipelining', 'allowH2', 'keepAliveTimeout', 'keepAliveMaxTimeout'],
    timeout: ['headersTimeout', 'bodyTimeout', 'socksTimeout'],
    tcp: ['tcpNoDelay', 'tcpKeepAlive', 'tcpKeepAliveInitialDelay'],
    tls: ['maxCachedSessions', 'tlsFingerprintProfileId', 'socksTlsVerify'],
  },
})

const markSaved = () => diff.markSaved(fromModel(props.modelValue ?? {}))
markSaved()
defineExpose({ markSaved })

watch(() => props.modelValue, (val) => {
  const converted = fromModel(val)
  Object.assign(local, {
    tcpNoDelay: undefined, tcpKeepAlive: undefined, tcpKeepAliveInitialDelay: undefined,
    connections: undefined, pipelining: undefined, allowH2: undefined,
    keepAliveTimeout: undefined, keepAliveMaxTimeout: undefined,
    headersTimeout: undefined, bodyTimeout: undefined, socksTimeout: undefined,
    maxCachedSessions: undefined, tlsFingerprintProfileId: undefined, socksTlsVerify: undefined,
    ...converted,
  })
}, { deep: true })

const emit = () => {
  const out = {}
  for (const [k, v] of Object.entries(local)) {
    if (v !== undefined && v !== null && v !== '') {
      out[k] = MS_FIELDS.includes(k) ? sToMs(v) : v
    } else {
      out[k] = null
    }
  }
  emits('update:modelValue', out)
}
</script>

<script>
export default { name: 'TransportConfigForm' }
</script>
