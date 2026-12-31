<template>
  <div>
    <div class="table-toolbar">
      <div class="table-toolbar__actions">
      <el-button type="primary" @click="openDialog()" v-if="hasPermiOr(['biz:proxy:add'])">新增配置</el-button>
      <el-popconfirm v-if="hasPermiOr(['biz:proxy:remove'])" :title="`确定删除选中的 ${selectedRows.length} 条？`" @confirm="batchDelete">
        <template #reference>
          <el-button type="danger" :disabled="!selectedRows.length">批量删除 ({{ selectedRows.length }})</el-button>
        </template>
      </el-popconfirm>
      <el-dropdown v-if="hasPermiOr(['biz:proxy:add'])" @command="batchImportPresets" trigger="click">
        <el-button>一键导入预设<el-icon class="ml-1"><ArrowDown /></el-icon></el-button>
        <template #dropdown>
          <el-dropdown-menu>
            <el-dropdown-item command="all">全部导入 ({{ TLS_PRESETS.length }} 个)</el-dropdown-item>
            <el-dropdown-item v-for="p in TLS_PRESETS" :key="p.name" :command="p.name">{{ p.name }}</el-dropdown-item>
          </el-dropdown-menu>
        </template>
      </el-dropdown>
      </div>
    </div>

    <VirtualTable row-key="id" ref="tableRef" :data="profiles" v-loading="loading" border :height="tableMaxHeight" @selection-change="onSelectionChange">
      <VirtualTableColumn type="selection" width="45" />
      <VirtualTableColumn prop="id" label="ID" width="80" show-overflow-tooltip>
        <template #default="{ row }"><span class="cursor-pointer" @click="copy(row.id)">{{ row.id }}</span></template>
      </VirtualTableColumn>
      <VirtualTableColumn prop="name" label="名称" min-width="150" show-overflow-tooltip>
        <template #default="{ row }"><span class="cursor-pointer" @click="copy(row.name)">{{ row.name }}</span></template>
      </VirtualTableColumn>
      <VirtualTableColumn prop="description" label="描述" min-width="200" show-overflow-tooltip />
      <!-- 纯展示标签用 span + tag()：el-tag 渲染出来就是 <span class="el-tag">，class 一致视觉相同、0 组件实例 -->
      <VirtualTableColumn label="状态" width="80">
        <template #default="{ row }">
          <span :class="tag({ type: row.status === 1 ? 'success' : 'info' })">{{ row.status === 1 ? '启用' : '禁用' }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="内置" width="80">
        <template #default="{ row }">
          <span v-if="row.isBuiltin" :class="tag({ type: 'warning' })">内置</span>
          <span v-else>-</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn prop="sort" label="排序" width="120" sortable><template #default="{ row }"><InlineNumber :row="row" field="sort" :min="0" :disabled="!(hasPermiOr(['biz:proxy:edit']))" :save="value => saveSort(row, value)" /></template></VirtualTableColumn>
      <!-- 操作列纯 HTML button + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js -->
      <VirtualTableColumn align="left" class-name="table-action-cell" label="操作" width="220" :fixed="isMobile ? false : 'right'">
        <template #default="{ row }">
          <div class="table-actions table-action-row" @click="onActionClick($event, row)">
              <button v-if="hasPermiOr(['biz:proxy:edit'])" type="button" :class="btn({ link: true, type: 'primary' })" data-act="edit">编辑</button>
              <button v-if="hasPermiOr(['biz:proxy:edit'])" type="button" :class="btn({ link: true })" data-act="test">测试</button>
              <button v-if="hasPermiOr(['biz:proxy:remove'])" type="button" :class="btn({ link: true, type: 'danger' })" data-act="delete">删除</button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />

    <!-- 新增/编辑弹窗 -->
    <el-dialog v-model="dialogVisible" destroy-on-close :show-close="!submitting" :close-on-click-modal="false" :close-on-press-escape="!submitting" :title="editingId ? '编辑 TLS 指纹' : '新增 TLS 指纹'" :width="isMobile ? '95%' : '720px'">
      <el-form :disabled="submitting" :inert="submitting" v-config-diff="formDiff" :model="form" label-width="auto">
        <el-form-item label="快速填充">
          <el-dropdown @command="applyPreset" trigger="click">
            <el-button>选择浏览器预设<el-icon class="ml-1"><ArrowDown /></el-icon></el-button>
            <template #dropdown>
              <el-dropdown-menu>
                <el-dropdown-item v-for="p in TLS_PRESETS" :key="p.name" :command="p.name">{{ p.name }}</el-dropdown-item>
              </el-dropdown-menu>
            </template>
          </el-dropdown>
        </el-form-item>
        <el-form-item label="名称" required>
          <el-input v-model="form.name" placeholder="配置名称" />
        </el-form-item>
        <el-form-item label="描述">
          <el-input v-model="form.description" type="textarea" :rows="2" placeholder="配置描述" />
        </el-form-item>
        <el-form-item label="Ciphers" data-config-key="ciphers">
          <el-input v-model="form.ciphers" type="textarea" :rows="3" placeholder="OpenSSL cipher string, 如 TLS_AES_128_GCM_SHA256:TLS_AES_256_GCM_SHA384:..." />
        </el-form-item>
        <el-form-item label="ECDH Curve" data-config-key="ecdhCurve">
          <el-input v-model="form.ecdhCurve" placeholder="如 X25519:P-256:P-384" />
        </el-form-item>
        <el-form-item label="Sigalgs" data-config-key="sigalgs">
          <el-input v-model="form.sigalgs" type="textarea" :rows="2" placeholder="签名算法, 如 ecdsa_secp256r1_sha256:rsa_pss_rsae_sha256:..." />
        </el-form-item>
        <el-form-item label="ALPN 协议" data-config-key="alpnProtocols">
          <el-input v-model="form.alpnProtocols" placeholder="逗号分隔, 如 h2,http/1.1" />
        </el-form-item>
        <el-form-item label="最低 TLS 版本" data-config-key="minVersion">
          <el-select v-model="form.minVersion" style="width: 100%">
            <el-option label="TLSv1.2" value="TLSv1.2" />
            <el-option label="TLSv1.3" value="TLSv1.3" />
          </el-select>
        </el-form-item>
        <el-form-item label="最高 TLS 版本" data-config-key="maxVersion">
          <el-select v-model="form.maxVersion" style="width: 100%">
            <el-option label="TLSv1.2" value="TLSv1.2" />
            <el-option label="TLSv1.3" value="TLSv1.3" />
          </el-select>
        </el-form-item>
        <el-form-item label="状态" data-config-key="status">
          <el-switch v-model="form.status" :active-value="1" :inactive-value="0" />
        </el-form-item>
        <el-form-item label="排序" data-config-key="sort">
          <el-input-number v-model="form.sort" :min="0" />
        </el-form-item>
      </el-form>
      <template #footer>
        <el-button :disabled="submitting" @click="dialogVisible = false">取消</el-button>
        <el-button type="primary" plain @click="handleSubmit(false)" :loading="submitting">保存</el-button>
        <el-button type="primary" @click="handleSubmit(true)" :loading="submitting">保存并且关闭</el-button>
      </template>
    </el-dialog>

    <!-- 测试弹窗 -->
    <el-dialog v-model="testDialogVisible" title="测试 TLS 指纹" :width="isMobile ? '95%' : '600px'" :close-on-click-modal="false">
      <el-form :model="testForm" label-width="auto">
        <el-form-item label="配置名称">
          <el-input :model-value="testProfileName" disabled />
        </el-form-item>
        <el-form-item label="目标地址" required>
          <div class="flex gap-2 w-full">
            <el-input v-model="testForm.host" placeholder="host:port" class="flex-1" />
            <el-dropdown @command="v => testForm.host = v" trigger="click">
              <el-button>预设<el-icon class="ml-1"><ArrowDown /></el-icon></el-button>
              <template #dropdown>
                <el-dropdown-menu>
                  <el-dropdown-item command="api.anthropic.com:443">api.anthropic.com (Claude)</el-dropdown-item>
                  <el-dropdown-item command="api.openai.com:443">api.openai.com (OpenAI)</el-dropdown-item>
                  <el-dropdown-item command="q.us-east-1.amazonaws.com:443">q.us-east-1.amazonaws.com (Kiro)</el-dropdown-item>
                  <el-dropdown-item command="generativelanguage.googleapis.com:443">googleapis.com (Gemini)</el-dropdown-item>
                  <el-dropdown-item command="www.google.com:443">www.google.com</el-dropdown-item>
                  <el-dropdown-item command="www.cloudflare.com:443">www.cloudflare.com</el-dropdown-item>
                </el-dropdown-menu>
              </template>
            </el-dropdown>
          </div>
        </el-form-item>
      </el-form>
      <div v-if="testResult" class="mt-4 bg-t-surface border rounded-lg p-4">
        <div class="text-sm font-medium mb-2">测试结果</div>
        <div class="text-sm space-y-1">
          <div><span class="text-t-secondary">状态: </span>
            <el-tag :type="testResult.success ? 'success' : 'danger'">{{ testResult.success ? '成功' : '失败' }}</el-tag>
          </div>
          <div v-if="testResult.negotiatedCipher"><span class="text-t-secondary">协商密码套件: </span><span class="font-mono cursor-pointer" @click="copy(testResult.negotiatedCipher)" title="点击复制">{{ testResult.negotiatedCipher }}</span></div>
          <div v-if="testResult.negotiatedProtocol"><span class="text-t-secondary">协商协议: </span><span class="font-mono cursor-pointer" @click="copy(testResult.negotiatedProtocol)" title="点击复制">{{ testResult.negotiatedProtocol }}</span></div>
          <div v-if="testResult.tlsVersion"><span class="text-t-secondary">TLS 版本: </span><span class="font-mono cursor-pointer" @click="copy(testResult.tlsVersion)" title="点击复制">{{ testResult.tlsVersion }}</span></div>
          <div v-if="testResult.error"><span class="text-t-secondary">错误: </span><span class="text-red-600">{{ testResult.error }}</span></div>
        </div>
      </div>
      <template #footer>
        <el-button @click="testDialogVisible = false">关闭</el-button>
        <el-button type="primary" @click="handleTest" :loading="testing">测试</el-button>
      </template>
    </el-dialog>
  </div>
</template>

<script setup>
import { ref, computed } from 'vue'
import { ElMessage } from 'element-plus'
import { ArrowDown } from '@element-plus/icons-vue'

import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import InlineNumber from '@/admin/components/inline_number.vue'
import useAppStore from '@/admin/store/modules/app.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { useConfigDiff } from '@/admin/libs/config_diff.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { copyToClipboard } from '@/admin/libs/modal.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import * as httpApis from '../http_api.js'

const saveSort = async (row, sort) => {
  const detail = await httpApis.getTlsProfileApi(row.id)
  if (detail?.code !== 200) return detail
  return httpApis.updateTlsProfileApi(row.id, { ...detail.data, sort })
}

const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')
const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)

