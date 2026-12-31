<template>
  <div class="app-container relative flex flex-col gap-2 md:h-[calc(100dvh_-_var(--admin-header-height))] md:min-h-0">
    <AdminFilterBar
      :quick-options="statusQuickOptions"
      :quick-value="queryParams.status || ''"
      quick-label="状态"
      :disabled="loading"
      @quick-change="onStatusQuickChange"
      @submit="handleQuery"
    >
      <el-input
        v-model="queryParams.signature"
        placeholder="短信签名"
        aria-label="短信签名"
        clearable
        class="!w-[192px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <template #actions>
        <el-button type="primary" icon="Search" native-type="submit" :loading="loading">搜索</el-button>
        <el-button :disabled="loading" @click="resetQuery">重置</el-button>
        <el-button icon="Refresh" :disabled="loading" @click="getList">刷新</el-button>
        <template v-if="hasPermiOr(['system:sms-channel:add'])">
          <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
          <el-button type="primary" plain icon="Plus" @click="handleAdd">新增</el-button>
        </template>
      </template>
    </AdminFilterBar>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:sms_channel"
      :auto-scroll="false"
      class="shrink-0"
      @pagination="getList"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        :data="channelList"
        :height="isMobile ? '80dvh' : '100%'"
        row-key="id"
      >
        <VirtualTableColumn label="编号" align="center" prop="id" width="76">
          <template #default="{ row }">
            <CopyText :value="row.id" class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="签名 / 渠道编码" prop="signature" min-width="200">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-1 py-0.5 min-w-0">
              <CopyText :value="row.signature" placeholder="未设置签名" class="font-medium text-[var(--el-text-color-primary)]" />
              <div class="flex flex-wrap items-center gap-1.5 text-[var(--el-text-color-secondary)]">
                <span :class="tag({ effect: 'plain' })">{{ channelCodeLabel(row.code) }}</span>
                <CopyText :value="row.code" class="font-mono" />
              </div>
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="网关地址 / AccessKey" prop="apiUrl" min-width="260">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 py-0.5 min-w-0">
              <CopyText :value="row.apiUrl" placeholder="默认厂商网关" class="font-mono text-[var(--el-text-color-primary)]" />
              <div v-if="row.apiKey" class="text-[var(--el-text-color-secondary)]">
                AK：<CopyText :value="row.apiKey" class="font-mono" />
              </div>
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="状态" align="center" width="96">
          <template #default="{ row }">
            <AdminStatusDot :type="row.status === '0' ? 'success' : 'danger'" :label="row.status === '0' ? '正常' : '停用'" :pulse="row.status === '0'" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'" min-width="180">
          <template #default="{ row }">
            <div class="table-action-row" @click="onActionClick($event, row)">
              <button v-if="hasPermiOr(['system:sms-channel:edit'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
              <button v-if="hasPermiOr(['system:sms-channel:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <el-dialog
      :title="title"
      v-model="open"
      width="min(740px, calc(100vw - 24px))"
      append-to-body
      align-center
      :close-on-click-modal="false"
      :close-on-press-escape="!submitting"
      :show-close="!submitting"
    >
      <el-form ref="channelRef" v-config-diff="formDiff" :model="form" :rules="rules" :disabled="submitting" label-position="top" class="admin-form-grid">
        <el-form-item label="渠道编码" prop="code" data-config-key="code">
          <el-select v-model="form.code" class="w-full" allow-create filterable default-first-option>
            <el-option label="调试(debug)" value="debug" />
            <el-option label="HTTP网关(http)" value="http" />
            <el-option label="阿里云(aliyun)" value="aliyun" />
            <el-option label="腾讯云(tencent)" value="tencent" />
          </el-select>
        </el-form-item>
        <el-form-item label="签名" prop="signature" data-config-key="signature">
          <el-input v-model="form.signature" placeholder="短信签名" />
        </el-form-item>
        <el-form-item label="网关地址" prop="apiUrl" class="admin-form-span-2" data-config-key="apiUrl">
          <el-input v-model="form.apiUrl" placeholder="http 渠道的网关地址" />
        </el-form-item>
        <el-form-item label="accessKey" prop="apiKey" data-config-key="apiKey">
          <el-input v-model="form.apiKey" placeholder="编辑时留空则保持原值" />
        </el-form-item>
        <el-form-item label="accessSecret" prop="apiSecret" data-config-key="apiSecret">
          <el-input v-model="form.apiSecret" type="password" show-password placeholder="编辑时留空则保持原值" />
        </el-form-item>
        <el-form-item label="状态" class="admin-form-span-2" data-config-key="status">
          <el-switch v-model="form.status" active-value="0" inactive-value="1" active-text="正常" inactive-text="停用" />
        </el-form-item>
      </el-form>
      <template #footer>
        <div class="dialog-footer">
          <el-button type="primary" :loading="submitting" @click="submitForm">确 定</el-button>
          <el-button :disabled="submitting" @click="cancel">取 消</el-button>
        </div>
      </template>
    </el-dialog>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="SmsChannel">
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { useConfigDiff } from '@/admin/libs/config_diff.js'
import * as smsApi from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'

