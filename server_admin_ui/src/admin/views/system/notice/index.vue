<template>
  <div class="app-container relative flex flex-col gap-2 md:h-[calc(100dvh_-_var(--admin-header-height))] md:min-h-0">
    <TimeColumnProbe v-model="timeColumnWidth" />

    <AdminFilterBar
      quick-label="类型"
      :quick-options="noticeTypeQuickOptions"
      :quick-value="queryParams.noticeType ?? ''"
      :disabled="loading"
      @quick-change="onNoticeTypeQuickChange"
      @submit="handleQuery"
    >
      <el-input
        v-model="queryParams.noticeTitle"
        placeholder="公告标题"
        aria-label="公告标题"
        clearable
        class="!w-[190px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <el-input
        v-model="queryParams.createBy"
        placeholder="操作人员"
        aria-label="操作人员"
        clearable
        class="!w-[160px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <template #actions>
        <el-button type="primary" native-type="submit" icon="Search" :loading="loading">搜索</el-button>
        <el-button icon="Refresh" :disabled="loading" @click="resetQuery">重置</el-button>
        <el-button :loading="loading" @click="getList">刷新</el-button>
        <template v-if="hasPermiOr(['system:notice:add'])">
          <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
          <el-button type="primary" plain icon="Plus" @click="handleAdd">新增</el-button>
        </template>
      </template>
    </AdminFilterBar>

    <!-- 常驻批量操作栏 -->
    <div class="shrink-0 flex flex-wrap items-center gap-2 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3 py-1.5 [&_.el-button+_.el-button]:!ml-0">
      <span class="tabular-nums text-[var(--el-text-color-secondary)]">已选 {{ ids.length }} 项</span>
      <el-button link :disabled="!ids.length || loading" @click="clearSelection">清空</el-button>
      <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
      <el-button v-if="hasPermiOr(['system:notice:edit'])" type="primary" plain icon="Edit" :disabled="single || loading" @click="handleUpdate()">修改</el-button>
      <el-popconfirm v-if="hasPermiOr(['system:notice:remove'])" :title="`是否确认删除公告编号为&quot;${ids}&quot;的数据项？`" width="320" @confirm="handleDelete()">
        <template #reference>
          <el-button type="danger" plain icon="Delete" :disabled="multiple || loading">删除</el-button>
        </template>
      </el-popconfirm>
    </div>

    <pagination
      v-show="total > 0"
      class="shrink-0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:notice"
      :auto-scroll="false"
      @pagination="getList"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        :data="noticeList"
        :height="isMobile ? '80dvh' : '100%'"
        row-key="noticeId"
        @selection-change="handleSelectionChange"
      >
        <VirtualTableColumn type="selection" width="48" align="center" />
        <VirtualTableColumn label="序号" align="left" prop="noticeId" width="84">
          <template #default="{ row }">
            <CopyText :value="row.noticeId" class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="公告标题" align="left" prop="noticeTitle" min-width="240">
          <template #default="{ row }">
            <CopyText :value="row.noticeTitle" class="font-medium" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="公告类型" align="center" prop="noticeType" width="100">
          <template #default="scope">
            <span :class="tag({ type: scope.row.noticeType === '1' ? 'warning' : 'primary' })">
              {{ dictLabel(sys_notice_type, scope.row.noticeType, scope.row.noticeType === '1' ? '通知' : '公告') }}
            </span>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="状态" align="center" prop="status" width="92">
          <template #default="scope">
            <AdminStatusDot
              :type="scope.row.status === '0' ? 'success' : 'info'"
              :label="dictLabel(sys_notice_status, scope.row.status, scope.row.status === '0' ? '正常' : '关闭')"
              :pulse="scope.row.status === '0'"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="创建者" align="left" prop="createBy" width="110">
          <template #default="{ row }">
            <CopyText :value="row.createBy" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="创建时间" align="left" prop="createTime" :width="timeColumnWidth" class-name="audit-date-time">
          <template #default="scope">
            <CopyText :value="scope.row.createTime ? formatDateTime(scope.row.createTime) : ''" :copy-value="scope.row.createTime" nowrap class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'" min-width="220">
          <template #default="scope">
            <div class="table-action-row" @click="onActionClick($event, scope.row)">
              <button type="button" :class="btn({ plain: true })" data-act="preview"><el-icon><View /></el-icon><span>预览</span></button>
              <button v-if="hasPermiOr(['system:notice:edit'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
              <button v-if="hasPermiOr(['system:notice:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <!-- 富文本公告预览抽屉 -->
    <AdminDetailDrawer
      v-model="previewOpen"
      :title="previewDetail?.noticeTitle || '公告预览'"
      :subtitle="previewDetail?.noticeId != null ? `公告 #${previewDetail.noticeId}` : ''"
      size="780px"
      :items="noticeList"
      :current-item="previewRow"
      row-key="noticeId"
      :loading="previewLoading"
      :error="previewError"
      retryable
      @navigate="handlePreview"
      @retry="previewRow && handlePreview(previewRow)"
    >
      <template v-if="previewDetail" #badge>
        <dict-tag :options="sys_notice_type" :value="previewDetail.noticeType" />
        <AdminStatusDot
          :type="previewDetail.status === '0' ? 'success' : 'info'"
          :label="dictLabel(sys_notice_status, previewDetail.status, previewDetail.status === '0' ? '正常' : '关闭')"
          :pulse="previewDetail.status === '0'"
        />
      </template>

      <template v-if="previewDetail">
        <div class="grid grid-cols-1 sm:grid-cols-2 gap-3 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-lighter)] px-3.5 py-2.5 shrink-0">
          <div class="flex items-center gap-2 min-w-0">
            <span class="text-[var(--el-text-color-secondary)] shrink-0">创建者</span>
            <CopyText :value="previewDetail.createBy" class="min-w-0" />
          </div>
          <div class="flex items-center gap-2 min-w-0">
            <span class="text-[var(--el-text-color-secondary)] shrink-0">创建时间</span>
            <CopyText :value="previewDetail.createTime ? formatDateTime(previewDetail.createTime) : ''" :copy-value="previewDetail.createTime" nowrap class="font-mono tabular-nums min-w-0" />
          </div>
        </div>

        <section class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] p-4">
          <div
            v-if="sanitizedPreviewHtml"
            class="leading-relaxed break-words text-[var(--el-text-color-primary)] [&_img]:max-w-full [&_pre]:overflow-auto [&_table]:max-w-full"
            v-html="sanitizedPreviewHtml"
          />
          <span v-else class="text-[var(--el-text-color-secondary)]">暂无正文内容</span>
        </section>
      </template>

      <template #footer>
        <el-button v-if="previewDetail && hasPermiOr(['system:notice:edit'])" type="primary" plain @click="previewOpen = false; handleUpdate(previewDetail)">修改</el-button>
        <el-button @click="previewOpen = false">关闭</el-button>
      </template>
    </AdminDetailDrawer>

    <!-- 添加或修改公告对话框 -->
    <el-dialog
      :title="title"
      v-model="open"
      width="min(880px, calc(100vw - 24px))"
      append-to-body
      align-center
      :close-on-click-modal="false"
      :close-on-press-escape="!submitting"
      :show-close="!submitting"
    >
      <el-form ref="noticeRef" :model="form" :rules="rules" :disabled="submitting" label-position="top">
        <div class="admin-form-grid">
          <el-form-item label="公告标题" prop="noticeTitle" class="admin-form-span-2">
            <el-input v-model="form.noticeTitle" placeholder="请输入公告标题" />
          </el-form-item>
          <el-form-item label="公告类型" prop="noticeType">
            <el-select v-model="form.noticeType" placeholder="请选择" class="!w-full">
              <el-option
                v-for="dict in sys_notice_type"
                :key="dict.value"
                :label="dict.label"
                :value="dict.value"
              />
            </el-select>
          </el-form-item>
          <el-form-item label="状态">
            <el-switch v-model="form.status" active-value="0" inactive-value="1" active-text="正常" inactive-text="关闭" />
          </el-form-item>
          <el-form-item label="内容" class="admin-form-span-2">
            <editor v-model="form.noticeContent" :min-height="220" class="w-full" />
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

