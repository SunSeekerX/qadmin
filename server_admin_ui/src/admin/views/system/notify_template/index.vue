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
        v-model="queryParams.name"
        placeholder="模板名"
        aria-label="模板名"
        clearable
        class="!w-[176px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <el-input
        v-model="queryParams.code"
        placeholder="模板编码"
        aria-label="模板编码"
        clearable
        class="!w-[176px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <template #actions>
        <el-button type="primary" icon="Search" native-type="submit" :loading="loading">搜索</el-button>
        <el-button :disabled="loading" @click="resetQuery">重置</el-button>
        <el-button icon="Refresh" :disabled="loading" @click="getList">刷新</el-button>
        <template v-if="hasPermiOr(['system:notify-template:add'])">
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
      storage-key="system:notify_template"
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
        <VirtualTableColumn label="模板名称 / 编码" prop="name" min-width="200">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 py-0.5 min-w-0">
              <CopyText :value="row.name" placeholder="未命名" class="font-medium text-[var(--el-text-color-primary)]" />
              <CopyText :value="row.code" class="font-mono text-[var(--el-text-color-secondary)]" />
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="内容 / 分类" prop="content" min-width="260">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-1 py-0.5 min-w-0">
              <div class="line-clamp-2 text-[var(--el-text-color-primary)]">
                <CopyText :value="row.content" />
              </div>
              <div class="flex flex-wrap items-center gap-1.5 text-[var(--el-text-color-secondary)]">
                <span v-if="row.type" :class="tag({ effect: 'plain' })">{{ row.type }}</span>
                <span v-if="row.nickname">发送人：<CopyText :value="row.nickname" /></span>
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
              <button v-if="hasPermiOr(['system:notify-template:edit'])" type="button" :class="btn({ plain: true, type: 'info' })" data-act="send"><el-icon><Position /></el-icon><span>发送</span></button>
              <button v-if="hasPermiOr(['system:notify-template:edit'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
              <button v-if="hasPermiOr(['system:notify-template:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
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
        <el-form-item label="模板名" prop="name">
          <el-input v-model="form.name" placeholder="请输入模板名" />
        </el-form-item>
        <el-form-item label="编码" prop="code">
          <el-input v-model="form.code" placeholder="发送时按此编码查找" />
        </el-form-item>
        <el-form-item label="发送人昵称" prop="nickname" data-config-key="nickname">
          <el-input v-model="form.nickname" placeholder="可选" />
        </el-form-item>
        <el-form-item label="分类" prop="type" data-config-key="type">
          <el-input v-model="form.type" placeholder="如 system" />
        </el-form-item>
        <el-form-item label="内容" prop="content" class="admin-form-span-2" data-config-key="content">
          <el-input v-model="form.content" type="textarea" :rows="4" placeholder="支持 {key} 占位符" />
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
      title="发送测试站内信"
      v-model="sendOpen"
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
          <el-input :model-value="sendForm.templateCode" disabled />
        </el-form-item>
        <el-form-item label="接收用户">
          <UserSelect v-model="sendForm.userId" placeholder="选择接收用户" storage-key="system:notify_recipient" />
        </el-form-item>
        <el-form-item label="参数JSON">
          <el-input v-model="sendForm.paramsText" type="textarea" :rows="3" placeholder='如 {"name":"张三"}' />
        </el-form-item>
      </el-form>
      <template #footer>
        <div class="dialog-footer">
          <el-button type="primary" :loading="sending" @click="doSend">发送</el-button>
          <el-button :disabled="sending" @click="sendOpen = false">取 消</el-button>
        </div>
      </template>
    </el-dialog>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="NotifyTemplate">
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { useConfigDiff } from '@/admin/libs/config_diff.js'
import * as notifyApi from '@/admin/libs/http_api.js'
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

// 纯 HTML 按钮/标签的 class + 整格事件委托，机制见 libs/table_popper.js
const { btn, tag, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  send: (row) => handleSend(row),
  edit: (row) => handleUpdate(row),
  delete: (row, el) => openConfirm(el, `是否确认删除模板"${row.name}"？`, () => handleDelete(row), { width: 280 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const templateList = ref([])
const open = ref(false)
const loading = ref(true)
const submitting = ref(false)
const sending = ref(false)
const total = ref(0)
const title = ref('')
const sendOpen = ref(false)
const sendForm = reactive({ templateCode: '', userId: undefined, paramsText: '' })

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:notify_template', 10),
    name: undefined,
    code: undefined,
    status: undefined,
  },
  rules: {
    name: [{ required: true, message: '模板名不能为空', trigger: 'blur' }],
    code: [{ required: true, message: '编码不能为空', trigger: 'blur' }],
    content: [{ required: true, message: '内容不能为空', trigger: 'blur' }],
  },
})
const { queryParams, form, rules } = toRefs(data)
const defaultNotifyTemplateForm = () => ({
  id: undefined,
  name: undefined,
  code: undefined,
  nickname: undefined,
  type: 'system',
  content: undefined,
  status: '0',
})
const formDiff = useConfigDiff(form, defaultNotifyTemplateForm(), {
  ignore: ['id', 'name', 'code'],
  enabled: open,
})

const getList = async () => {
  loading.value = true
  const response = await notifyApi.listNotifyTemplate(queryParams.value)
  loading.value = false
  if (!response) return
  resetConfirm()
  templateList.value = response.data.rows
  total.value = response.data.total
}

const reset = () => {
  form.value = { id: undefined, name: undefined, code: undefined, nickname: undefined, type: 'system', content: undefined, status: '0' }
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
  queryParams.value.name = undefined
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
  const response = await notifyApi.getNotifyTemplate(row.id)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改模板'
}

const handleSend = (row) => {
  sendForm.templateCode = row.code
  sendForm.userId = undefined
  sendForm.paramsText = ''
  sendOpen.value = true
}

const doSend = async () => {
  if (sending.value) return
  if (!sendForm.userId) {
    modal.msgError('请选择接收用户')
    return
  }
  let params
  if (sendForm.paramsText && sendForm.paramsText.trim()) {
    try {
      params = JSON.parse(sendForm.paramsText)
    } catch {
      modal.msgError('参数JSON 格式不正确')
      return
    }
  }
  sending.value = true
  try {
    const res = await notifyApi.sendTestNotify({ templateCode: sendForm.templateCode, userId: Number(sendForm.userId), params })
    if (!res) return
    modal.msgSuccess('发送成功')
    sendOpen.value = false
  } finally {
    sending.value = false
  }
}

const submitForm = () => {
  proxy.$refs.templateRef.validate(async (valid) => {
    if (!valid || submitting.value) return
    submitting.value = true
    try {
      const api = form.value.id !== undefined ? notifyApi.updateNotifyTemplate : notifyApi.addNotifyTemplate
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
  const res = await notifyApi.delNotifyTemplate(row.id)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

onBeforeUnmount(resetConfirm)
getList()
</script>
