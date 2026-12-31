<template>
  <div class="app-container relative flex flex-col gap-2 md:h-[calc(100dvh_-_var(--admin-header-height))] md:min-h-0">
    <TimeColumnProbe v-model="timeColumnWidth" />

    <AdminFilterBar
      :quick-options="statusQuickOptions"
      :quick-value="queryParams.status || ''"
      quick-label="状态"
      :disabled="loading"
      @quick-change="onStatusQuickChange"
      @submit="handleQuery"
    >
      <el-input
        v-model="queryParams.word"
        placeholder="敏感词"
        aria-label="敏感词"
        clearable
        class="!w-[192px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <template #actions>
        <el-button type="primary" icon="Search" native-type="submit" :loading="loading">搜索</el-button>
        <el-button :disabled="loading" @click="resetQuery">重置</el-button>
        <el-button icon="Refresh" :disabled="loading" @click="getList">刷新</el-button>
        <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
        <el-button type="success" plain icon="MagicStick" @click="openTest">检测文本</el-button>
        <el-button v-if="hasPermiOr(['system:sensitive-word:add'])" type="primary" plain icon="Plus" @click="handleAdd">新增</el-button>
      </template>
    </AdminFilterBar>

    <!-- 常驻批量操作栏 -->
    <div class="shrink-0 flex flex-wrap items-center gap-2 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3 py-1.5 [&_.el-button+_.el-button]:!ml-0">
      <span class="tabular-nums text-[var(--el-text-color-secondary)]">已选 {{ ids.length }} 项</span>
      <el-button link :disabled="!ids.length || loading" @click="clearSelection">清空</el-button>
      <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
      <el-popconfirm v-if="hasPermiOr(['system:sensitive-word:remove'])" :title="`是否确认删除敏感词编号为&quot;${ids}&quot;的数据项？`" width="320" @confirm="handleDelete()">
        <template #reference>
          <el-button type="danger" plain icon="Delete" :disabled="multiple || loading">删除</el-button>
        </template>
      </el-popconfirm>
    </div>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:sensitive_word"
      :auto-scroll="false"
      class="shrink-0"
      @pagination="getList"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        :data="wordList"
        :height="isMobile ? '80dvh' : '100%'"
        row-key="id"
        @selection-change="handleSelectionChange"
      >
        <VirtualTableColumn type="selection" width="48" align="center" />
        <VirtualTableColumn label="编号" align="center" prop="id" width="76">
          <template #default="{ row }">
            <CopyText :value="row.id" class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="敏感词" prop="word" min-width="240">
          <template #default="{ row }">
            <CopyText :value="row.word" class="font-medium text-[var(--el-text-color-primary)]" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="状态" align="center" width="96">
          <template #default="{ row }">
            <AdminStatusDot :type="row.status === '0' ? 'success' : 'danger'" :label="row.status === '0' ? '正常' : '停用'" :pulse="row.status === '0'" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="创建时间" prop="createTime" :width="timeColumnWidth" class-name="audit-date-time">
          <template #default="{ row }">
            <CopyText :value="row.createTime ? formatDateTime(row.createTime) : ''" :copy-value="row.createTime" nowrap class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'" min-width="180">
          <template #default="{ row }">
            <div class="table-action-row" @click="onActionClick($event, row)">
              <button v-if="hasPermiOr(['system:sensitive-word:edit'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
              <button v-if="hasPermiOr(['system:sensitive-word:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <!-- 新增/编辑 -->
    <el-dialog
      :title="title"
      v-model="open"
      width="min(480px, calc(100vw - 24px))"
      append-to-body
      align-center
      :close-on-click-modal="false"
      :close-on-press-escape="!submitting"
      :show-close="!submitting"
    >
      <el-form ref="wordRef" :model="form" :rules="rules" :disabled="submitting" label-position="top">
        <el-form-item label="敏感词" prop="word">
          <el-input v-model="form.word" maxlength="64" placeholder="请输入敏感词" />
        </el-form-item>
        <el-form-item label="状态">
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

    <!-- 检测文本 -->
    <el-dialog title="敏感词检测" v-model="testOpen" width="min(480px, calc(100vw - 24px))" append-to-body align-center :close-on-click-modal="false">
      <div class="flex flex-col gap-3">
        <el-input v-model="testText" type="textarea" :rows="4" placeholder="输入待检测文本" />
        <div v-if="testResult" class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-lighter)] p-3 flex flex-col gap-2">
          <div class="flex items-center gap-2">
            <AdminStatusDot :type="testResult.valid ? 'success' : 'danger'" :label="testResult.valid ? '合规' : '含敏感词'" />
          </div>
          <template v-if="!testResult.valid">
            <div class="flex flex-wrap items-center gap-1.5">
              <span class="text-[var(--el-text-color-secondary)]">命中词：</span>
              <el-tag v-for="word in testResult.words" :key="word" type="danger" effect="light">{{ word }}</el-tag>
            </div>
            <div class="flex flex-col gap-1">
              <span class="text-[var(--el-text-color-secondary)]">替换后：</span>
              <CopyText :value="testResult.replaced" class="text-[var(--el-text-color-primary)]" />
            </div>
          </template>
        </div>
      </div>
      <template #footer>
        <div class="dialog-footer">
          <el-button type="primary" :loading="testing" :disabled="!testText.trim()" @click="doTest">检 测</el-button>
          <el-button @click="testOpen = false">关 闭</el-button>
        </div>
      </template>
    </el-dialog>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="SensitiveWord">
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import * as sensitivewordApi from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')
const timeColumnWidth = ref(220)

