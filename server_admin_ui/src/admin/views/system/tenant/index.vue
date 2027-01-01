<template>
  <div class="app-container relative flex flex-col gap-2 md:h-[calc(100dvh_-_var(--admin-header-height))] md:min-h-0">
    <TimeColumnProbe v-model="timeColumnWidth" />

    <AdminFilterBar
      quick-label="状态"
      :quick-options="statusQuickOptions"
      :quick-value="queryParams.status ?? ''"
      :disabled="loading"
      @quick-change="onStatusQuickChange"
      @submit="handleQuery"
    >
      <el-input
        v-model="queryParams.name"
        placeholder="租户名"
        aria-label="租户名"
        clearable
        class="!w-[190px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <template #actions>
        <el-button type="primary" native-type="submit" icon="Search" :loading="loading">搜索</el-button>
        <el-button icon="Refresh" :disabled="loading" @click="resetQuery">重置</el-button>
        <el-button :loading="loading" @click="getList">刷新</el-button>
        <template v-if="hasPermiOr(['system:tenant:add'])">
          <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
          <el-button type="primary" plain icon="Plus" @click="handleAdd">新增</el-button>
        </template>
      </template>
    </AdminFilterBar>

    <pagination
      v-show="total > 0"
      class="shrink-0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:tenant"
      :auto-scroll="false"
      @pagination="getList"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        :data="tenantList"
        :height="isMobile ? '80dvh' : '100%'"
        row-key="tenantId"
      >
        <VirtualTableColumn label="租户编号" align="left" prop="tenantId" width="88">
          <template #default="{ row }">
            <CopyText :value="row.tenantId" class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="145" label="租户名" align="left" prop="name">
          <template #default="{ row }">
            <CopyText :value="row.name" class="font-medium" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="155" label="联系人 / 手机" align="left" prop="contactName">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 py-0.5 min-w-0">
              <CopyText :value="row.contactName" class="max-w-full" />
              <CopyText v-if="row.contactMobile" :value="row.contactMobile" class="font-mono tabular-nums text-[var(--el-text-color-secondary)] max-w-full" />
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="150" label="绑定域名" align="left" prop="website">
          <template #default="{ row }">
            <CopyText :value="row.website" class="font-mono" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn semantic="count" label="账号数量" align="center" prop="accountCount" width="92">
          <template #default="{ row }">
            <CopyText :value="row.accountCount" class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="过期时间" align="left" prop="expireTime" :width="timeColumnWidth" class-name="audit-date-time">
          <template #default="scope">
            <CopyText :value="scope.row.expireTime ? formatDate(scope.row.expireTime) : ''" :copy-value="scope.row.expireTime" nowrap class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="状态" align="center" prop="status" width="90">
          <template #default="scope">
            <AdminStatusDot
              :type="scope.row.status === '0' ? 'success' : 'danger'"
              :label="scope.row.status === '0' ? '正常' : '停用'"
              :pulse="scope.row.status === '0'"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="155" label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'">
          <template #default="scope">
            <div class="table-action-row" @click="onActionClick($event, scope.row)">
              <button v-if="scope.row.tenantId !== 0 && hasPermiOr(['system:tenant:edit'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
              <button v-if="scope.row.tenantId !== 0 && hasPermiOr(['system:tenant:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <!-- 新增/编辑弹窗 -->
    <el-dialog
      :title="title"
      v-model="open"
      width="min(780px, calc(100vw - 24px))"
      append-to-body
      align-center
      :close-on-click-modal="false"
      :close-on-press-escape="!submitting"
      :show-close="!submitting"
    >
      <el-form ref="tenantRef" v-config-diff="formDiff" :model="form" :rules="rules" :disabled="submitting" label-position="top">
        <div class="admin-form-grid">
          <el-form-item label="租户名" prop="name">
            <el-input v-model="form.name" placeholder="请输入租户名" maxlength="30" />
          </el-form-item>
          <el-form-item label="套餐" prop="packageId" data-config-key="packageId">
            <el-select v-model="form.packageId" filterable placeholder="搜索并选择套餐" class="!w-full">
              <el-option v-for="item in packageOptions" :key="item.packageId" :label="item.name" :value="item.packageId" />
            </el-select>
          </el-form-item>
          <template v-if="form.tenantId === undefined">
            <el-form-item label="管理员账号" prop="username">
              <el-input v-model="form.username" placeholder="请输入管理员账号" maxlength="30" />
            </el-form-item>
            <el-form-item label="管理员密码" prop="password">
              <el-input v-model="form.password" type="password" show-password placeholder="请输入管理员密码" />
            </el-form-item>
          </template>
          <el-form-item label="联系人" prop="contactName">
            <el-input v-model="form.contactName" placeholder="请输入联系人" />
          </el-form-item>
          <el-form-item label="联系手机" prop="contactMobile">
            <el-input v-model="form.contactMobile" placeholder="请输入联系手机" />
          </el-form-item>
          <el-form-item label="绑定域名" prop="website" class="admin-form-span-2" data-config-key="website">
            <el-input v-model="form.website" placeholder="可选，按访问域名自动定位租户（如 t1.example.com）" />
          </el-form-item>
          <el-form-item label="账号数量" prop="accountCount" data-config-key="accountCount">
            <el-input-number v-model="form.accountCount" :min="0" controls-position="right" class="!w-full" />
          </el-form-item>
          <el-form-item label="过期时间" prop="expireTime" data-config-key="expireTime">
            <el-date-picker v-model="form.expireTime" type="date" value-format="YYYY-MM-DD" placeholder="请选择过期时间" class="!w-full" />
          </el-form-item>
          <el-form-item label="状态" class="admin-form-span-2" data-config-key="status">
            <el-switch v-model="form.status" active-value="0" inactive-value="1" active-text="正常" inactive-text="停用" />
          </el-form-item>
          <el-form-item label="备注" prop="remark" class="admin-form-span-2">
            <el-input v-model="form.remark" type="textarea" :rows="3" placeholder="请输入内容" />
          </el-form-item>
        </div>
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

