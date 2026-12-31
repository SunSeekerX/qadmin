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
        placeholder="应用名称"
        aria-label="应用名称"
        clearable
        class="!w-[192px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <template #actions>
        <el-button type="primary" icon="Search" native-type="submit" :loading="loading">搜索</el-button>
        <el-button :disabled="loading" @click="resetQuery">重置</el-button>
        <el-button icon="Refresh" :disabled="loading" @click="getList">刷新</el-button>
        <template v-if="hasPermiOr(['system:social-client:add'])">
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
      storage-key="system:social_client"
      :auto-scroll="false"
      class="shrink-0"
      @pagination="getList"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        :data="clientList"
        :height="isMobile ? '80dvh' : '100%'"
        row-key="id"
      >
        <VirtualTableColumn label="编号" align="center" prop="id" width="76">
          <template #default="{ row }">
            <CopyText :value="row.id" class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="名称 / 平台" prop="name" min-width="195">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-1 py-0.5 min-w-0">
              <CopyText :value="row.name" placeholder="未命名" class="font-medium text-[var(--el-text-color-primary)]" />
              <div class="flex flex-wrap items-center gap-1.5 text-[var(--el-text-color-secondary)]">
                <span :class="tag({ effect: 'plain' })">{{ platformLabel(row.type) }}</span>
                <CopyText :value="row.type" class="font-mono" />
              </div>
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="Client ID / 授权地址" prop="clientId" min-width="290">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 py-0.5 min-w-0">
              <CopyText :value="row.clientId" class="font-mono text-[var(--el-text-color-primary)]" />
              <div v-if="row.authorizeUrl || row.scope" class="flex flex-wrap items-center gap-x-2 min-w-0 max-w-full text-[var(--el-text-color-secondary)]">
                <CopyText v-if="row.authorizeUrl" :value="row.authorizeUrl" nowrap class="font-mono" />
                <span v-if="row.scope">scope：<CopyText :value="row.scope" class="font-mono" /></span>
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
              <button v-if="hasPermiOr(['system:social-client:edit'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
              <button v-if="hasPermiOr(['system:social-client:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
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
      <el-form ref="clientRef" v-config-diff="formDiff" :model="form" :rules="rules" :disabled="submitting" label-position="top" class="admin-form-grid">
        <el-form-item label="名称" prop="name">
          <el-input v-model="form.name" placeholder="请输入应用名称" />
        </el-form-item>
        <el-form-item label="平台类型" prop="type" data-config-key="type">
          <el-select v-model="form.type" class="w-full" allow-create filterable default-first-option placeholder="如 github/gitee">
            <el-option label="GitHub" value="github" />
            <el-option label="Gitee" value="gitee" />
            <el-option label="钉钉" value="dingtalk" />
            <el-option label="企业微信" value="wechat" />
          </el-select>
        </el-form-item>
        <el-form-item label="clientId" prop="clientId" data-config-key="clientId">
          <el-input v-model="form.clientId" />
        </el-form-item>
        <el-form-item label="clientSecret" prop="clientSecret" data-config-key="clientSecret">
          <el-input v-model="form.clientSecret" type="password" show-password placeholder="编辑时留空则保持原密钥" />
        </el-form-item>
        <el-form-item label="授权地址" prop="authorizeUrl" class="admin-form-span-2" data-config-key="authorizeUrl">
          <el-input v-model="form.authorizeUrl" placeholder="OAuth2 authorize endpoint" />
        </el-form-item>
        <el-form-item label="令牌地址" prop="tokenUrl" class="admin-form-span-2" data-config-key="tokenUrl">
          <el-input v-model="form.tokenUrl" placeholder="OAuth2 token endpoint" />
        </el-form-item>
        <el-form-item label="用户信息地址" prop="userInfoUrl" class="admin-form-span-2" data-config-key="userInfoUrl">
          <el-input v-model="form.userInfoUrl" placeholder="userinfo endpoint" />
        </el-form-item>
        <el-form-item label="授权范围" data-config-key="scope">
          <el-input v-model="form.scope" placeholder="scope，可选" />
        </el-form-item>
        <el-form-item label="openid字段" data-config-key="openidField">
          <el-input v-model="form.openidField" placeholder="id" />
        </el-form-item>
        <el-form-item label="昵称字段" data-config-key="nicknameField">
          <el-input v-model="form.nicknameField" placeholder="name" />
        </el-form-item>
        <el-form-item label="头像字段" data-config-key="avatarField">
          <el-input v-model="form.avatarField" placeholder="avatar_url" />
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

