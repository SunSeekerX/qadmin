<template>
  <div class="app-container">
    <el-form :model="queryParams" ref="queryRef" :inline="true" v-show="showSearch">
      <el-form-item label="模板名" prop="name">
        <el-input v-model="queryParams.name" placeholder="请输入模板名" clearable style="width: calc(200px * var(--admin-field-scale))" @keyup.enter="handleQuery" />
      </el-form-item>
      <el-form-item label="编码" prop="code">
        <el-input v-model="queryParams.code" placeholder="请输入编码" clearable style="width: calc(200px * var(--admin-field-scale))" @keyup.enter="handleQuery" />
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
        <el-button type="primary" plain icon="Plus" @click="handleAdd" v-if="hasPermiOr(['system:notify-template:add'])">新增</el-button>
      </el-col>
      <right-toolbar v-model:showSearch="showSearch" @queryTable="getList"></right-toolbar>
    </el-row>

    <el-table ref="tableRef" v-loading="loading" :data="templateList" :max-height="tableMaxHeight">
      <el-table-column label="编号" align="center" prop="id" width="80" />
      <el-table-column label="模板名" align="center" prop="name" :show-overflow-tooltip="true" />
      <el-table-column label="编码" align="center" prop="code" :show-overflow-tooltip="true" />
      <el-table-column label="内容" align="center" prop="content" :show-overflow-tooltip="true" />
      <el-table-column label="分类" align="center" prop="type" width="100" />
      <el-table-column label="状态" align="center" width="90">
        <template #default="scope">
          <el-tag :type="scope.row.status === '0' ? 'success' : 'danger'">{{ scope.row.status === '0' ? '正常' : '停用' }}</el-tag>
        </template>
      </el-table-column>
      <el-table-column label="操作" align="center" class-name="small-padding fixed-width" :fixed="isMobile ? false : 'right'">
        <template #default="scope">
          <el-button type="info" icon="Position" @click="handleSend(scope.row)" v-if="hasPermiOr(['system:notify-template:edit'])">发送</el-button>
          <el-button type="primary" icon="Edit" @click="handleUpdate(scope.row)" v-if="hasPermiOr(['system:notify-template:edit'])">修改</el-button>
          <el-popconfirm v-if="hasPermiOr(['system:notify-template:remove'])" :title="`是否确认删除模板&quot;${scope.row.name}&quot;？`" width="280" @confirm="handleDelete(scope.row)">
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
      storage-key="system:notify_template"
      @pagination="getList"
    />

    <el-dialog :title="title" v-model="open" :width="isMobile ? '95%' : '600px'" append-to-body>
      <el-form ref="templateRef" :model="form" :rules="rules" label-width="auto" :label-position="isMobile ? 'top' : 'right'">
        <el-form-item label="模板名" prop="name">
          <el-input v-model="form.name" placeholder="请输入模板名" />
        </el-form-item>
        <el-form-item label="编码" prop="code">
          <el-input v-model="form.code" placeholder="发送时按此编码查找" />
        </el-form-item>
        <el-form-item label="发送人昵称" prop="nickname">
          <el-input v-model="form.nickname" placeholder="可选" />
        </el-form-item>
        <el-form-item label="分类" prop="type">
          <el-input v-model="form.type" placeholder="如 system" />
        </el-form-item>
        <el-form-item label="内容" prop="content">
          <el-input v-model="form.content" type="textarea" :rows="4" placeholder="支持 {key} 占位符" />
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

    <el-dialog title="发送测试站内信" v-model="sendOpen" :width="isMobile ? '95%' : '480px'" append-to-body>
      <el-form label-width="auto" :label-position="isMobile ? 'top' : 'right'">
        <el-form-item label="模板编码">
          <el-input :model-value="sendForm.templateCode" disabled />
        </el-form-item>
        <el-form-item label="接收用户ID">
          <el-input v-model="sendForm.userId" placeholder="目标后台用户编号" />
        </el-form-item>
        <el-form-item label="参数JSON">
          <el-input v-model="sendForm.paramsText" type="textarea" :rows="3" placeholder='如 {"name":"张三"}' />
        </el-form-item>
      </el-form>
      <template #footer>
        <el-button type="primary" @click="doSend">发送</el-button>
        <el-button @click="sendOpen = false">取 消</el-button>
      </template>
    </el-dialog>
  </div>
</template>

<script setup name="NotifyTemplate">
import { hasPermiOr } from '@/admin/libs/permission.js'
import { listNotifyTemplate, getNotifyTemplate, addNotifyTemplate, updateNotifyTemplate, delNotifyTemplate, sendTestNotify } from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'

const { proxy } = getCurrentInstance()
const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const isMobile = computed(() => useAppStore().device === 'mobile')

const templateList = ref([])
const open = ref(false)
const loading = ref(true)
const showSearch = ref(true)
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

async function getList() {
  loading.value = true
  const response = await listNotifyTemplate(queryParams.value)
  loading.value = false
  if (!response) return
  templateList.value = response.data.rows
  total.value = response.data.total
}

function cancel() {
  open.value = false
  reset()
}

function reset() {
  form.value = { id: undefined, name: undefined, code: undefined, nickname: undefined, type: 'system', content: undefined, status: '0' }
  proxy.resetForm('templateRef')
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
  title.value = '新增模板'
}

async function handleUpdate(row) {
  reset()
  const response = await getNotifyTemplate(row.id)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改模板'
}

function handleSend(row) {
  sendForm.templateCode = row.code
  sendForm.userId = undefined
  sendForm.paramsText = ''
  sendOpen.value = true
}

async function doSend() {
  if (!sendForm.userId) {
    modal.msgError('请填写接收用户ID')
    return
  }
  // 参数JSON 来自用户输入，是边界，需防御性解析
  let params
  if (sendForm.paramsText && sendForm.paramsText.trim()) {
    try {
      params = JSON.parse(sendForm.paramsText)
    } catch {
      modal.msgError('参数JSON 格式不正确')
      return
    }
  }
  const res = await sendTestNotify({ templateCode: sendForm.templateCode, userId: Number(sendForm.userId), params })
  if (!res) return
  modal.msgSuccess('发送成功')
  sendOpen.value = false
}

function submitForm() {
  proxy.$refs['templateRef'].validate(async (valid) => {
    if (!valid) return
    const api = form.value.id !== undefined ? updateNotifyTemplate : addNotifyTemplate
    const res = await api(form.value)
    if (!res) return
    modal.msgSuccess(form.value.id !== undefined ? '修改成功' : '新增成功')
    open.value = false
    getList()
  })
}

async function handleDelete(row) {
  const res = await delNotifyTemplate(row.id)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

getList()
</script>