<script setup name="Tenant">
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { useConfigDiff } from '@/admin/libs/config_diff.js'
import * as tenantApi from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTablePopper, createRowActionHandler } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDate } from '@/shared/libs/lib.js'

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const timeColumnWidth = ref(220)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

const statusQuickOptions = [
  { label: '全部', value: '' },
  { label: '正常', value: '0', dot: 'success' },
  { label: '停用', value: '1', dot: 'danger' },
]

// 纯 HTML 按钮的 class + 整格事件委托，机制见 libs/table_popper.js
const { btn, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  delete: (row, el) => openConfirm(el, `是否确认删除租户"${row.name}"？`, () => handleDelete(row), { width: 280 }),
}

const onActionClick = createRowActionHandler(actionHandlers)

const tenantList = ref([])
const packageOptions = ref([])
const open = ref(false)
const loading = ref(true)
const submitting = ref(false)
const total = ref(0)
const title = ref('')

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:tenant', 10),
    name: undefined,
    status: undefined,
  },
  rules: {
    name: [
      { required: true, message: '租户名不能为空', trigger: 'blur' },
      { max: 30, message: '租户名长度不能超过 30 个字符', trigger: 'blur' },
    ],
    packageId: [{ required: true, message: '请选择套餐', trigger: 'change' }],
    username: [
      { required: true, message: '管理员账号不能为空', trigger: 'blur' },
      { max: 30, message: '管理员账号长度不能超过 30 个字符', trigger: 'blur' },
    ],
    password: [{ required: true, message: '管理员密码不能为空', trigger: 'blur' }],
  },
})

const { queryParams, form, rules } = toRefs(data)
const defaultTenantForm = () => ({
  tenantId: undefined,
  name: undefined,
  packageId: undefined,
  username: undefined,
  password: undefined,
  contactName: undefined,
  contactMobile: undefined,
  website: undefined,
  accountCount: 0,
  expireTime: undefined,
  status: '0',
  remark: undefined,
})
const formDiff = useConfigDiff(form, defaultTenantForm(), {
  ignore: ['id', 'tenantId', 'name', 'username', 'password', 'contactName', 'contactMobile', 'remark'],
  enabled: open,
})

const getList = async () => {
  loading.value = true
  const response = await tenantApi.listTenant(queryParams.value)
  loading.value = false
  if (!response) return
  resetConfirm()
  tenantList.value = response.data.rows
  total.value = response.data.total
}

const getPackageOptions = async () => {
  const response = await tenantApi.listEnabledPackage()
  if (!response) return
  packageOptions.value = response.data || []
}

const cancel = () => {
  open.value = false
  reset()
}

const reset = () => {
  form.value = {
    tenantId: undefined,
    name: undefined,
    packageId: undefined,
    username: undefined,
    password: undefined,
    contactName: undefined,
    contactMobile: undefined,
    website: undefined,
    accountCount: 0,
    expireTime: undefined,
    status: '0',
    remark: undefined,
  }
  proxy.resetForm('tenantRef')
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
  title.value = '新增租户'
}

let initialExpireDate
const handleUpdate = async (row) => {
  reset()
  const response = await tenantApi.getTenant(row.tenantId)
  if (!response) return
  initialExpireDate = response.data.expireTime ? formatDate(response.data.expireTime) : null
  form.value = {
    ...response.data,
    expireTime: initialExpireDate,
  }
  open.value = true
  title.value = '修改租户'
}

const submitForm = () => {
  proxy.$refs.tenantRef.validate(async (valid) => {
    if (!valid || submitting.value) return
    submitting.value = true
    try {
      const payload = {
        ...form.value,
        expireTime: form.value.expireTime || null,
      }
      if (form.value.tenantId !== undefined) {
        // 原值可能精确到秒，未改日期时让服务端保留原到期时刻。
        if (payload.expireTime === initialExpireDate) delete payload.expireTime
        const res = await tenantApi.updateTenant(payload)
        if (!res) return
        modal.msgSuccess('修改成功')
      } else {
        const res = await tenantApi.addTenant(payload)
        if (!res) return
        modal.msgSuccess('新增成功')
      }
      open.value = false
      getList()
    } finally {
      submitting.value = false
    }
  })
}

const handleDelete = async (row) => {
  const res = await tenantApi.delTenant(row.tenantId)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

onBeforeUnmount(resetConfirm)
getList()
getPackageOptions()
</script>
