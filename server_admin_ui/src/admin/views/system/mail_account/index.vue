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
        v-model="queryParams.mail"
        placeholder="发件邮箱"
        aria-label="发件邮箱"
        clearable
        class="!w-[208px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <template #actions>
        <el-button type="primary" icon="Search" native-type="submit" :loading="loading">搜索</el-button>
        <el-button :disabled="loading" @click="resetQuery">重置</el-button>
        <el-button icon="Refresh" :disabled="loading" @click="getList">刷新</el-button>
        <template v-if="hasPermiOr(['system:mail-account:add'])">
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
      storage-key="system:mail_account"
      :auto-scroll="false"
      class="shrink-0"
      @pagination="getList"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        :data="accountList"
        :height="isMobile ? '80dvh' : '100%'"
        row-key="id"
      >
        <VirtualTableColumn label="编号" align="center" prop="id" width="76">
          <template #default="{ row }">
            <CopyText :value="row.id" class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="发件邮箱 / 别名" prop="mail" min-width="230">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 py-0.5 min-w-0">
              <CopyText :value="row.mail" class="font-mono font-medium text-[var(--el-text-color-primary)]" />
              <CopyText v-if="row.name" :value="row.name" class="text-[var(--el-text-color-secondary)]" />
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="SMTP 服务器 / 端口 / SSL" prop="host" min-width="250">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-1 py-0.5 min-w-0">
              <div class="flex flex-wrap items-center gap-1.5 min-w-0 max-w-full">
                <CopyText :value="row.host" class="font-mono text-[var(--el-text-color-primary)]" />
                <span v-if="row.port != null" class="inline-flex items-center text-[var(--el-text-color-secondary)] font-mono tabular-nums">
                  <span>:</span>
                  <CopyText :value="row.port" class="font-mono tabular-nums" />
                </span>
                <span :class="tag({ type: row.ssl === '1' ? 'success' : 'info', effect: 'plain' })">{{ row.ssl === '1' ? 'SSL' : '明文' }}</span>
              </div>
              <div v-if="row.username && row.username !== row.mail" class="text-[var(--el-text-color-secondary)]">
                账号：<CopyText :value="row.username" class="font-mono" />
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
              <button v-if="hasPermiOr(['system:mail-account:edit'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
              <button v-if="hasPermiOr(['system:mail-account:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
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
      <el-form ref="accountRef" v-config-diff="formDiff" :model="form" :rules="rules" :disabled="submitting" label-position="top" class="admin-form-grid">
        <el-form-item label="别名" prop="name">
          <el-input v-model="form.name" placeholder="如 系统通知邮箱" />
        </el-form-item>
        <el-form-item label="发件邮箱" prop="mail">
          <el-input v-model="form.mail" placeholder="如 noreply@example.com" />
        </el-form-item>
        <el-form-item label="SMTP用户名" prop="username" data-config-key="username">
          <el-input v-model="form.username" placeholder="通常与发件邮箱一致" />
        </el-form-item>
        <el-form-item label="SMTP密码" prop="password" data-config-key="password">
          <el-input v-model="form.password" type="password" show-password placeholder="编辑时留空则保持原密码" />
        </el-form-item>
        <el-form-item label="SMTP主机" prop="host" data-config-key="host">
          <el-input v-model="form.host" placeholder="如 smtp.example.com" />
        </el-form-item>
        <el-form-item label="端口" prop="port" data-config-key="port">
          <el-input-number v-model="form.port" :min="1" :max="65535" controls-position="right" class="!w-[180px] max-w-full" />
        </el-form-item>
        <el-form-item label="SSL 加密" data-config-key="ssl">
          <el-switch v-model="form.ssl" active-value="1" inactive-value="0" active-text="启用" inactive-text="关闭" />
        </el-form-item>
        <el-form-item label="状态" data-config-key="status">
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

<script setup name="MailAccount">
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { useConfigDiff } from '@/admin/libs/config_diff.js'
import * as mailApi from '@/admin/libs/http_api.js'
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

// 纯 HTML 按钮/标签的 class + 整格事件委托，机制见 libs/table_popper.js
const { btn, tag, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  delete: (row, el) => openConfirm(el, '是否确认删除该账号？', () => handleDelete(row), { width: 240 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const accountList = ref([])
const open = ref(false)
const loading = ref(true)
const submitting = ref(false)
const total = ref(0)
const title = ref('')

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:mail_account', 10),
    mail: undefined,
    status: undefined,
  },
  rules: {
    mail: [{ required: true, message: '发件邮箱不能为空', trigger: 'blur' }],
    host: [{ required: true, message: 'SMTP主机不能为空', trigger: 'blur' }],
  },
})
const { queryParams, form, rules } = toRefs(data)
const defaultMailAccountForm = () => ({
  id: undefined,
  name: undefined,
  mail: undefined,
  username: undefined,
  password: undefined,
  host: undefined,
  port: 465,
  ssl: '1',
  status: '0',
})
const formDiff = useConfigDiff(form, defaultMailAccountForm(), {
  ignore: ['id', 'name', 'mail'],
  enabled: open,
})

const getList = async () => {
  loading.value = true
  const response = await mailApi.listMailAccount(queryParams.value)
  loading.value = false
  if (!response) return
  resetConfirm()
  accountList.value = response.data.rows
  total.value = response.data.total
}

const reset = () => {
  form.value = { id: undefined, name: undefined, mail: undefined, username: undefined, password: undefined, host: undefined, port: 465, ssl: '1', status: '0' }
  proxy.resetForm('accountRef')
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
  queryParams.value.mail = undefined
  queryParams.value.status = undefined
  handleQuery()
}

const handleAdd = () => {
  reset()
  open.value = true
  title.value = '新增账号'
}

const handleUpdate = async (row) => {
  reset()
  const response = await mailApi.getMailAccount(row.id)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改账号'
}

const submitForm = () => {
  proxy.$refs.accountRef.validate(async (valid) => {
    if (!valid || submitting.value) return
    submitting.value = true
    try {
      const api = form.value.id !== undefined ? mailApi.updateMailAccount : mailApi.addMailAccount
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
  const res = await mailApi.delMailAccount(row.id)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

onBeforeUnmount(resetConfirm)
getList()
</script>