<script setup name="SocialClient">
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { useConfigDiff } from '@/admin/libs/config_diff.js'
import * as socialApi from '@/admin/libs/http_api.js'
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

const platformLabels = { github: 'GitHub', gitee: 'Gitee', dingtalk: '钉钉', wechat: '企业微信' }
const platformLabel = (type) => platformLabels[type] || type || '—'

// 纯 HTML 按钮/标签的 class + 整格事件委托，机制见 libs/table_popper.js
const { btn, tag, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  delete: (row, el) => openConfirm(el, '是否确认删除该客户端？', () => handleDelete(row), { width: 240 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const clientList = ref([])
const open = ref(false)
const loading = ref(true)
const submitting = ref(false)
const total = ref(0)
const title = ref('')

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:social_client', 10),
    name: undefined,
    status: undefined,
  },
  rules: {
    type: [{ required: true, message: '平台类型不能为空', trigger: 'change' }],
    clientId: [{ required: true, message: 'clientId 不能为空', trigger: 'blur' }],
    authorizeUrl: [{ required: true, message: '授权地址不能为空', trigger: 'blur' }],
    tokenUrl: [{ required: true, message: '令牌地址不能为空', trigger: 'blur' }],
    userInfoUrl: [{ required: true, message: '用户信息地址不能为空', trigger: 'blur' }],
  },
})
const { queryParams, form, rules } = toRefs(data)
const defaultSocialClientForm = () => ({
  id: undefined,
  name: undefined,
  type: undefined,
  clientId: undefined,
  clientSecret: undefined,
  authorizeUrl: undefined,
  tokenUrl: undefined,
  userInfoUrl: undefined,
  scope: undefined,
  openidField: 'id',
  nicknameField: 'name',
  avatarField: 'avatar_url',
  status: '0',
})
const formDiff = useConfigDiff(form, defaultSocialClientForm(), {
  ignore: ['id', 'name'],
  enabled: open,
})

const getList = async () => {
  loading.value = true
  const response = await socialApi.listSocialClient(queryParams.value)
  loading.value = false
  if (!response) return
  resetConfirm()
  clientList.value = response.data.rows
  total.value = response.data.total
}

const reset = () => {
  form.value = {
    id: undefined,
    name: undefined,
    type: undefined,
    clientId: undefined,
    clientSecret: undefined,
    authorizeUrl: undefined,
    tokenUrl: undefined,
    userInfoUrl: undefined,
    scope: undefined,
    openidField: 'id',
    nicknameField: 'name',
    avatarField: 'avatar_url',
    status: '0',
  }
  proxy.resetForm('clientRef')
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
  queryParams.value.status = undefined
  handleQuery()
}

const handleAdd = () => {
  reset()
  open.value = true
  title.value = '新增客户端'
}

const handleUpdate = async (row) => {
  reset()
  const response = await socialApi.getSocialClient(row.id)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改客户端'
}

const submitForm = () => {
  proxy.$refs.clientRef.validate(async (valid) => {
    if (!valid || submitting.value) return
    submitting.value = true
    try {
      const api = form.value.id !== undefined ? socialApi.updateSocialClient : socialApi.addSocialClient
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
  const res = await socialApi.delSocialClient(row.id)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

onBeforeUnmount(resetConfirm)
getList()
</script>
