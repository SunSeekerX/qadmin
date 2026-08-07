<template>
  <div class="app-container">
    <!-- 搜索栏 -->
    <el-form :model="queryParams" ref="queryRef" :inline="true" v-show="showSearch">
      <el-form-item label="租户名" prop="name">
        <el-input v-model="queryParams.name" placeholder="请输入租户名" clearable style="width: calc(200px * var(--admin-field-scale))" @keyup.enter="handleQuery" />
      </el-form-item>
      <el-form-item label="状态" prop="status">
        <el-select v-model="queryParams.status" placeholder="租户状态" clearable style="width: calc(200px * var(--admin-field-scale))">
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
      <right-toolbar v-model:showSearch="showSearch" @queryTable="getList"></right-toolbar>
    </el-row>

    <!-- 表格 -->
    <el-table ref="tableRef" v-loading="loading" :data="tenantList" :max-height="tableMaxHeight">
      <el-table-column label="租户编号" align="center" prop="tenantId" width="100" />
      <el-table-column width="160" label="租户名" align="center" prop="name" :show-overflow-tooltip="true" />
      <el-table-column width="150" label="联系人" align="center" prop="contactName" />
      <el-table-column width="130" label="联系手机" align="center" prop="contactMobile" />
      <el-table-column width="180" label="绑定域名" align="center" prop="website" :show-overflow-tooltip="true" />
      <el-table-column label="账号数量" align="center" prop="accountCount" width="90" />
      <el-table-column label="过期时间" align="center" prop="expireTime" width="210">
        <template #default="scope">
          <span>{{ formatDate(scope.row.expireTime) }}</span>
        </template>
      </el-table-column>
      <el-table-column label="状态" align="center" width="90">
        <template #default="scope">
          <el-tag :type="scope.row.status === '0' ? 'success' : 'danger'">
            {{ scope.row.status === '0' ? '正常' : '停用' }}
          </el-tag>
        </template>
      </el-table-column>
      <el-table-column width="150" label="操作" align="center" class-name="small-padding fixed-width" :fixed="isMobile ? false : 'right'">
        <template #default="scope">
          <el-button type="primary" icon="Edit" @click="handleUpdate(scope.row)" v-if="(scope.row.tenantId !== 0) && hasPermiOr(['system:tenant:edit'])">修改</el-button>
          <el-popconfirm v-if="(scope.row.tenantId !== 0) && hasPermiOr(['system:tenant:remove'])" :title="`是否确认删除租户&quot;${scope.row.name}&quot;？`" width="280" @confirm="handleDelete(scope.row)">
            <template #reference>
              <el-button type="danger" icon="Delete">删除</el-button>
            </template>
          </el-popconfirm>
        </template>
      </el-table-column>
    </el-table>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:tenant"
      @pagination="getList"
    />

    <!-- 新增/编辑弹窗 -->
    <el-dialog :title="title" v-model="open" :width="isMobile ? '95%' : '600px'" append-to-body>
      <el-form ref="tenantRef" :model="form" :rules="rules" label-width="auto" :label-position="isMobile ? 'top' : 'right'">
        <el-form-item label="租户名" prop="name">
          <el-input v-model="form.name" placeholder="请输入租户名" />
        </el-form-item>
        <el-form-item label="套餐" prop="packageId">
          <el-select v-model="form.packageId" placeholder="请选择套餐" class="w-full">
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
  </div>
</template>

<script setup name="Tenant">
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { listTenant, getTenant, addTenant, updateTenant, delTenant } from '@/admin/libs/http_api.js'
import { listEnabledPackage } from '@/admin/libs/http_api.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import * as modal from '@/admin/libs/modal.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDate } from '@/shared/libs/lib.js'

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const isMobile = computed(() => useAppStore().device === 'mobile')

const tenantList = ref([])
const packageOptions = ref([])
const open = ref(false)
const loading = ref(true)
const showSearch = ref(true)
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
