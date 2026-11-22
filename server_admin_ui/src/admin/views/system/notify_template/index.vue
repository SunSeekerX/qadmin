<template>
  <div class="app-container">
    <div class="table-toolbar">
    <el-form :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="模板名" prop="name">
        <el-input v-model="queryParams.name" placeholder="请输入模板名" clearable class="field-w-40" @keyup.enter="handleQuery" />
      </el-form-item>
      <el-form-item label="编码" prop="code">
        <el-input v-model="queryParams.code" placeholder="请输入编码" clearable class="field-w-40" @keyup.enter="handleQuery" />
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
      <right-toolbar @queryTable="getList"></right-toolbar>
    </el-row>
    </div>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:notify_template"
      @pagination="getList"
    />
    <VirtualTable ref="tableRef" v-loading="loading" :data="templateList" :height="tableMaxHeight">
      <VirtualTableColumn label="编号" align="center" prop="id" width="80"  show-overflow-tooltip/>
      <VirtualTableColumn label="模板名" align="center" prop="name" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="编码" align="center" prop="code" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="内容" align="center" prop="content" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="分类" align="center" prop="type" width="100"  show-overflow-tooltip/>
      <VirtualTableColumn label="状态" align="center" width="90">
        <template #default="scope">
          <span :class="tag({ type: scope.row.status === '0' ? 'success' : 'danger' })">{{ scope.row.status === '0' ? '正常' : '停用' }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'" min-width="320">
        <template #default="scope">
          <div class="table-action-row" @click="onActionClick($event, scope.row)">
            <button v-if="hasPermiOr(['system:notify-template:edit'])" type="button" :class="btn({ link: true, type: 'info' })" data-act="send"><el-icon><Position /></el-icon><span>发送</span></button>
            <button v-if="hasPermiOr(['system:notify-template:edit'])" type="button" :class="btn({ link: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
            <button v-if="hasPermiOr(['system:notify-template:remove'])" type="button" :class="btn({ link: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>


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

    <el-dialog title="发送测试站内信" v-model="sendOpen" :width="isMobile ? '95%' : '480px'" append-to-body destroy-on-close>
      <el-form label-width="auto" :label-position="isMobile ? 'top' : 'right'">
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
        <el-button type="primary" @click="doSend">发送</el-button>
        <el-button @click="sendOpen = false">取 消</el-button>
      </template>
    </el-dialog>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="NotifyTemplate">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { listNotifyTemplate, getNotifyTemplate, addNotifyTemplate, updateNotifyTemplate, delNotifyTemplate, sendTestNotify } from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import UserSelect from '../components/user_select.vue'

const { proxy } = getCurrentInstance()
const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮/标签的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn/tag 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
const { btn, tag, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  send: (row) => handleSend(row),
  edit: (row) => handleUpdate(row),
  // 破坏性操作走共用单实例 popconfirm，文案与原 el-popconfirm 逐字一致
  delete: (row, el) => openConfirm(el, `是否确认删除模板"${row.name}"？`, () => handleDelete(row), { width: 280 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const templateList = ref([])
const open = ref(false)
const loading = ref(true)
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
  // 整表替换前清共用弹层的行内锚点（见 libs/table_popper.js）
  resetConfirm()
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
    modal.msgError('请选择接收用户')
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
