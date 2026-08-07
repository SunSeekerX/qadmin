<template>
  <div class="app-container">
    <el-form :model="queryParams" ref="queryRef" :inline="true" v-show="showSearch">
      <el-form-item label="邮箱" prop="mail">
        <el-input v-model="queryParams.mail" placeholder="请输入邮箱" clearable style="width: calc(220px * var(--admin-field-scale))" @keyup.enter="handleQuery" />
      </el-form-item>
      <el-form-item label="状态" prop="status">
        <el-select v-model="queryParams.status" placeholder="状态" clearable style="width: calc(140px * var(--admin-field-scale))">
          <el-option label="正常" value="0" />
          <el-option label="停用" value="1" />
        </el-select>
      </el-form-item>
      <el-form-item>
        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>
        <el-button icon="Refresh" @click="resetQuery">重置</el-button>
      </el-form-item>
    </el-form>

    <el-row :gutter="10" class="mb8">
      <el-col :span="1.5">
        <el-button type="primary" plain icon="Plus" @click="handleAdd" v-if="hasPermiOr(['system:mail-account:add'])">新增</el-button>
      </el-col>
      <right-toolbar v-model:showSearch="showSearch" @queryTable="getList"></right-toolbar>
    </el-row>

    <el-table ref="tableRef" v-loading="loading" :data="accountList" :max-height="tableMaxHeight">
      <el-table-column label="编号" align="center" prop="id" width="80" />
      <el-table-column label="别名" align="center" prop="name" :show-overflow-tooltip="true" />
      <el-table-column label="发件邮箱" align="center" prop="mail" :show-overflow-tooltip="true" />
      <el-table-column label="SMTP主机" align="center" prop="host" :show-overflow-tooltip="true" />
      <el-table-column label="端口" align="center" prop="port" width="80" />
      <el-table-column label="状态" align="center" width="90">
        <template #default="scope">
          <el-tag :type="scope.row.status === '0' ? 'success' : 'danger'">{{ scope.row.status === '0' ? '正常' : '停用' }}</el-tag>
        </template>
      </el-table-column>
      <el-table-column label="操作" align="center" class-name="small-padding fixed-width" :fixed="isMobile ? false : 'right'">
        <template #default="scope">
          <el-button type="primary" icon="Edit" @click="handleUpdate(scope.row)" v-if="hasPermiOr(['system:mail-account:edit'])">修改</el-button>
          <el-popconfirm v-if="hasPermiOr(['system:mail-account:remove'])" title="是否确认删除该账号？" width="240" @confirm="handleDelete(scope.row)">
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
      storage-key="system:mail_account"
      @pagination="getList"
    />

    <el-dialog :title="title" v-model="open" :width="isMobile ? '95%' : '560px'" append-to-body>
      <el-form ref="accountRef" :model="form" :rules="rules" label-width="auto" :label-position="isMobile ? 'top' : 'right'">
        <el-form-item label="别名" prop="name">
          <el-input v-model="form.name" />
        </el-form-item>
        <el-form-item label="发件邮箱" prop="mail">
          <el-input v-model="form.mail" placeholder="如 noreply@example.com" />
        </el-form-item>
        <el-form-item label="SMTP用户名" prop="username">
          <el-input v-model="form.username" />
        </el-form-item>
        <el-form-item label="SMTP密码" prop="password">
          <el-input v-model="form.password" type="password" show-password />
        </el-form-item>
        <el-form-item label="SMTP主机" prop="host">
          <el-input v-model="form.host" placeholder="如 smtp.example.com" />
        </el-form-item>
        <el-form-item label="端口" prop="port">
          <el-input-number v-model="form.port" :min="1" :max="65535" controls-position="right" />
        </el-form-item>
        <el-form-item label="SSL">
          <el-switch v-model="form.ssl" active-value="1" inactive-value="0" />
        </el-form-item>
        <el-form-item label="状态">
          <el-radio-group v-model="form.status">
            <el-radio value="0">正常</el-radio>
            <el-radio value="1">停用</el-radio>
          </el-radio-group>
        </el-form-item>
      </el-form>
      <template #footer>
        <el-button type="primary" @click="submitForm">确 定</el-button>
        <el-button @click="cancel">取 消</el-button>
      </template>
    </el-dialog>
  </div>
</template>

<script setup name="MailAccount">
import useAppStore from '@/admin/store/modules/app.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { listMailAccount, getMailAccount, addMailAccount, updateMailAccount, delMailAccount } from '@/admin/libs/http_api.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const isMobile = computed(() => useAppStore().device === 'mobile')

const accountList = ref([])
const open = ref(false)
const loading = ref(true)
const showSearch = ref(true)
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

async function getList() {
  loading.value = true
  const response = await listMailAccount(queryParams.value)
  loading.value = false
  if (!response) return
  accountList.value = response.data.rows
  total.value = response.data.total
}

function cancel() {
  open.value = false
  reset()
}

function reset() {
  form.value = { id: undefined, name: undefined, mail: undefined, username: undefined, password: undefined, host: undefined, port: 465, ssl: '1', status: '0' }
  proxy.resetForm('accountRef')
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
  title.value = '新增账号'
}

async function handleUpdate(row) {
  reset()
  const response = await getMailAccount(row.id)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改账号'
}

function submitForm() {
  proxy.$refs['accountRef'].validate(async (valid) => {
    if (!valid) return
    const api = form.value.id !== undefined ? updateMailAccount : addMailAccount
    const res = await api(form.value)
    if (!res) return
    modal.msgSuccess(form.value.id !== undefined ? '修改成功' : '新增成功')
    open.value = false
    getList()
  })
}

async function handleDelete(row) {
  const res = await delMailAccount(row.id)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

getList()
</script>