const { proxy } = getCurrentInstance()
const tableRef = ref(null)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

const statusQuickOptions = [
  { label: '全部状态', value: '' },
  { label: '正常', value: '0', dot: 'success' },
  { label: '停用', value: '1', dot: 'danger' },
]

const channelCodeLabels = { debug: '调试', http: 'HTTP网关', aliyun: '阿里云', tencent: '腾讯云' }
const channelCodeLabel = (code) => channelCodeLabels[code] || code || '—'

// 纯 HTML 按钮/标签的 class + 整格事件委托，机制见 libs/table_popper.js
const { btn, tag, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  delete: (row, el) => openConfirm(el, '是否确认删除该渠道？', () => handleDelete(row), { width: 240 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const channelList = ref([])
const open = ref(false)
const loading = ref(true)
const submitting = ref(false)
const total = ref(0)
const title = ref('')

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:sms_channel', 10),
    signature: undefined,
    status: undefined,
  },
  rules: {
    code: [{ required: true, message: '渠道编码不能为空', trigger: 'change' }],
  },
})
const { queryParams, form, rules } = toRefs(data)
const defaultSmsChannelForm = () => ({
  id: undefined,
  code: 'debug',
  signature: undefined,
  apiUrl: undefined,
  apiKey: undefined,
  apiSecret: undefined,
  status: '0',
})
const formDiff = useConfigDiff(form, defaultSmsChannelForm(), {
  ignore: ['id'],
  enabled: open,
})

const getList = async () => {
  loading.value = true
  const response = await smsApi.listSmsChannel(queryParams.value)
  loading.value = false
  if (!response) return
  resetConfirm()
  channelList.value = response.data.rows
  total.value = response.data.total
}

const reset = () => {
  form.value = { id: undefined, code: 'debug', signature: undefined, apiUrl: undefined, apiKey: undefined, apiSecret: undefined, status: '0' }
  proxy.resetForm('channelRef')
}

const cancel = () => {
  open.value = false
  reset()
}

const handleQuery = () => {
  queryParams.value.pageNum = 1
  getList()
}

const onStatusQuickChange = (value) => {
  queryParams.value.status = value || undefined
  handleQuery()
}

const resetQuery = () => {
  queryParams.value.signature = undefined
  queryParams.value.status = undefined
  handleQuery()
}

const handleAdd = () => {
  reset()
  open.value = true
  title.value = '新增渠道'
}

const handleUpdate = async (row) => {
  reset()
  const response = await smsApi.getSmsChannel(row.id)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改渠道'
}

const submitForm = () => {
  proxy.$refs.channelRef.validate(async (valid) => {
    if (!valid || submitting.value) return
    submitting.value = true
    try {
      const api = form.value.id !== undefined ? smsApi.updateSmsChannel : smsApi.addSmsChannel
      const res = await api(form.value)
      if (!res) return
      modal.msgSuccess(form.value.id !== undefined ? '修改成功' : '新增成功')
      open.value = false
      getList()
    } finally {
      submitting.value = false
    }
  })
}

const handleDelete = async (row) => {
  const res = await smsApi.delSmsChannel(row.id)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

onBeforeUnmount(resetConfirm)
getList()
</script>