<script setup name="Notice">
import DOMPurify from 'dompurify'

import AdminDetailDrawer from '@/admin/components/admin_detail_drawer.vue'
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import * as notice from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const { proxy } = getCurrentInstance()
const { sys_notice_status, sys_notice_type } = proxy.useDict('sys_notice_status', 'sys_notice_type')

const tableRef = ref(null)
const timeColumnWidth = ref(220)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

const dictLabel = (options, value, fallback) => options?.find((item) => String(item.value) === String(value))?.label ?? fallback
const noticeTypeQuickOptions = computed(() => [
  { label: '全部', value: '' },
  ...(sys_notice_type.value.length
    ? sys_notice_type.value.map((item) => ({ label: item.label, value: item.value, dot: item.value === '1' ? 'warning' : 'primary' }))
    : [{ label: '通知', value: '1', dot: 'warning' }, { label: '公告', value: '2', dot: 'primary' }]),
])

// 纯 HTML 按钮/标签的 class + 整格事件委托，机制见 libs/table_popper.js
const { btn, tag, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  preview: (row) => handlePreview(row),
  edit: (row) => handleUpdate(row),
  delete: (row, el) => openConfirm(el, `是否确认删除公告编号为"${row.noticeId}"的数据项？`, () => handleDelete(row), { width: 320 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const noticeList = ref([])
const open = ref(false)
const loading = ref(true)
const submitting = ref(false)
const ids = ref([])
const single = ref(true)
const multiple = ref(true)
const total = ref(0)
const title = ref('')

const previewOpen = ref(false)
const previewRow = ref(null)
const previewDetail = ref(null)
const previewLoading = ref(false)
const previewError = ref('')
let previewRevision = 0
const sanitizedPreviewHtml = computed(() => DOMPurify.sanitize(previewDetail.value?.noticeContent || ''))

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:notice', 10),
    noticeTitle: undefined,
    createBy: undefined,
    noticeType: undefined,
    status: undefined,
  },
  rules: {
    noticeTitle: [{ required: true, message: '公告标题不能为空', trigger: 'blur' }],
    noticeType: [{ required: true, message: '公告类型不能为空', trigger: 'change' }],
  },
})