// 纯 HTML 按钮/标签的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn/tag 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
const { btn, tag, openConfirm, resetTooltip, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => openDialog(row),
  test: (row) => openTestDialog(row),
  // 破坏性操作走共用单实例 popconfirm，文案与原 el-popconfirm 逐字一致
  delete: (row, el) => openConfirm(el, '确定删除？', () => handleDelete(row.id), { width: 150, confirmButtonType: 'danger' }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

// [人工决策-2026-08-05 10:52:31] 复制收口到 admin/libs/modal.js 的 copyToClipboard(底层 shared/libs/clipboard.js)
const copy = (val) => { if (val == null || val === '') return; copyToClipboard(String(val), { silent: true }) }

// 2026 年最新浏览器 TLS 指纹预设（数据源: curl-impersonate 真实浏览器抓包签名）
const TLS_PRESETS = [
  {
    name: 'Chrome 136+',
    description: 'Chrome 136+ on Windows/macOS TLS fingerprint (2026)',
    ciphers: 'TLS_AES_128_GCM_SHA256:TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256:ECDHE-ECDSA-AES128-GCM-SHA256:ECDHE-RSA-AES128-GCM-SHA256:ECDHE-ECDSA-AES256-GCM-SHA384:ECDHE-RSA-AES256-GCM-SHA384:ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-CHACHA20-POLY1305:ECDHE-RSA-AES128-SHA:ECDHE-RSA-AES256-SHA:AES128-GCM-SHA256:AES256-GCM-SHA384:AES128-SHA:AES256-SHA',
    ecdhCurve: 'X25519:P-256:P-384',
    sigalgs: 'ecdsa_secp256r1_sha256:rsa_pss_rsae_sha256:rsa_pkcs1_sha256:ecdsa_secp384r1_sha384:rsa_pss_rsae_sha384:rsa_pkcs1_sha384:rsa_pss_rsae_sha512:rsa_pkcs1_sha512',
    alpnProtocols: 'h2,http/1.1',
    minVersion: 'TLSv1.2',
    maxVersion: 'TLSv1.3',
  },
  {
    name: 'Firefox 144+',
    description: 'Firefox 144+ TLS fingerprint (2026)',
    ciphers: 'TLS_AES_128_GCM_SHA256:TLS_CHACHA20_POLY1305_SHA256:TLS_AES_256_GCM_SHA384:ECDHE-ECDSA-AES128-GCM-SHA256:ECDHE-RSA-AES128-GCM-SHA256:ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-CHACHA20-POLY1305:ECDHE-ECDSA-AES256-GCM-SHA384:ECDHE-RSA-AES256-GCM-SHA384:ECDHE-ECDSA-AES256-SHA:ECDHE-ECDSA-AES128-SHA:ECDHE-RSA-AES128-SHA:ECDHE-RSA-AES256-SHA:AES128-GCM-SHA256:AES256-GCM-SHA384:AES128-SHA:AES256-SHA',
    ecdhCurve: 'X25519:P-256:P-384:P-521',
    sigalgs: 'ecdsa_secp256r1_sha256:ecdsa_secp384r1_sha384:ecdsa_secp521r1_sha512:rsa_pss_rsae_sha256:rsa_pss_rsae_sha384:rsa_pss_rsae_sha512:rsa_pkcs1_sha256:rsa_pkcs1_sha384:rsa_pkcs1_sha512',
    alpnProtocols: 'h2,http/1.1',
    minVersion: 'TLSv1.2',
    maxVersion: 'TLSv1.3',
  },
  {
    name: 'Safari 18.4 (macOS)',
    description: 'Safari 18.4 on macOS Sequoia TLS fingerprint (2026)',
    ciphers: 'TLS_AES_128_GCM_SHA256:TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256:ECDHE-ECDSA-AES256-GCM-SHA384:ECDHE-ECDSA-AES128-GCM-SHA256:ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-AES256-GCM-SHA384:ECDHE-RSA-AES128-GCM-SHA256:ECDHE-RSA-CHACHA20-POLY1305:ECDHE-ECDSA-AES256-SHA:ECDHE-ECDSA-AES128-SHA:ECDHE-RSA-AES256-SHA:ECDHE-RSA-AES128-SHA:AES256-GCM-SHA384:AES128-GCM-SHA256:AES256-SHA:AES128-SHA',
    ecdhCurve: 'X25519:P-256:P-384:P-521',
    sigalgs: 'ecdsa_secp256r1_sha256:rsa_pss_rsae_sha256:ecdsa_secp384r1_sha384:ecdsa_secp521r1_sha512:rsa_pss_rsae_sha384:rsa_pss_rsae_sha512:rsa_pkcs1_sha256:rsa_pkcs1_sha384:rsa_pkcs1_sha512',
    alpnProtocols: 'h2,http/1.1',
    minVersion: 'TLSv1.2',
    maxVersion: 'TLSv1.3',
  },
  {
    name: 'Safari 26 (macOS Tahoe)',
    description: 'Safari 26 on macOS Tahoe TLS fingerprint (2026)',
    ciphers: 'TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256:TLS_AES_128_GCM_SHA256:ECDHE-ECDSA-AES256-GCM-SHA384:ECDHE-ECDSA-AES128-GCM-SHA256:ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-AES256-GCM-SHA384:ECDHE-RSA-AES128-GCM-SHA256:ECDHE-RSA-CHACHA20-POLY1305:ECDHE-ECDSA-AES256-SHA:ECDHE-ECDSA-AES128-SHA:ECDHE-RSA-AES256-SHA:ECDHE-RSA-AES128-SHA:AES256-GCM-SHA384:AES128-GCM-SHA256:AES256-SHA:AES128-SHA',
    ecdhCurve: 'X25519:P-256:P-384:P-521',
    sigalgs: 'ecdsa_secp256r1_sha256:rsa_pss_rsae_sha256:ecdsa_secp384r1_sha384:ecdsa_secp521r1_sha512:rsa_pss_rsae_sha384:rsa_pss_rsae_sha512:rsa_pkcs1_sha256:rsa_pkcs1_sha384:rsa_pkcs1_sha512',
    alpnProtocols: 'h2,http/1.1',
    minVersion: 'TLSv1.2',
    maxVersion: 'TLSv1.3',
  },
  {
    name: 'Node.js 24.x',
    description: 'Node.js 24.x default TLS (OpenSSL defaults)',
    ciphers: '',
    ecdhCurve: 'X25519:P-256:P-384',
    sigalgs: '',
    alpnProtocols: 'http/1.1',
    minVersion: 'TLSv1.2',
    maxVersion: 'TLSv1.3',
  },
]

const applyPreset = (presetName) => {
  const preset = TLS_PRESETS.find(p => p.name === presetName)
  if (!preset) return
  form.value.name = preset.name
  form.value.description = preset.description
  form.value.ciphers = preset.ciphers
  form.value.ecdhCurve = preset.ecdhCurve
  form.value.sigalgs = preset.sigalgs
  form.value.alpnProtocols = preset.alpnProtocols
  form.value.minVersion = preset.minVersion
  form.value.maxVersion = preset.maxVersion
}

const importing = ref(false)
const batchImportPresets = async (command) => {
  const targets = command === 'all' ? TLS_PRESETS : TLS_PRESETS.filter(p => p.name === command)
  if (!targets.length) return
  importing.value = true
  let success = 0
  for (const preset of targets) {
    const payload = {
      ...preset,
      alpnProtocols: preset.alpnProtocols.split(',').map(s => s.trim()).filter(Boolean),
      status: 1, sort: 0,
    }
    const res = await httpApis.createTlsProfileApi(payload)
    if (res && res.code === 200) success++
  }
  importing.value = false
  ElMessage.success(`已导入 ${success}/${targets.length} 个预设`)
  fetchProfiles()
}

const profiles = ref([])
const loading = ref(false)
const selectedRows = ref([])
const onSelectionChange = (rows) => { selectedRows.value = rows }

const dialogVisible = ref(false)
const editingId = ref(null)
const submitting = ref(false)

const defaultForm = () => ({
  name: '', description: '', ciphers: '', ecdhCurve: '', sigalgs: '',
  alpnProtocols: '', minVersion: 'TLSv1.2', maxVersion: 'TLSv1.3', status: 1, sort: 0,
})
const form = ref(defaultForm())
const formDiff = useConfigDiff(form, defaultForm, {
  saving: submitting,
  ignore: ['id', 'name', 'description'],
  enabled: () => dialogVisible.value,
})

const testDialogVisible = ref(false)
const testForm = ref({ profileId: null, host: '' })
const testProfileName = ref('')
const testResult = ref(null)
const testing = ref(false)

// ========== 列表 ==========
const fetchProfiles = async () => {
  loading.value = true
  const res = await httpApis.listTlsProfilesApi()
  loading.value = false
  if (!res) return
  // 整表替换前清共用弹层的行内锚点（见 libs/table_popper.js）
  resetTooltip()
  resetConfirm()
  if (res.data) profiles.value = res.data.rows ?? res.data ?? []
}
fetchProfiles()

// ========== 新增/编辑 ==========
const openDialog = (row) => {
  if (row) {
    editingId.value = row.id
    form.value = {
      name: row.name, description: row.description ?? '', ciphers: row.ciphers ?? '',
      ecdhCurve: row.ecdhCurve ?? '', sigalgs: row.sigalgs ?? '',
      alpnProtocols: Array.isArray(row.alpnProtocols) ? row.alpnProtocols.join(',') : (row.alpnProtocols ?? ''),
      minVersion: row.minVersion ?? 'TLSv1.2', maxVersion: row.maxVersion ?? 'TLSv1.3',
      status: row.status ?? 1, sort: row.sort ?? 0,
    }
  } else {
    editingId.value = null
    form.value = defaultForm()
  }
  dialogVisible.value = true
}

const buildPayload = () => {
  const data = { ...form.value }
  // alpnProtocols 转数组
  if (typeof data.alpnProtocols === 'string') {
    data.alpnProtocols = data.alpnProtocols.split(',').map(s => s.trim()).filter(Boolean)
  }
  return data
}

// closeAfter=true 保存后关弹窗；false 只保存、留在弹窗继续改（新建成功后切成编辑态）
const handleSubmit = async (closeAfter = true) => {
  if (submitting.value) return
  if (!form.value.name?.trim()) { ElMessage.error('请填写名称'); return }
  submitting.value = true
  try {
    const payload = buildPayload()
    if (editingId.value) {
      const res = await httpApis.updateTlsProfileApi(editingId.value, payload)
      if (!res || res.code !== 200) return
    } else {
      const res = await httpApis.createTlsProfileApi(payload)
      if (!res || res.code !== 200) return
      if (res.data?.id) editingId.value = res.data.id
    }
    formDiff.markSaved()
    ElMessage.success('保存成功')
    fetchProfiles()
    if (closeAfter) dialogVisible.value = false
  } finally {
    submitting.value = false
  }
}

// ========== 删除 ==========
const handleDelete = async (id) => {
  const res = await httpApis.deleteTlsProfileApi(id)
  if (!res || res.code !== 200) return
  ElMessage.success('删除成功')
  profiles.value = profiles.value.filter(p => p.id !== id)
}

const batchDelete = async () => {
  let success = 0
  for (const row of selectedRows.value) {
    const res = await httpApis.deleteTlsProfileApi(row.id)
    if (res && res.code === 200) success++
  }
  ElMessage.success(`已删除 ${success}/${selectedRows.value.length} 条`)
  selectedRows.value = []
  fetchProfiles()
}

// ========== 测试 ==========
const openTestDialog = (row) => {
  testForm.value = { profileId: row.id, host: '' }
  testProfileName.value = row.name
  testResult.value = null
  testDialogVisible.value = true
}

const handleTest = async () => {
  if (!testForm.value.host?.trim()) { ElMessage.error('请填写目标地址'); return }
  testing.value = true
  testResult.value = null
  let raw = testForm.value.host.trim().replace(/^https?:\/\//, '').replace(/\/.*$/, '')
  let host, port = 443
  if (raw.startsWith('[')) {
    // IPv6: [::1]:443
    const closeBracket = raw.indexOf(']')
    host = raw.slice(1, closeBracket)
    const afterBracket = raw.slice(closeBracket + 1)
    if (afterBracket.startsWith(':')) port = parseInt(afterBracket.slice(1)) || 443
  } else {
    const lastColon = raw.lastIndexOf(':')
    if (lastColon > 0 && !isNaN(parseInt(raw.slice(lastColon + 1)))) {
      host = raw.slice(0, lastColon)
      port = parseInt(raw.slice(lastColon + 1)) || 443
    } else {
      host = raw
    }
  }
  const payload = { profileId: testForm.value.profileId, host, port }
  const res = await httpApis.testTlsProfileApi(payload)
  testing.value = false
  if (!res) return
  if (res.code === 200 && res.data) {
    const d = res.data
    testResult.value = {
      success: d.protocol !== 'error' && d.protocol !== 'timeout',
      negotiatedCipher: d.cipher,
      negotiatedProtocol: d.protocol,
      error: d.error,
    }
  } else {
    testResult.value = { success: false, error: res.msg ?? '测试失败' }
  }
}
</script>
