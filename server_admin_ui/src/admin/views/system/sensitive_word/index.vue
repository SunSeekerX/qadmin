<template>
  <div class="app-container">
    <div class="table-toolbar">
    <el-form :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="敏感词" prop="word">
        <el-input v-model="queryParams.word" placeholder="请输入敏感词" clearable class="field-w-40" @keyup.enter="handleQuery" />
      </el-form-item>
      <el-form-item label="状态" prop="status">
        <el-select v-model="queryParams.status" placeholder="状态" clearable style="width: calc(160px * var(--admin-field-scale))">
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
        <el-button type="primary" plain icon="Plus" @click="handleAdd" v-if="hasPermiOr(['system:sensitive-word:add'])">新增</el-button>
      </el-col>
      <el-col :span="1.5">
        <el-popconfirm v-if="hasPermiOr(['system:sensitive-word:remove'])" :title="`是否确认删除敏感词编号为&quot;${ids}&quot;的数据项？`" width="320" @confirm="handleDelete()">
          <template #reference>
            <el-button type="danger" plain icon="Delete" :disabled="multiple">删除</el-button>
          </template>
        </el-popconfirm>
      </el-col>
      <el-col :span="1.5">
        <el-button type="success" plain icon="MagicStick" @click="openTest">检测文本</el-button>
      </el-col>
      <right-toolbar @queryTable="getList"></right-toolbar>
    </el-row>
    </div>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:sensitive_word"
      @pagination="getList"
    />
    <VirtualTable ref="tableRef" v-loading="loading" :data="wordList" :height="tableMaxHeight" @selection-change="handleSelectionChange">
      <VirtualTableColumn type="selection" width="50" align="center" />
      <VirtualTableColumn label="编号" align="center" prop="id" width="80"  show-overflow-tooltip/>
      <VirtualTableColumn label="敏感词" align="center" prop="word" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="状态" align="center" width="100">
        <template #default="scope">
          <span :class="tag({ type: scope.row.status === '0' ? 'success' : 'danger' })">{{ scope.row.status === '0' ? '正常' : '停用' }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="创建时间" align="center" prop="createTime" width="210" show-overflow-tooltip>
        <template #default="scope"><span>{{ formatDateTime(scope.row.createTime) }}</span></template>
      </VirtualTableColumn>
      <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'" min-width="200">
        <template #default="scope">
          <div class="table-action-row" @click="onActionClick($event, scope.row)">
            <button v-if="hasPermiOr(['system:sensitive-word:edit'])" type="button" :class="btn({ link: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
            <button v-if="hasPermiOr(['system:sensitive-word:remove'])" type="button" :class="btn({ link: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>


    <!-- 新增/编辑 -->
    <el-dialog :title="title" v-model="open" :width="isMobile ? '95%' : '500px'" append-to-body>
      <el-form ref="wordRef" :model="form" :rules="rules" label-width="auto" :label-position="isMobile ? 'top' : 'right'">
        <el-form-item label="敏感词" prop="word">
          <el-input v-model="form.word" placeholder="请输入敏感词" />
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

    <!-- 检测文本 -->
    <el-dialog title="敏感词检测" v-model="testOpen" :width="isMobile ? '95%' : '560px'" append-to-body>
      <el-input v-model="testText" type="textarea" :rows="4" placeholder="输入待检测文本" />
      <div class="mt-3">
        <el-button type="primary" @click="doTest">检测</el-button>
      </div>
      <div v-if="testResult" class="mt-3">
        <el-tag :type="testResult.valid ? 'success' : 'danger'">{{ testResult.valid ? '合规' : '含敏感词' }}</el-tag>
        <div v-if="!testResult.valid" class="mt-2">
          <span class="text-sm text-gray-500">命中：</span>
          <el-tag v-for="w in testResult.words" :key="w" type="danger" class="mr-1">{{ w }}</el-tag>
          <div class="mt-2 text-sm">替换后：{{ testResult.replaced }}</div>
        </div>
      </div>
    </el-dialog>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="SensitiveWord">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { listSensitiveWord, getSensitiveWord, addSensitiveWord, updateSensitiveWord, delSensitiveWord, testSensitiveWord } from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'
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
  delete: (row, el) => openConfirm(el, `是否确认删除敏感词编号为"${row.id}"的数据项？`, () => handleDelete(row), { width: 320 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const wordList = ref([])
const open = ref(false)
const loading = ref(true)
const total = ref(0)
const title = ref('')
const ids = ref([])
const multiple = ref(true)

const testOpen = ref(false)
const testText = ref('')
const testResult = ref(null)

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:sensitive_word', 10),
    word: undefined,
    status: undefined,
  },
  rules: {
    word: [{ required: true, message: '敏感词不能为空', trigger: 'blur' }],
  },
})
const { queryParams, form, rules } = toRefs(data)

async function getList() {
  loading.value = true
  const response = await listSensitiveWord(queryParams.value)
  loading.value = false
  if (!response) return
  // 整表替换前清共用弹层的行内锚点（见 libs/table_popper.js）
  resetConfirm()
  wordList.value = response.data.rows
  total.value = response.data.total
}

function cancel() {
  open.value = false
  reset()
}

function reset() {
  form.value = { id: undefined, word: undefined, status: '0' }
  proxy.resetForm('wordRef')
}

function handleQuery() {
  queryParams.value.pageNum = 1
  getList()
}

function resetQuery() {
  proxy.resetForm('queryRef')
  handleQuery()
}

function handleSelectionChange(selection) {
  ids.value = selection.map((item) => item.id)
  multiple.value = !selection.length
}

function handleAdd() {
  reset()
  open.value = true
  title.value = '新增敏感词'
}

async function handleUpdate(row) {
  reset()
  const response = await getSensitiveWord(row.id)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改敏感词'
}

function submitForm() {
  proxy.$refs['wordRef'].validate(async (valid) => {
    if (!valid) return
    const api = form.value.id !== undefined ? updateSensitiveWord : addSensitiveWord
    const res = await api(form.value)
    if (!res) return
    modal.msgSuccess(form.value.id !== undefined ? '修改成功' : '新增成功')
    open.value = false
    getList()
  })
}

async function handleDelete(row) {
  // 行级传 row、批量不传参(取选中的 ids)；二次确认在模板 popconfirm 上
  const delIds = row?.id ?? ids.value
  const res = await delSensitiveWord(delIds)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

function openTest() {
  testText.value = ''
  testResult.value = null
  testOpen.value = true
}

async function doTest() {
  if (!testText.value) return
  const response = await testSensitiveWord(testText.value)
  if (!response) return
  testResult.value = response.data
}

getList()
</script>