const { queryParams, form, rules } = toRefs(data)

const getList = async () => {
  loading.value = true
  const response = await notice.listNotice(queryParams.value)
  loading.value = false
  if (!response) return
  resetConfirm()
  noticeList.value = response.data.rows
  total.value = response.data.total
}

const handlePreview = async (row) => {
  const revision = ++previewRevision
  previewRow.value = row
  previewDetail.value = row
  previewError.value = ''
  previewOpen.value = true
  previewLoading.value = true
  try {
    const response = await notice.getNotice(row.noticeId)
    if (revision !== previewRevision) return
    if (!response) {
      if (!row.noticeContent) previewError.value = '公告正文读取失败，请重试'
      return
    }
    if (response.data) previewDetail.value = response.data
  } catch (error) {
    if (revision === previewRevision) previewError.value = error?.message || '公告正文读取失败，请重试'
  } finally {
    if (revision === previewRevision) previewLoading.value = false
  }
}

const cancel = () => {
  open.value = false
  reset()
}

const reset = () => {
  form.value = {
    noticeId: undefined,
    noticeTitle: undefined,
    noticeType: undefined,
    noticeContent: undefined,
    status: '0',
  }
  proxy.resetForm('noticeRef')
}

const handleQuery = () => {
  queryParams.value.pageNum = 1
  getList()
}

const onNoticeTypeQuickChange = (value) => {
  queryParams.value.noticeType = value || undefined
  handleQuery()
}

const resetQuery = () => {
  queryParams.value.noticeTitle = undefined
  queryParams.value.createBy = undefined
  queryParams.value.noticeType = undefined
  queryParams.value.status = undefined
  handleQuery()
}

const handleSelectionChange = (selection) => {
  ids.value = selection.map((item) => item.noticeId)
  single.value = selection.length !== 1
  multiple.value = !selection.length
}

const clearSelection = () => {
  tableRef.value?.clearSelection()
  ids.value = []
  single.value = true
  multiple.value = true
}

const handleAdd = () => {
  reset()
  open.value = true
  title.value = '添加公告'
}

const handleUpdate = async (row) => {
  reset()
  const noticeId = row?.noticeId ?? ids.value[0]
  if (noticeId == null) return
  const response = await notice.getNotice(noticeId)
  if (!response) return
  if (!response.data) {
    modal.msgError('公告不存在或已被删除')
    getList()
    return
  }
  form.value = response.data
  open.value = true
  title.value = '修改公告'
}

const submitForm = () => {
  proxy.$refs.noticeRef.validate(async (valid) => {
    if (!valid || submitting.value) return
    submitting.value = true
    try {
      if (form.value.noticeId != undefined) {
        const res = await notice.updateNotice(form.value)
        if (!res) return
        modal.msgSuccess('修改成功')
      } else {
        const res = await notice.addNotice(form.value)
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
  const noticeIds = row?.noticeId ?? ids.value
  const res = await notice.delNotice(noticeIds)
  if (!res) return
  clearSelection()
  getList()
  modal.msgSuccess('删除成功')
}

onBeforeUnmount(() => {
  previewRevision++
  resetConfirm()
})
getList()
</script>