const statusQuickOptions = [
  { label: '全部状态', value: '' },
  { label: '正常', value: '0', dot: 'success' },
  { label: '停用', value: '1', dot: 'danger' },
]

// 纯 HTML 按钮的 class + 整格事件委托，机制见 libs/table_popper.js
const { btn, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  delete: (row, el) => openConfirm(el, `是否确认删除敏感词编号为"${row.id}"的数据项？`, () => handleDelete(row), { width: 320 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const wordList = ref([])
const open = ref(false)
const loading = ref(true)
const submitting = ref(false)
const total = ref(0)
const title = ref('')
const ids = ref([])
const multiple = ref(true)

const testOpen = ref(false)
const testText = ref('')
const testResult = ref(null)
const testing = ref(false)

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

const getList = async () => {
  loading.value = true
  const response = await sensitivewordApi.listSensitiveWord(queryParams.value)
  loading.value = false
  if (!response) return
  resetConfirm()
  wordList.value = response.data.rows
  total.value = response.data.total
}

const reset = () => {
  form.value = { id: undefined, word: undefined, status: '0' }
  proxy.resetForm('wordRef')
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
  queryParams.value.word = undefined
  queryParams.value.status = undefined
  handleQuery()
}

const handleSelectionChange = (selection) => {
  ids.value = selection.map((item) => item.id)
  multiple.value = !selection.length
}

const clearSelection = () => {
  tableRef.value?.clearSelection()
  ids.value = []
  multiple.value = true
}

const handleAdd = () => {
  reset()
  open.value = true
  title.value = '新增敏感词'
}

const handleUpdate = async (row) => {
  reset()
  const response = await sensitivewordApi.getSensitiveWord(row.id)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改敏感词'
}

const submitForm = () => {
  proxy.$refs.wordRef.validate(async (valid) => {
    if (!valid || submitting.value) return
    submitting.value = true
    try {
      const api = form.value.id !== undefined ? sensitivewordApi.updateSensitiveWord : sensitivewordApi.addSensitiveWord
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
  const delIds = row?.id ?? ids.value
  const res = await sensitivewordApi.delSensitiveWord(delIds)
  if (!res) return
  clearSelection()
  getList()
  modal.msgSuccess('删除成功')
}

const openTest = () => {
  testText.value = ''
  testResult.value = null
  testOpen.value = true
}

const doTest = async () => {
  if (!testText.value.trim() || testing.value) return
  testing.value = true
  try {
    const response = await sensitivewordApi.testSensitiveWord(testText.value)
    if (!response) return
    testResult.value = response.data
  } finally {
    testing.value = false
  }
}

onBeforeUnmount(resetConfirm)
getList()
</script>
