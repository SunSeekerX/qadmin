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
        v-model="queryParams.code"
        placeholder="模板编码"
        aria-label="模板编码"
        clearable
        class="!w-[192px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <template #actions>
        <el-button type="primary" icon="Search" native-type="submit" :loading="loading">搜索</el-button>
        <el-button :disabled="loading" @click="resetQuery">重置</el-button>
        <el-button icon="Refresh" :disabled="loading" @click="getList">刷新</el-button>
        <template v-if="hasPermiOr(['system:sms-template:add'])">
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
      storage-key="system:sms_template"
      :auto-scroll="false"
      class="shrink-0"
      @pagination="getList"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        :data="templateList"
        :height="isMobile ? '80dvh' : '100%'"
        row-key="id"
      >
        <VirtualTableColumn label="编号" align="center" prop="id" width="76">
          <template #default="{ row }">
            <CopyText :value="row.id" class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="模板名称 / 编码" prop="code" min-width="200">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 py-0.5 min-w-0">
              <CopyText :value="row.name" placeholder="未命名" class="font-medium text-[var(--el-text-color-primary)]" />
              <CopyText :value="row.code" class="font-mono text-[var(--el-text-color-secondary)]" />
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="模板内容 / 渠道" prop="content" min-width="270">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 py-0.5 min-w-0">
              <div class="line-clamp-2 text-[var(--el-text-color-primary)]">
                <CopyText :value="row.content" />
              </div>
              <div v-if="channelLabel(row.channelId) || row.apiTemplateId" class="flex flex-wrap items-center gap-x-2 text-[var(--el-text-color-secondary)]">
                <span v-if="channelLabel(row.channelId)">渠道：<CopyText :value="channelLabel(row.channelId)" /></span>
                <span v-if="row.apiTemplateId">云模板：<CopyText :value="row.apiTemplateId" class="font-mono" /></span>
              </div>
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="状态" align="center" width="96">
          <template #default="{ row }">
            <AdminStatusDot :type="row.status === '0' ? 'success' : 'danger'" :label="row.status === '0' ? '正常' : '停用'" :pulse="row.status === '0'" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'" min-width="255">
          <template #default="{ row }">
            <div class="table-action-row" @click="onActionClick($event, row)">
              <button v-if="hasPermiOr(['system:sms-template:edit'])" type="button" :class="btn({ plain: true, type: 'info' })" data-act="test"><el-icon><Position /></el-icon><span>测试</span></button>
              <button v-if="hasPermiOr(['system:sms-template:edit'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
              <button v-if="hasPermiOr(['system:sms-template:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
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
      <el-form ref="templateRef" v-config-diff="formDiff" :model="form" :rules="rules" :disabled="submitting" label-position="top" class="admin-form-grid">
        <el-form-item label="编码" prop="code">
          <el-input v-model="form.code" placeholder="业务发送时按此查找" />
        </el-form-item>
        <el-form-item label="名称" prop="name">
          <el-input v-model="form.name" placeholder="请输入模板名称" />
        </el-form-item>
        <el-form-item label="渠道" prop="channelId" data-config-key="channelId">
          <el-select v-model="form.channelId" filterable class="w-full" placeholder="搜索并选择渠道">
            <el-option v-for="channel in channelOptions" :key="channel.id" :label="channel.signature ? `${channel.signature}（${channel.code}）` : channel.code" :value="channel.id" />
          </el-select>
        </el-form-item>
        <el-form-item label="渠道模板ID" prop="apiTemplateId" data-config-key="apiTemplateId">
          <el-input v-model="form.apiTemplateId" placeholder="云厂商侧模板ID，可选" />
        </el-form-item>
        <el-form-item label="内容" prop="content" class="admin-form-span-2" data-config-key="content">
          <el-input v-model="form.content" type="textarea" :rows="3" placeholder="支持 {param} 占位符" />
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

    <el-dialog
      title="发送测试短信"
      v-model="testOpen"
      width="min(480px, calc(100vw - 24px))"
      append-to-body
      align-center
      destroy-on-close
      :close-on-click-modal="false"
      :close-on-press-escape="!sending"
      :show-close="!sending"
    >
      <el-form label-position="top">
        <el-form-item label="模板编码">
          <el-input :model-value="testForm.templateCode" disabled />
        </el-form-item>
        <el-form-item label="手机号">
          <el-input v-model="testForm.mobile" placeholder="请输入手机号" />
        </el-form-item>
        <el-form-item v-if="hasPermiOr(['system:user:query'])" label="从用户填入">
          <UserSelect
            v-model="recipientUserId"
            contact-field="phonenumber"
            placeholder="选择已填写手机号的用户"
            storage-key="system:sms_recipient"
            @change="(_, selected) => { if (selected) testForm.mobile = selected.phonenumber }"
          />
        </el-form-item>
        <el-form-item label="参数JSON">
          <el-input v-model="testForm.paramsText" type="textarea" :rows="3" placeholder='如 {"code":"1234"}' />
        </el-form-item>
      </el-form>
      <template #footer>
        <div class="dialog-footer">
          <el-button type="primary" :loading="sending" @click="doTest">发送</el-button>
          <el-button :disabled="sending" @click="testOpen = false">取 消</el-button>
        </div>
      </template>
    </el-dialog>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="SmsTemplate">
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
import UserSelect from '@/admin/views/system/components/user_select.vue'

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

