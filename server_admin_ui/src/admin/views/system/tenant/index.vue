<template>
  <div class="app-container">
    <!-- 搜索栏 -->
    <div class="table-toolbar">
    <el-form :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="租户名" prop="name">
        <el-input v-model="queryParams.name" placeholder="请输入租户名" clearable class="field-w-40" @keyup.enter="handleQuery" />
      </el-form-item>
      <el-form-item label="状态" prop="status">
        <el-select v-model="queryParams.status" placeholder="租户状态" clearable class="field-w-40">
          <el-option label="正常" value="0" />
          <el-option label="停用" value="1" />
        </el-select>
      </el-form-item>
      <el-form-item>
        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>
        <el-button icon="Refresh" @click="resetQuery">重置</el-button>
      </el-form-item>
    </el-form>

    <!-- 工具栏 -->
    <el-row :gutter="10" class="mb8">
      <el-col :span="1.5">
        <el-button type="primary" plain icon="Plus" @click="handleAdd" v-if="hasPermiOr(['system:tenant:add'])">新增</el-button>
      </el-col>
      <right-toolbar @queryTable="getList"></right-toolbar>
    </el-row>
    </div>

    <!-- 表格 -->
    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:tenant"
      @pagination="getList"
    />
    <VirtualTable ref="tableRef" v-loading="loading" :data="tenantList" :height="tableMaxHeight">
      <VirtualTableColumn label="租户编号" align="center" prop="tenantId" width="100" />
      <VirtualTableColumn width="160" label="租户名" align="center" prop="name" :show-overflow-tooltip="true" />
      <VirtualTableColumn width="150" label="联系人" align="center" prop="contactName" />
      <VirtualTableColumn width="130" label="联系手机" align="center" prop="contactMobile" />
      <VirtualTableColumn width="180" label="绑定域名" align="center" prop="website" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="账号数量" align="center" prop="accountCount" width="90" />
      <VirtualTableColumn label="过期时间" align="center" prop="expireTime" width="210">
        <template #default="scope">
          <span>{{ formatDate(scope.row.expireTime) }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="状态" align="center" width="90">
        <template #default="scope">
          <span :class="tag({ type: scope.row.status === '0' ? 'success' : 'danger' })">
            {{ scope.row.status === '0' ? '正常' : '停用' }}
          </span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn width="200" label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'">
        <template #default="scope">
          <div class="table-action-row" @click="onActionClick($event, scope.row)">
            <button v-if="(scope.row.tenantId !== 0) && hasPermiOr(['system:tenant:edit'])" type="button" :class="btn({ link: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
            <button v-if="(scope.row.tenantId !== 0) && hasPermiOr(['system:tenant:remove'])" type="button" :class="btn({ link: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>


    <!-- 新增/编辑弹窗 -->
    <el-dialog :title="title" v-model="open" :width="isMobile ? '95%' : '600px'" append-to-body>
      <el-form ref="tenantRef" :model="form" :rules="rules" label-width="auto" :label-position="isMobile ? 'top' : 'right'">
        <el-form-item label="租户名" prop="name">
          <el-input v-model="form.name" placeholder="请输入租户名" />
        </el-form-item>
        <el-form-item label="套餐" prop="packageId">
          <el-select v-model="form.packageId" filterable placeholder="搜索并选择套餐" class="w-full">
            <el-option v-for="item in packageOptions" :key="item.packageId" :label="item.name" :value="item.packageId" />
          </el-select>
        </el-form-item>
        <template v-if="form.tenantId === undefined">
          <el-form-item label="管理员账号" prop="username">
            <el-input v-model="form.username" placeholder="请输入管理员账号" />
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
        <el-form-item label="绑定域名" prop="website">
          <el-input v-model="form.website" placeholder="可选，按访问域名自动定位租户（如 t1.example.com）" />
        </el-form-item>
        <el-form-item label="账号数量" prop="accountCount">
          <el-input-number v-model="form.accountCount" :min="0" controls-position="right" />
        </el-form-item>
        <el-form-item label="过期时间" prop="expireTime">
          <el-date-picker v-model="form.expireTime" type="date" value-format="YYYY-MM-DD" placeholder="请选择过期时间" class="w-full" />
        </el-form-item>
        <el-form-item label="状态">
          <el-radio-group v-model="form.status">
            <el-radio value="0">正常</el-radio>
            <el-radio value="1">停用</el-radio>
          </el-radio-group>
        </el-form-item>
        <el-form-item label="备注" prop="remark">
          <el-input v-model="form.remark" type="textarea" placeholder="请输入内容" />
        </el-form-item>
      </el-form>
      <template #footer>
        <div class="dialog-footer">
          <el-button type="primary" @click="submitForm">确 定</el-button>
          <el-button @click="cancel">取 消</el-button>
        </div>
      </template>
    </el-dialog>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="Tenant">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { listTenant, getTenant, addTenant, updateTenant, delTenant } from '@/admin/libs/http_api.js'
import { listEnabledPackage } from '@/admin/libs/http_api.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import * as modal from '@/admin/libs/modal.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDate } from '@/shared/libs/lib.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮/标签的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn/tag 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
const { btn, tag, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  // 破坏性操作走共用单实例 popconfirm，文案与原 el-popconfirm 逐字一致
  delete: (row, el) => openConfirm(el, `是否确认删除租户"${row.name}"？`, () => handleDelete(row), { width: 280 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const tenantList = ref([])
const packageOptions = ref([])
const open = ref(false)
const loading = ref(true)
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
    name: [{ required: true, message: '租户名不能为空', trigger: 'blur' }],
    packageId: [{ required: true, message: '请选择套餐', trigger: 'change' }],
    username: [{ required: true, message: '管理员账号不能为空', trigger: 'blur' }],
    password: [{ required: true, message: '管理员密码不能为空', trigger: 'blur' }],
  },
})

const { queryParams, form, rules } = toRefs(data)

const getList = async () => {
  loading.value = true
  const response = await listTenant(queryParams.value)
  loading.value = false
  if (!response) return
  // 整表替换前清共用弹层的行内锚点（见 libs/table_popper.js）
  resetConfirm()
  tenantList.value = response.data.rows
  total.value = response.data.total
}

const getPackageOptions = async () => {
  const response = await listEnabledPackage()
  if (!response) return
  packageOptions.value = response.data || []
}

function cancel() {
  open.value = false
  reset()
}

function reset() {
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

function handleQuery() {
  queryParams.value.pageNum = 1
  getList()
}

function resetQuery() {
  proxy.resetForm('queryRef')
  handleQuery()
}

function handleAdd() {
  reset()
  open.value = true
  title.value = '新增租户'
}

const handleUpdate = async (row) => {
  reset()
  const response = await getTenant(row.tenantId)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改租户'
}

const submitForm = () => {
  proxy.$refs['tenantRef'].validate(async (valid) => {
    if (!valid) return
    if (form.value.tenantId !== undefined) {
      const res = await updateTenant(form.value)
      if (!res) return
      modal.msgSuccess('修改成功')
    } else {
      const res = await addTenant(form.value)
      if (!res) return
      modal.msgSuccess('新增成功')
    }
    open.value = false
    getList()
  })
}

const handleDelete = async (row) => {
  const res = await delTenant(row.tenantId)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

getList()
getPackageOptions()
</script>