const statusQuickOptions = [
  { label: '全部状态', value: '' },
  { label: '正常', value: '0', dot: 'success' },
  { label: '停用', value: '1', dot: 'danger' },
]

// 纯 HTML 按钮的 class + 整格事件委托，机制见 libs/table_popper.js
const { btn, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  test: (row) => handleTest(row),
  edit: (row) => handleUpdate(row),
  delete: (row, el) => openConfirm(el, '是否确认删除该模板？', () => handleDelete(row), { width: 240 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const templateList = ref([])
const channelOptions = ref([])
const open = ref(false)
const loading = ref(true)
const submitting = ref(false)
const sending = ref(false)
const total = ref(0)
const title = ref('')

const testOpen = ref(false)
const testForm = ref({ templateCode: '', mobile: '', paramsText: '' })
const recipientUserId = ref(undefined)

const channelMap = computed(() => new Map(channelOptions.value.map((channel) => [channel.id, channel.signature ? `${channel.signature}（${channel.code}）` : channel.code])))
const channelLabel = (channelId) => {
  if (!channelId) return ''
  return channelMap.value.get(channelId) || `#${channelId}`
}

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:sms_template', 10),
    code: undefined,
    status: undefined,
  },
  rules: {
    code: [{ required: true, message: '编码不能为空', trigger: 'blur' }],
    content: [{ required: true, message: '内容不能为空', trigger: 'blur' }],
    channelId: [{ required: true, message: '请选择渠道', trigger: 'change' }],
  },
})
const { queryParams, form, rules } = toRefs(data)
const defaultSmsTemplateForm = () => ({
  id: undefined,
  code: undefined,
  name: undefined,
  channelId: undefined,
  apiTemplateId: undefined,
  content: undefined,
  status: '0',
})
const formDiff = useConfigDiff(form, defaultSmsTemplateForm(), {
  ignore: ['id', 'code', 'name'],
  enabled: open,
})

const getList = async () => {
  loading.value = true
  const response = await smsApi.listSmsTemplate(queryParams.value)
  loading.value = false
  if (!response) return
  resetConfirm()
  templateList.value = response.data.rows
  total.value = response.data.total
}

const getChannelOptions = async () => {
  const response = await smsApi.enabledSmsChannel()
  if (!response) return
  channelOptions.value = response.data || []
}

const reset = () => {
  form.value = { id: undefined, code: undefined, name: undefined, channelId: undefined, apiTemplateId: undefined, content: undefined, status: '0' }
  proxy.resetForm('templateRef')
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
  queryParams.value.code = undefined
  queryParams.value.status = undefined
  handleQuery()
}

const handleAdd = () => {
  reset()
  open.value = true
  title.value = '新增模板'
}

const handleUpdate = async (row) => {
  reset()
  const response = await smsApi.getSmsTemplate(row.id)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改模板'
}

const submitForm = () => {
  proxy.$refs.templateRef.validate(async (valid) => {
    if (!valid || submitting.value) return
    submitting.value = true
    try {
      const api = form.value.id !== undefined ? smsApi.updateSmsTemplate : smsApi.addSmsTemplate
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
  const res = await smsApi.delSmsTemplate(row.id)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

const handleTest = (row) => {
  recipientUserId.value = undefined
  testForm.value = { templateCode: row.code, mobile: '', paramsText: '' }
  testOpen.value = true
}

const parseTestParams = () => {
  if (!testForm.value.paramsText) return {}
  let params
  try {
    params = JSON.parse(testForm.value.paramsText)
  } catch {
    modal.msgError('参数 JSON 格式错误')
    return null
  }
  if (!params || Array.isArray(params) || typeof params !== 'object') {
    modal.msgError('参数 JSON 必须是对象')
    return null
  }
  return { ...params, __orderedKeys: Object.keys(params) }
}

const doTest = async () => {
  if (sending.value) return
  const params = parseTestParams()
  if (params === null) return
  sending.value = true
  try {
    const res = await smsApi.sendTestSms({ mobile: testForm.value.mobile, templateCode: testForm.value.templateCode, params })
    if (!res) return
    if (res.data?.success) modal.msgSuccess('发送成功')
    else modal.msgError('发送失败：' + (res.data?.error || ''))
    testOpen.value = false
  } finally {
    sending.value = false
  }
}

onBeforeUnmount(resetConfirm)
getList()
getChannelOptions()
</script>
